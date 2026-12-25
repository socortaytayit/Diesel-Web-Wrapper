#include "webview.h"
#include "util.h"

#include <QDesktopServices>
#include <QEvent>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <atomic>
#include <functional>

#include <windows.h>
#include <WebView2.h>

// ---------------------------------------------------------------- COM helper
// One callback object for every WebView2 event/completion interface.
template <class Interface, class... Args>
class Handler : public Interface
{
public:
    Handler(REFIID iid, std::function<void(Args...)> fn) : m_iid(iid), m_fn(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **out) override
    {
        if (!out)
            return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, m_iid)) {
            *out = static_cast<Interface *>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG n = --m_refs;
        if (!n)
            delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override
    {
        m_fn(args...);
        return S_OK;
    }
private:
    virtual ~Handler() = default;
    std::atomic<ULONG> m_refs{0};
    IID m_iid;
    std::function<void(Args...)> m_fn;
};

template <class T>
struct Ref {        // releases on scope exit
    T *p = nullptr;
    ~Ref() { if (p) p->Release(); }
    T **operator&() { return &p; }
    T *operator->() const { return p; }
    explicit operator bool() const { return p; }
};

static QString takeString(LPWSTR s)
{
    const QString r = QString::fromWCharArray(s ? s : L"");
    CoTaskMemFree(s);
    return r;
}

// ---------------------------------------------------------------- widget
WebView::WebView(const QString &userDataDir, QWidget *parent) : QWidget(parent), m_dataDir(userDataDir)
{
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::StrongFocus);
}

WebView::~WebView() { release(); }

void WebView::fail(const QString &what, long hr)
{
    const QString msg = QString("%1 (0x%2)").arg(what).arg(quint32(hr), 8, 16, QChar('0'));
    logError("WebView2: " + msg);
    emit unavailable(msg);
}

