#include "app.h"
#include "titlebar.h"
#include "util.h"
#include "webview.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QInputDialog>
#include <QMessageBox>
#include <QUrl>
#include <windows.h>
#include <iterator>
#include <utility>

static QString u8(const char *s) { return QString::fromUtf8(s); }
static HWND hwndOf(const QWidget *w) { return reinterpret_cast<HWND>(w->winId()); }
static const QString ASK_ADDRESS = QStringLiteral("Server address (e.g. 192.168.7.243:8002):");

// A full-window message in the colours of the Diesel page's sidebar.
static QString messagePage(const QString &title, const QString &html)
{
    return "<!doctype html><meta charset=utf-8><style>body{margin:0;height:100vh;display:grid;place-items:center;background:#121317;"
           "color:#f5f6f8;font:14px/1.6 'Segoe UI',sans-serif;user-select:none;cursor:default}main{max-width:560px;padding:24px;text-align:center}"
           "h1{font-size:22px;font-weight:600;margin:0 0 10px}p{color:#a7adb8;margin:8px 0}b{color:#f5f6f8;font-weight:600}</style>"
           "<main><h1>" + title + "</h1>" + html + "</main>";
}

// ================================================================ main window
MainWindow::MainWindow() : web(new WebView(webviewDataDir(), this))
{
    setWindowTitle(APP_NAME);
    resize(1440, 900);
    setMinimumSize(720, 480);
    setCentralWidget(web);
    bar = new TitleBar(this);
    setMenuWidget(bar);
}
bool MainWindow::nativeEvent(const QByteArray &type, void *message, qintptr *result)
{
    return (bar && bar->nativeEvent(message, result)) || QMainWindow::nativeEvent(type, message, result);
}
void MainWindow::showEvent(QShowEvent *e)
{
    QMainWindow::showEvent(e);
    SetWindowPos(hwndOf(this), nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);     // use our title bar
    if (bar->internalWinId())       // see main.cpp; the release build stops on this
        logError("The title bar is a window of its own, so the window can't be moved or resized");
}
void MainWindow::closeEvent(QCloseEvent *e)     // the app keeps running in the tray
{
    e->ignore();
    hide();
}

// ================================================================ start
App::App(const QString &folder) : m_cfg(loadConfig()), m_backend(folder), m_main(new MainWindow)
{
    m_url = normalizeServerUrl(m_cfg["server_url"].toString());
    if (m_url.isEmpty())
        m_url = LOCAL_SERVER;

    connect(m_main->web, &WebView::loaded, this, [this] {
        m_main->web->setZoom(m_cfg["zoom"].toDouble(1));        // a new page starts at 100%
        if (m_onPage)
            m_main->bar->setRefreshing(false);
    });
    connect(m_main->web, &WebView::unavailable, this, [this](const QString &why) {
        QMessageBox::warning(m_main, APP_NAME, "The Diesel page can't be shown because Microsoft Edge WebView2 didn't start on this PC.\n\n" + why
                                                   + "\n\nInstall the WebView2 Runtime from Microsoft, then open the app again.");
    }, Qt::QueuedConnection);
    connect(&m_backend, &LocalBackend::failed, this, [this](const QString &why) {
        if (isLocalServer(m_url) && !m_onPage)
            showProblem(why);
    }, Qt::QueuedConnection);
    m_again.setInterval(5000);
    connect(&m_again, &QTimer::timeout, this, [this] {
        checkServer(&m_net, m_url, 4000, [this, round = m_round](bool ok, const QString &) {
            if (ok && round == m_round && !m_onPage)
                openServer();
        });
    });
}

App::~App()
{
    m_tray.hide();
    delete m_main;
}

bool App::start()
{
    // A PC without the server files has to be told where the server is, once.
    if (m_cfg["server_url"].toString().isEmpty() && !m_backend.available() && !checkServerNow(&m_net, m_url, 1500)) {
        QString text;
        for (;;) {
            bool ok = false;
            text = QInputDialog::getText(nullptr, APP_NAME, "Enter the address of the PC that runs the Diesel server.\n\n" + ASK_ADDRESS,
                                         QLineEdit::Normal, text, &ok);
            if (!ok) {
                QMessageBox::information(nullptr, APP_NAME, "No server address was entered, so the app will close.\n\n"
                                                            "Open it again when you have the address of the Diesel server.");
                return false;
            }
            if (!normalizeServerUrl(text).isEmpty())
                break;
        }
        m_cfg["server_url"] = m_url = normalizeServerUrl(text);
        saveConfig(m_cfg);
    }

    buildTray();
    buildTitleBar();
    // A second launch (Start menu, desktop shortcut) brings this window up.
    if (createShowMainEvent()) {
        auto *watch = new QTimer(this);
        connect(watch, &QTimer::timeout, this, [this] { if (showMainRequested()) showMain(); });
        watch->start(400);
    }
    setServer(m_url);
    showMain();
    return true;
}

