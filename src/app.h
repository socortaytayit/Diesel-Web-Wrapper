// Puts everything together: main window, title bar, tray icon, and the connection to the server.
#pragma once
#include "server.h"
#include <QJsonObject>
#include <QMainWindow>
#include <QMenu>
#include <QNetworkAccessManager>
#include <QSystemTrayIcon>
#include <QTimer>

class TitleBar;
class WebView;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow();
    WebView *web;
    TitleBar *bar = nullptr;     // Windows messages arrive before it exists
protected:
    void showEvent(QShowEvent *) override;
    void closeEvent(QCloseEvent *) override;
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;
};

class App : public QObject
{
    Q_OBJECT
public:
    explicit App(const QString &folder);
    ~App() override;
    bool start();       // false when there is nothing to open (no server address was given)
private:
    void setServer(const QString &url);
    void openServer();
    void attempt(int round, int left);
    void showProblem(const QString &why);
    void refresh();
    void changeServer();
    void showMain();
    void setZoom(double factor);
    void buildTray();
    void buildTitleBar();

    QJsonObject m_cfg;
    QString m_url;
    QNetworkAccessManager m_net;
    LocalBackend m_backend;
    MainWindow *m_main;
    QSystemTrayIcon m_tray;
    QMenu m_menu, m_more;
    QTimer m_again;             // keeps trying while the server doesn't answer
    int m_round = 0;            // answers for an earlier address or attempt are ignored
    bool m_onPage = false;      // the Diesel page is showing, not one of our messages
    bool m_changing = false;
    bool m_shown = false;
};