// Started the first time the window is shown, so the browser uses no memory until then.
void WebView::init()
{
    m_started = true;
    using CreateEnv = HRESULT(STDAPICALLTYPE *)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions *,
                                                ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *);
    static HMODULE loader = LoadLibraryExW(L"WebView2Loader.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
    const auto create = loader ? reinterpret_cast<CreateEnv>(
                                     reinterpret_cast<void *>(GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions")))
                               : nullptr;
    if (!create)
        return fail("WebView2Loader.dll is missing", HRESULT_FROM_WIN32(GetLastError()));

    QPointer<WebView> self(this);
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    using EnvHandler = Handler<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment *>;
    using CtlHandler = Handler<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller *>;
    const HRESULT hr = create(nullptr, m_dataDir.toStdWString().c_str(), nullptr,
        new EnvHandler(IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
            [self, hwnd](HRESULT hr, ICoreWebView2Environment *env) {
                if (!self)
                    return;
                if (FAILED(hr) || !env)
                    return self->fail("The WebView2 runtime couldn't start", hr);
                env->CreateCoreWebView2Controller(hwnd,
                    new CtlHandler(IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
                        [self](HRESULT hr, ICoreWebView2Controller *c) {
                            if (!self)
                                return;
                            if (FAILED(hr) || !c)
                                return self->fail("The browser view couldn't be created", hr);
                            self->onController(c);
                        }));
            }));
    if (FAILED(hr))
        fail("The WebView2 runtime isn't installed", hr);
}

void WebView::onController(ICoreWebView2Controller *c)
{
    m_controller = c;
    c->AddRef();
    c->get_CoreWebView2(&m_view);
    QPointer<WebView> self(this);
    EventRegistrationToken tok;

    Ref<ICoreWebView2Settings> s;
    m_view->get_Settings(&s);
    s->put_AreDevToolsEnabled(FALSE);
    s->put_IsZoomControlEnabled(FALSE);     // the title bar does that
    Ref<ICoreWebView2Settings3> s3;
    if (SUCCEEDED(s->QueryInterface(IID_ICoreWebView2Settings3, reinterpret_cast<void **>(&s3))))
        s3->put_AreBrowserAcceleratorKeysEnabled(FALSE);

    // Links that want a new window open in the person's own browser.
    m_view->add_NewWindowRequested(new Handler<ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *>(
        IID_ICoreWebView2NewWindowRequestedEventHandler, [](ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *a) {
            LPWSTR uri = nullptr;
            a->get_Uri(&uri);
            const QUrl url(takeString(uri));
            a->put_Handled(TRUE);
            if (QStringList{"http", "https", "mailto", "tel"}.contains(url.scheme()))
                QTimer::singleShot(0, [url] { QDesktopServices::openUrl(url); });
        }), &tok);

    m_view->add_ContainsFullScreenElementChanged(new Handler<ICoreWebView2ContainsFullScreenElementChangedEventHandler, ICoreWebView2 *, IUnknown *>(
        IID_ICoreWebView2ContainsFullScreenElementChangedEventHandler, [self](ICoreWebView2 *v, IUnknown *) {
            BOOL on = FALSE;
            v->get_ContainsFullScreenElement(&on);
            if (self)
                QMetaObject::invokeMethod(self, [self, on] { if (self) self->onFullScreen(on); }, Qt::QueuedConnection);
        }), &tok);

    m_view->add_ProcessFailed(new Handler<ICoreWebView2ProcessFailedEventHandler, ICoreWebView2 *, ICoreWebView2ProcessFailedEventArgs *>(
        IID_ICoreWebView2ProcessFailedEventHandler, [self](ICoreWebView2 *, ICoreWebView2ProcessFailedEventArgs *a) {
            COREWEBVIEW2_PROCESS_FAILED_KIND kind;
            a->get_ProcessFailedKind(&kind);
            logError(QString("WebView2: a browser process stopped (kind %1)").arg(int(kind)));
            if (self && kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED)
                QTimer::singleShot(1000, self, [self] { self->recreate(); });
            else if (self && kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED)
                QTimer::singleShot(500, self, [self] { if (self->m_view) self->m_view->Reload(); });
        }), &tok);

    // The browser's own shortcuts are off; these are the ones the title bar offers.
    c->add_AcceleratorKeyPressed(new Handler<ICoreWebView2AcceleratorKeyPressedEventHandler, ICoreWebView2Controller *, ICoreWebView2AcceleratorKeyPressedEventArgs *>(
        IID_ICoreWebView2AcceleratorKeyPressedEventHandler, [self](ICoreWebView2Controller *, ICoreWebView2AcceleratorKeyPressedEventArgs *a) {
            COREWEBVIEW2_KEY_EVENT_KIND kind;
            UINT key = 0;
            a->get_KeyEventKind(&kind);
            a->get_VirtualKey(&key);
            if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN || !self || GetKeyState(VK_MENU) < 0)
                return;
            const bool ctrl = GetKeyState(VK_CONTROL) < 0;
            const QString name = key == VK_F5 || (ctrl && key == 'R')                       ? "refresh"
                                 : ctrl && (key == VK_OEM_PLUS || key == VK_ADD)            ? "zoomIn"
                                 : ctrl && (key == VK_OEM_MINUS || key == VK_SUBTRACT)      ? "zoomOut"
                                 : ctrl && (key == '0' || key == VK_NUMPAD0)                ? "zoomReset"
                                                                                            : "";
            if (name.isEmpty())
                return;
            a->put_Handled(TRUE);
            QMetaObject::invokeMethod(self, [self, name] { if (self) emit self->shortcut(name); }, Qt::QueuedConnection);
        }), &tok);
    c->put_ZoomFactor(m_zoom);

    Ref<ICoreWebView2_2> v2;
    if (SUCCEEDED(m_view->QueryInterface(IID_ICoreWebView2_2, reinterpret_cast<void **>(&v2))))
        v2->add_DOMContentLoaded(new Handler<ICoreWebView2DOMContentLoadedEventHandler, ICoreWebView2 *, ICoreWebView2DOMContentLoadedEventArgs *>(
            IID_ICoreWebView2DOMContentLoadedEventHandler, [self](ICoreWebView2 *, ICoreWebView2DOMContentLoadedEventArgs *) {
                if (self)
                    QMetaObject::invokeMethod(self, [self] { if (self) emit self->loaded(); }, Qt::QueuedConnection);
            }), &tok);

    updateBounds();
    m_controller->put_IsVisible(isVisible());
    if (window())
        window()->installEventFilter(this);

    navigate();
}

// The whole browser stopped: start it again and reopen the page. Gives up when it
// keeps happening, so a broken browser can't loop forever.
void WebView::recreate()
{
    release();
    const qint64 now = qint64(GetTickCount64());
    m_crashes.removeIf([now](qint64 t) { return now - t > 60000; });
    m_crashes << now;
    if (m_crashes.size() > 3)
        return fail("The browser keeps stopping", E_FAIL);
    logInfo("WebView2: starting the browser again");
    m_started = false;
    if (isVisible())
        init();
}

void WebView::release()
{
    if (auto *c = std::exchange(m_controller, nullptr)) {
        c->Close();
        c->Release();
    }
    if (auto *v = std::exchange(m_view, nullptr))
        v->Release();
}

void WebView::setZoom(double factor)
{
    m_zoom = factor;
    if (m_controller)
        m_controller->put_ZoomFactor(factor);
}

void WebView::load(const QString &url)
{
    m_url = url;
    m_html.clear();
    navigate();
}

void WebView::showHtml(const QString &html)
{
    m_html = html;
    m_url.clear();
    navigate();
}

void WebView::navigate()
{
    if (!m_view)
        return;         // done once the browser has started
    if (!m_html.isEmpty())
        m_view->NavigateToString(m_html.toStdWString().c_str());
    else if (!m_url.isEmpty())
        m_view->Navigate(m_url.toStdWString().c_str());
}

void WebView::hardRefresh()
{
    if (m_view && FAILED(m_view->CallDevToolsProtocolMethod(L"Page.reload", L"{\"ignoreCache\":true}", nullptr)))
        m_view->Reload();
}

void WebView::onFullScreen(bool on)
{
    QWidget *w = window();
    if (on) {
        m_beforeFullScreen = w->windowState();
        w->showFullScreen();
    } else if (w->isFullScreen()) {
        w->setWindowState(m_beforeFullScreen);
    }
}

void WebView::updateBounds()
{
    if (!m_controller)
        return;
    RECT r;
    GetClientRect(reinterpret_cast<HWND>(winId()), &r);     // real pixels, whatever the display scaling
    m_controller->put_Bounds(r);
}

void WebView::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    if (!m_started)
        QTimer::singleShot(0, this, &WebView::init);
    if (m_controller) {
        m_controller->put_IsVisible(TRUE);
        updateBounds();
    }
}
void WebView::hideEvent(QHideEvent *e)
{
    if (m_controller)
        m_controller->put_IsVisible(FALSE);
    QWidget::hideEvent(e);
}
void WebView::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    updateBounds();
}
void WebView::moveEvent(QMoveEvent *e)
{
    QWidget::moveEvent(e);
    if (m_controller)
        m_controller->NotifyParentWindowPositionChanged();
}
void WebView::focusInEvent(QFocusEvent *e)
{
    QWidget::focusInEvent(e);
    if (m_controller)
        m_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}
bool WebView::eventFilter(QObject *o, QEvent *e)
{
    if (m_controller && o == window()) {
        if (e->type() == QEvent::Move)
            m_controller->NotifyParentWindowPositionChanged();      // keeps menus and tooltips in place
        else if (e->type() == QEvent::WindowActivate)
            QTimer::singleShot(0, this, [this] {
                if (m_controller && window()->isActiveWindow() && isVisible())
                    m_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            });
    }
    return QWidget::eventFilter(o, e);
}