// ================================================================ server
void App::setServer(const QString &url)
{
    m_url = url;
    logInfo("Server: " + url);
    m_main->bar->server->setToolTip("Connected to " + url + "\nClick to use another server");
    openServer();
}

// Opens the page once the server answers, so nobody ends up with a blank window while the
// network or the server is still starting.
void App::openServer()
{
    ++m_round;
    m_onPage = false;
    m_again.stop();
    m_main->bar->setRefreshing(true);
    m_main->web->showHtml(messagePage("Opening Diesel Monitoring" + u8("…"), "<p>" + m_url.toHtmlEscaped() + "</p>"));
    attempt(m_round, 3);
}

void App::attempt(int round, int left)
{
    checkServer(&m_net, m_url, 4000, [this, round, left](bool ok, const QString &why) {
        if (round != m_round)
            return;
        if (ok) {
            m_onPage = true;
            m_again.stop();
            m_main->web->load(m_url + "/");
            // Also when the page never finishes loading.
            QTimer::singleShot(8000, m_main->bar, [bar = m_main->bar] { bar->setRefreshing(false); });
            return;
        }
        int next = left - 1;
        if (isLocalServer(m_url) && m_backend.available() && !m_backend.running()) {
            m_backend.start();
            next = 40;          // it may take a while to start the first time
        }
        if (next > 0)
            QTimer::singleShot(700, this, [this, round, next] { if (round == m_round) attempt(round, next); });
        else
            showProblem(why);
    });
}

void App::showProblem(const QString &why)
{
    ++m_round;
    m_onPage = false;
    logError("Can't open " + m_url + ": " + why);
    m_main->bar->setRefreshing(false);
    m_main->web->showHtml(messagePage("Can't reach the Diesel server",
        "<p><b>" + m_url.toHtmlEscaped() + "</b><br>" + why.toHtmlEscaped() + "</p>"
        "<p>Check that the server PC is on and running the Diesel system, that both PCs are on the same network, and that "
        "its firewall allows port " + QString::number(QUrl(m_url).port(80)) + ".</p>"
        "<p>If the address changed, click <b>Server / IP</b> above. The page opens by itself once the server answers.</p>"));
    m_again.start();
}

// Loads everything from the server again, not from the browser's cache.
void App::refresh()
{
    if (!m_onPage)
        return openServer();
    m_main->bar->setRefreshing(true);
    checkServer(&m_net, m_url, 4000, [this, round = m_round](bool ok, const QString &why) {
        if (round != m_round)
            return;
        if (ok) {
            m_main->web->hardRefresh();
            QTimer::singleShot(8000, m_main->bar, [bar = m_main->bar] { bar->setRefreshing(false); });
            return;
        }
        // Keep the page: it may hold something that isn't saved yet.
        m_main->bar->setRefreshing(false);
        QMessageBox::warning(m_main, APP_NAME, "The Diesel server doesn't answer right now, so the page wasn't refreshed.\n\n" + m_url + "\n" + why);
    });
}

void App::changeServer()
{
    if (m_changing)     // already asked from the tray
        return m_main->activateWindow();
    m_changing = true;
    if (!m_main->isVisible() || m_main->isMinimized())
        showMain();
    bool ok = false;
    const QString text = QInputDialog::getText(m_main, APP_NAME, ASK_ADDRESS, QLineEdit::Normal, m_url, &ok);
    const QString url = normalizeServerUrl(text);
    if (ok && url.isEmpty()) {
        QMessageBox::warning(m_main, APP_NAME, "That isn't a valid server address.");
    } else if (ok) {
        QString why;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const bool answers = checkServerNow(&m_net, url, 3000, &why) || (isLocalServer(url) && m_backend.available());
        QApplication::restoreOverrideCursor();
        if (answers || QMessageBox::question(m_main, APP_NAME, "Couldn't reach the Diesel server at:\n" + url + "\n\n" + why + "\n\nUse it anyway?",
                                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
            m_cfg["server_url"] = url;
            saveConfig(m_cfg);
            setServer(url);
        }
    }
    m_changing = false;
}

// ================================================================ window, tray, title bar
void App::showMain()
{
    if (std::exchange(m_shown, true)) {     // keep the size it was given since the app started
        m_main->setWindowState(m_main->windowState() & ~Qt::WindowMinimized);
        m_main->show();
    } else {
        m_main->showMaximized();
    }
    m_main->raise();
    m_main->activateWindow();
    // Windows may ignore the above for a background app; a moment as "always on top" gets through.
    const HWND h = hwndOf(m_main);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(h);
    QTimer::singleShot(150, m_main, [h] { SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); });
}

