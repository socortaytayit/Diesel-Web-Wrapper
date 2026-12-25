// The Diesel server: its address, checking that it answers, and running it on this PC.
#pragma once
#include <QObject>
#include <QStringList>
#include <functional>

class QNetworkAccessManager;
class QProcess;

QString normalizeServerUrl(QString text);
bool isLocalServer(const QString &url);     // the address the backend on this PC would have

// Asks for the web page itself: an open port alone doesn't mean the page will load.
// `done` gets whether it came, and otherwise the reason.
void checkServer(QNetworkAccessManager *net, const QString &url, int timeoutMs, std::function<void(bool, QString)> done);
bool checkServerNow(QNetworkAccessManager *net, const QString &url, int timeoutMs, QString *why = nullptr);

// Runs app.py from `folder` with the Python installed on this PC (server or standalone PC).
class LocalBackend : public QObject
{
    Q_OBJECT
public:
    explicit LocalBackend(const QString &folder, QObject *parent = nullptr);
    ~LocalBackend() override;
    bool available() const;         // app.py and static/index.html are there
    bool running() const { return m_process != nullptr; }
    void start();
signals:
    void failed(const QString &reason);
private:
    void tryNextPython();
    void run(const QString &python);
    void giveUp(const QString &reason);
    QString m_folder;
    QStringList m_pythons;
    QProcess *m_process = nullptr;
    void *m_job = nullptr;          // ends the backend together with this app, even after a crash
};
