#include "server.h"
#include "util.h"

#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <windows.h>

QString normalizeServerUrl(QString text)
{
    text = text.trimmed();
    while (text.endsWith('/'))
        text.chop(1);
    if (text.isEmpty())
        return {};
    if (!text.startsWith("http://", Qt::CaseInsensitive) && !text.startsWith("https://", Qt::CaseInsensitive))
        text.prepend("http://");
    const QUrl url(text, QUrl::StrictMode);
    // "http" as the host: only "http://" was typed.
    return url.isValid() && !url.host().isEmpty() && !QStringList{"http", "https"}.contains(url.host()) ? text : QString();
}

bool isLocalServer(const QString &url)
{
    const QUrl u(url);
    return QStringList{"127.0.0.1", "localhost", "::1"}.contains(u.host()) && u.port(80) == SERVER_PORT;
}

void checkServer(QNetworkAccessManager *net, const QString &url, int timeoutMs, std::function<void(bool, QString)> done)
{
    QNetworkRequest request(QUrl(url + "/"));
    request.setTransferTimeout(timeoutMs);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    QNetworkReply *reply = net->get(request);
    QObject::connect(reply, &QNetworkReply::finished, net, [reply, done = std::move(done)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool html = reply->header(QNetworkRequest::ContentTypeHeader).toString().contains("text/html", Qt::CaseInsensitive)
                          || (reply->isOpen() && reply->peek(500).toLower().contains("<html"));
        if (status == 200 && html && reply->error() == QNetworkReply::NoError)
            done(true, {});
        else if (status == 200 && reply->error() == QNetworkReply::NoError)
            done(false, "Something else than the Diesel page answered there.");
        else if (status)
            done(false, QString("The server answered with HTTP %1.").arg(status));
        else if (reply->error() == QNetworkReply::OperationCanceledError)
            done(false, "No answer.");
        else
            done(false, reply->errorString());
    });
}

bool checkServerNow(QNetworkAccessManager *net, const QString &url, int timeoutMs, QString *why)
{
    QEventLoop loop;
    bool ok = false;
    checkServer(net, url, timeoutMs, [&](bool r, const QString &reason) {
        ok = r;
        if (why)
            *why = reason;
        loop.quit();
    });
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    return ok;
}

// ================================================================ backend on this PC
LocalBackend::LocalBackend(const QString &folder, QObject *parent) : QObject(parent), m_folder(QDir(folder).absolutePath()) {}

LocalBackend::~LocalBackend()
{
    if (m_process)
        m_process->disconnect(this);
    if (m_job) {
        TerminateJobObject(m_job, 0);
        CloseHandle(m_job);
    }
    if (m_process && m_process->state() != QProcess::NotRunning) {
        m_process->kill();
        m_process->waitForFinished(3000);
    }
}

bool LocalBackend::available() const
{
    return QFileInfo(m_folder + "/app.py").isFile() && QFileInfo(m_folder + "/static/index.html").isFile();
}

void LocalBackend::start()
{
    if (m_process)
        return;
    m_pythons.clear();
    for (const char *own : {"/.venv/Scripts/python.exe", "/venv/Scripts/python.exe", "/python/python.exe"})
        if (QFileInfo::exists(m_folder + own))
            m_pythons << m_folder + own;
    for (const char *name : {"py", "python"}) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
            m_pythons << found;
    }
    tryNextPython();
}

// The first Python that has what the backend needs. It says where it really is, because
// "py" only starts another program, which would be left running when this app ends.
void LocalBackend::tryNextPython()
{
    if (m_pythons.isEmpty())
        return giveUp("No Python with the Diesel backend's packages (fastapi, uvicorn) was found on this PC.");
    const QString python = m_pythons.takeFirst();
    m_process = new QProcess(this);
    m_process->setWorkingDirectory(m_folder);
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            m_process->deleteLater();
            tryNextPython();
        }
    });
    connect(m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const QString real = QString::fromUtf8(m_process->readAllStandardOutput()).trimmed();
        m_process->deleteLater();
        if (status == QProcess::NormalExit && code == 0 && QFileInfo(real).isFile())
            run(real);
        else
            tryNextPython();
    });
    m_process->start(python, {"-X", "utf8", "-c", "import sys, fastapi, uvicorn; print(sys.executable)"});
}

void LocalBackend::run(const QString &python)
{
    logInfo("Starting the Diesel backend with " + python);
    const QString data = m_folder + "/data";
    QDir().mkpath(data);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("DIESEL_DATA_DIR", QDir::toNativeSeparators(data));      // the live database
    env.insert("PYTHONUTF8", "1");

    m_process = new QProcess(this);
    m_process->setWorkingDirectory(m_folder);
    m_process->setProcessEnvironment(env);
    m_process->setStandardOutputFile(configPath("backend.log"));
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_process, &QProcess::started, this, [this] {
        m_job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
        if (HANDLE p = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(m_process->processId()))) {
            AssignProcessToJobObject(m_job, p);
            CloseHandle(p);
        }
    });
    const auto stopped = [this] {
        QFile log(configPath("backend.log"));
        QString last;
        if (log.open(QIODevice::ReadOnly)) {
            log.seek(qMax<qint64>(0, log.size() - 4000));
            const QStringList lines = QString::fromUtf8(log.readAll()).split('\n', Qt::SkipEmptyParts);
            last = lines.isEmpty() ? QString() : lines.last().trimmed();
        }
        m_process->deleteLater();
        if (m_job)
            CloseHandle(std::exchange(m_job, nullptr));
        giveUp("The Diesel backend on this PC stopped." + (last.isEmpty() ? QString() : " " + last));
    };
    connect(m_process, &QProcess::finished, this, stopped);
    connect(m_process, &QProcess::errorOccurred, this, [stopped](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            stopped();
    });
    // All network interfaces, so the other PCs can connect too.
    m_process->start(python, {"-m", "uvicorn", "app:app", "--host", "0.0.0.0", "--port", QString::number(SERVER_PORT),
                              "--log-level", "warning", "--no-access-log"});
}

void LocalBackend::giveUp(const QString &reason)
{
    m_process = nullptr;
    logError(reason);
    emit failed(reason);
}
