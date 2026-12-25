#include "util.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QMutex>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <windows.h>

// ================================================================ paths
static QString profileDir() { return qEnvironmentVariable("SOCOR_DIESEL_PROFILE_DIR"); }
bool isolatedProfile() { return !profileDir().isEmpty(); }

static QString localAppData()
{
    const QString base = qEnvironmentVariable("LOCALAPPDATA");
    return base.isEmpty() ? QDir::homePath() + "/AppData/Local" : QDir::fromNativeSeparators(base);
}
// The same places the earlier Python version used, so the server address and the sign-in carry over.
QString configDir()
{
    return isolatedProfile() ? QDir(profileDir()).absolutePath() : localAppData() + "/SOCOR/Diesel Monitoring System";
}
QString webviewDataDir()
{
    return isolatedProfile() ? configPath("WebView2")
                             : localAppData() + "/SOCOR Construction Corporation/SOCOR Diesel Monitoring/WebView2_UserData";
}
QString configPath(const QString &name) { return configDir() + "/" + name; }
QString logFile() { return configPath("app.log"); }

// ================================================================ logging
static void writeLog(const char *level, const QString &msg)
{
    static QMutex mutex;
    QMutexLocker lock(&mutex);
    const QString path = logFile();
    if (QFileInfo(path).size() > 1024 * 1024) {
        QFile::remove(path + ".1");
        QFile::rename(path, path + ".1");
    }
    QFile f(path);
    if (f.open(QIODevice::Append))
        f.write((QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss ") + level + " " + msg + "\n").toUtf8());
}
void logInfo(const QString &m) { writeLog("INFO", m); }
void logError(const QString &m) { writeLog("ERROR", m); }

void initLogging()
{
    QDir().mkpath(configDir());
    qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &, const QString &msg) {
        if (type != QtDebugMsg && type != QtInfoMsg)
            writeLog(type == QtWarningMsg ? "WARNING" : "ERROR", "Qt: " + msg);
    });
}

// ================================================================ settings
static QString configFile() { return configPath("desktop_config.json"); }

QJsonObject loadConfig()
{
    QFile f(configFile());
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}
void saveConfig(const QJsonObject &cfg)
{
    const QByteArray data = QJsonDocument(cfg).toJson();
    QSaveFile f(configFile());
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit())
        logError("Couldn't save the settings: " + f.errorString());
}

// ================================================================ start with Windows
static const QString RUN_KEY = QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run");
static const QString RUN_NAME = QStringLiteral("Diesel Monitoring System");

static QString autostartCommand() { return '"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + '"'; }
// Setups before 2.0.0 could put a shortcut in the Startup folder instead.
static QString startupShortcut()
{
    return QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation) + "/Startup/" + RUN_NAME + ".lnk";
}

bool isAutostartEnabled()
{
    if (isolatedProfile())
        return false;
    return QFile::exists(startupShortcut())
           || QSettings(RUN_KEY, QSettings::NativeFormat).value(RUN_NAME).toString().compare(autostartCommand(), Qt::CaseInsensitive) == 0;
}
bool setAutostart(bool enabled)
{
    if (isolatedProfile())
        return false;
    {
        QSettings s(RUN_KEY, QSettings::NativeFormat);
        if (enabled)
            s.setValue(RUN_NAME, autostartCommand());
        else
            s.remove(RUN_NAME);
    }
    if (QFile::exists(startupShortcut()))
        QFile::remove(startupShortcut());
    const bool ok = isAutostartEnabled() == enabled;
    if (!ok)
        logError("Start with Windows: the change wasn't kept");
    return ok;
}

// ================================================================ single instance
static std::wstring instanceName(const char *name)
{
    QString s = QString("Local\\") + name;
    if (isolatedProfile())
        s += QString("-%1").arg(qHash(configDir().toLower()), 0, 16);
    return s.toStdWString();
}

// The lock's name is shared with the installer (AppMutex) and the earlier version.
bool acquireSingleInstanceLock()
{
    SetLastError(0);
    HANDLE h = CreateMutexW(nullptr, FALSE, instanceName("SOCORDieselMonitoringDesktop").c_str());
    if (h && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(h);     // don't keep the other copy's lock alive
        return false;
    }
    return true;            // kept until this process ends; a failure never stops the app from opening
}

static HANDLE g_showEvent = nullptr;
bool createShowMainEvent()
{
    g_showEvent = CreateEventW(nullptr, FALSE, FALSE, instanceName("SOCORDieselShowMain").c_str());
    return g_showEvent != nullptr;
}
bool showMainRequested() { return g_showEvent && WaitForSingleObject(g_showEvent, 0) == WAIT_OBJECT_0; }
bool askRunningCopyToShow()
{
    HANDLE h = OpenEventW(EVENT_MODIFY_STATE, FALSE, instanceName("SOCORDieselShowMain").c_str());
    if (!h)
        return false;
    AllowSetForegroundWindow(ASFW_ANY);
    const bool ok = SetEvent(h);
    CloseHandle(h);
    return ok;
}
