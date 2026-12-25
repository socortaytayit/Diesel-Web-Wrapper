#include "server.h"
#include "util.h"

#include <QDir>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

// Answers every request with the same reply.
class FakeServer : public QTcpServer
{
public:
    explicit FakeServer(const QByteArray &reply)
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this, reply] {
            QTcpSocket *s = nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [s, reply] {
                s->write(reply);
                s->disconnectFromHost();
            });
        });
    }
    QString url() const { return QString("http://127.0.0.1:%1").arg(serverPort()); }
};
static QByteArray reply(const char *status, const char *type, const QByteArray &body)
{
    return QByteArray("HTTP/1.1 ") + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size())
           + "\r\nConnection: close\r\n\r\n" + body;
}
static void write(const QString &path, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}

class Tests : public QObject
{
    Q_OBJECT
    QTemporaryDir m_profile;
    QNetworkAccessManager m_net;
private slots:
    void initTestCase()
    {
        qputenv("SOCOR_DIESEL_PROFILE_DIR", m_profile.path().toUtf8());
        QVERIFY(isolatedProfile());
    }

    void addresses()
    {
        QCOMPARE(normalizeServerUrl(" 192.168.7.243:8002/ "), "http://192.168.7.243:8002");
        QCOMPARE(normalizeServerUrl("https://diesel.local//"), "https://diesel.local");
        QCOMPARE(normalizeServerUrl("diesel-pc:8002"), "http://diesel-pc:8002");
        for (const char *bad : {"", "   ", "http://", "not an address", "1.2.3.4:port"})
            QVERIFY2(normalizeServerUrl(bad).isEmpty(), bad);
        QVERIFY(isLocalServer(LOCAL_SERVER));
        QVERIFY(isLocalServer("http://localhost:8002"));
        QVERIFY(!isLocalServer("http://localhost:8001"));
        QVERIFY(!isLocalServer("http://192.168.7.243:8002"));
    }

    void settings()
    {
        QVERIFY(loadConfig().isEmpty());
        // Settings of the Python version are kept, also the ones this version doesn't know.
        write(configPath("desktop_config.json"), "{\"server_url\": \"http://192.168.7.243:8002\", \"other\": 1}");
        QJsonObject c = loadConfig();
        QCOMPARE(c["server_url"].toString(), "http://192.168.7.243:8002");
        c["zoom"] = 1.25;
        saveConfig(c);
        QCOMPARE(loadConfig()["zoom"].toDouble(), 1.25);
        QCOMPARE(loadConfig()["other"].toInt(), 1);
        QVERIFY(!setAutostart(true));       // never from a throwaway profile
    }

    void singleInstance()
    {
        QVERIFY(acquireSingleInstanceLock());
        QVERIFY(!acquireSingleInstanceLock());
        QVERIFY(!askRunningCopyToShow());
        QVERIFY(createShowMainEvent());
        QVERIFY(!showMainRequested());
        QVERIFY(askRunningCopyToShow());
        QVERIFY(showMainRequested());
        QVERIFY(!showMainRequested());
    }

    void checking()
    {
        QString why;
        FakeServer good(reply("200 OK", "text/html; charset=utf-8", "<!doctype html><html></html>"));
        QVERIFY(checkServerNow(&m_net, good.url(), 3000, &why));
        FakeServer json(reply("200 OK", "application/json", "{}"));
        QVERIFY(!checkServerNow(&m_net, json.url(), 3000, &why));
        FakeServer broken(reply("500 Internal Server Error", "text/html", "<html>"));
        QVERIFY(!checkServerNow(&m_net, broken.url(), 3000, &why));
        QVERIFY2(why.contains("500"), qPrintable(why));
        QTcpServer silent;
        silent.listen(QHostAddress::LocalHost);
        QVERIFY(!checkServerNow(&m_net, QString("http://127.0.0.1:%1").arg(silent.serverPort()), 700, &why));
        QVERIFY(!why.isEmpty());
    }

    // Runs a stand-in for the backend with the Python of this PC.
    void backend()
    {
        QTemporaryDir dir;
        LocalBackend b(dir.path());
        QVERIFY(!b.available());
        write(dir.filePath("app.py"), "app = 'the app'\n");
        write(dir.filePath("static/index.html"), "<html>");
        QVERIFY(b.available());

        if (QStandardPaths::findExecutable("py").isEmpty() && QStandardPaths::findExecutable("python").isEmpty())
            QSKIP("No Python here");
        if (checkServerNow(&m_net, LOCAL_SERVER, 700))
            QSKIP("Port 8002 is in use");
        write(dir.filePath("fastapi.py"), "");
        write(dir.filePath("uvicorn.py"), R"(
import os, sys
if __name__ == '__main__':
    import importlib, http.server
    sys.path.insert(0, os.getcwd())
    assert importlib.import_module('app').app == 'the app'
    assert os.path.isdir(os.environ['DIESEL_DATA_DIR'])
    port = int(sys.argv[sys.argv.index('--port') + 1])
    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200); self.send_header('Content-Type', 'text/html'); self.end_headers(); self.wfile.write(b'<html>')
        def log_message(self, *a): pass
    http.server.HTTPServer(('127.0.0.1', port), H).serve_forever()
)");
        {
            LocalBackend run(dir.path());
            QSignalSpy failed(&run, &LocalBackend::failed);
            run.start();
            QTRY_VERIFY_WITH_TIMEOUT(checkServerNow(&m_net, LOCAL_SERVER, 1000) || !failed.isEmpty(), 25000);
            QVERIFY2(failed.isEmpty(), qPrintable(failed.value(0).value(0).toString()));
        }
        QVERIFY(!checkServerNow(&m_net, LOCAL_SERVER, 1000));      // it ends with the app

        write(dir.filePath("app.py"), "raise RuntimeError('broken on purpose')\n");
        LocalBackend bad(dir.path());
        QSignalSpy failed(&bad, &LocalBackend::failed);
        bad.start();
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 25000);
        QVERIFY2(failed[0][0].toString().contains("broken on purpose"), qPrintable(failed[0][0].toString()));
        QVERIFY(!bad.running());
    }
};

QTEST_GUILESS_MAIN(Tests)
#include "tests.moc"