void App::buildTray()
{
    m_tray.setIcon(QApplication::windowIcon());
    m_tray.setToolTip(APP_NAME);
    m_menu.addAction("Open", this, &App::showMain);
    m_menu.addAction("Refresh", this, [this] {
        showMain();
        refresh();
    });
    m_menu.addSeparator();

    // From here on the title bar's menu has the same entries.
    m_more.addAction("Open in browser", this, [this] { QDesktopServices::openUrl(m_url); });
    m_more.addSeparator();
    QList<QAction *> both;
    auto *autostart = new QAction("Start with Windows", this);
    autostart->setCheckable(true);
    autostart->setChecked(isAutostartEnabled());
    connect(autostart, &QAction::triggered, this, [this, autostart](bool on) {
        if (setAutostart(on))
            return;
        autostart->setChecked(isAutostartEnabled());
        QMessageBox::warning(m_main, APP_NAME, "Couldn't change the \"Start with Windows\" setting.");
    });
    auto *server = new QAction(u8("Change server address…"), this);
    connect(server, &QAction::triggered, this, &App::changeServer);
    auto *log = new QAction("Open log file", this);
    connect(log, &QAction::triggered, this, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(logFile())); });
    auto *version = new QAction("Version " + APP_VERSION, this);
    version->setEnabled(false);
    auto *line = new QAction(this);
    line->setSeparator(true);
    auto *quit = new QAction("Quit", this);
    connect(quit, &QAction::triggered, qApp, &QCoreApplication::quit);
    both << autostart << server << log << version << line << quit;
    m_menu.addActions(both);
    m_more.addActions(both);

    m_tray.setContextMenu(&m_menu);
    connect(&m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick)
            showMain();
    });
    m_tray.show();
}

void App::buildTitleBar()
{
    TitleBar *bar = m_main->bar;
    connect(bar->refresh, &QAbstractButton::clicked, this, &App::refresh);
    connect(bar->server, &QAbstractButton::clicked, this, &App::changeServer);
    const auto step = [this](int by) {
        static const double steps[] = {0.67, 0.75, 0.8, 0.9, 1, 1.1, 1.25, 1.5, 1.75, 2};
        const double now = m_cfg["zoom"].toDouble(1);
        int i = 0;
        while (i < int(std::size(steps)) - 1 && steps[i] < now - 0.001)
            ++i;
        setZoom(steps[qBound(0, i + by, int(std::size(steps)) - 1)]);
    };
    connect(bar->zoomOut, &QAbstractButton::clicked, this, [step] { step(-1); });
    connect(bar->zoomIn, &QAbstractButton::clicked, this, [step] { step(1); });
    connect(bar->zoomReset, &QAbstractButton::clicked, this, [this] { setZoom(1); });
    connect(m_main->web, &WebView::shortcut, this, [this, step](const QString &name) {
        if (name == "refresh")
            refresh();
        else if (name == "zoomReset")
            setZoom(1);
        else
            step(name == "zoomIn" ? 1 : -1);
    });
    setZoom(qBound(0.67, m_cfg["zoom"].toDouble(1), 2.0));
    connect(bar->more, &QAbstractButton::clicked, this, [this, bar] {
        m_more.popup(bar->more->mapToGlobal(QPoint(bar->more->width() - m_more.sizeHint().width(), bar->more->height() + 4)));
    });
}

void App::setZoom(double factor)
{
    m_main->web->setZoom(factor);
    m_main->bar->setZoom(factor);
    if (qAbs(m_cfg["zoom"].toDouble(1) - factor) > 0.001) {
        m_cfg["zoom"] = factor;
        saveConfig(m_cfg);
    }
}
