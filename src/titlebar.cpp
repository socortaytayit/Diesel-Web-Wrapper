#include "titlebar.h"
#include "util.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QMainWindow>
#include <QPainter>
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>

static constexpr int BAR_H = 34;
// "Segoe Fluent Icons" on Windows 11, "Segoe MDL2 Assets" on Windows 10: the same codes.
static QFont iconFont(int px)
{
    QFont f(QStringList{"Segoe Fluent Icons", "Segoe MDL2 Assets"});
    f.setPixelSize(px);
    return f;
}
static QFont textFont(int px)
{
    QFont f("Segoe UI");
    f.setPixelSize(px);
    return f;
}

// ================================================================ buttons
TitleButton::TitleButton(QChar glyph, const QString &text, const QString &tip, QWidget *parent) : QAbstractButton(parent), m_glyph(glyph)
{
    setText(text);
    setToolTip(tip);
    setAccessibleName(text.isEmpty() ? tip : text);
    setFocusPolicy(Qt::NoFocus);        // the page keeps the keyboard
    setAttribute(Qt::WA_Hover);
}
QSize TitleButton::sizeHint() const
{
    if (wide)
        return {46, BAR_H};
    const int text = this->text().isEmpty() ? 0 : QFontMetrics(textFont(12)).horizontalAdvance(this->text());
    return {(m_glyph.isNull() ? 0 : 14) + (text && !m_glyph.isNull() ? 7 : 0) + text + 18, BAR_H - 8};
}
void TitleButton::setNcHover(bool on, bool down)
{
    if (m_ncHover == on && m_ncDown == down)
        return;
    m_ncHover = on;
    m_ncDown = down;
    update();
}
void TitleButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool hover = underMouse() || m_ncHover, down = isDown() || m_ncDown;
    QColor text = textColor;
    if (hover && isEnabled()) {
        QColor back = closes ? QColor("#c42b1c") : hoverColor;
        if (down)
            back.setAlphaF(back.alphaF() * 0.7f);
        if (closes)
            text = Qt::white;
        p.setPen(Qt::NoPen);
        p.setBrush(back);
        if (wide)
            p.drawRect(rect());
        else
            p.drawRoundedRect(rect(), 5, 5);
    }
    if (!isEnabled())
        text.setAlphaF(0.5f);
    p.setPen(text);
    QRect r = rect();
    if (!m_glyph.isNull()) {
        p.setFont(iconFont(wide ? 10 : 14));
        if (this->text().isEmpty()) {
            p.drawText(r, Qt::AlignCenter, m_glyph);
            return;
        }
        p.drawText(QRect(9, 0, 14, height()), Qt::AlignCenter, m_glyph);
        r.setLeft(30);
        p.setFont(textFont(12));
        p.drawText(r, Qt::AlignVCenter | Qt::AlignLeft, this->text());
        return;
    }
    p.setFont(textFont(12));
    p.drawText(r, Qt::AlignCenter, this->text());
}

// ================================================================ bar
TitleBar::TitleBar(QMainWindow *window) : QWidget(window), m_window(window)
{
    setFixedHeight(BAR_H);
    refresh = new TitleButton(QChar(0xE72C), "Refresh", "Refresh the page (F5)", this);
    server = new TitleButton(QChar(0xE713), "Server / IP", {}, this);       // its tip shows the address
    zoomOut = new TitleButton(QChar(0xE738), {}, "Smaller (Ctrl and -)", this);
    zoomReset = new TitleButton(QChar(), "100%", "Back to normal size (Ctrl and 0)", this);
    zoomIn = new TitleButton(QChar(0xE710), {}, "Larger (Ctrl and +)", this);
    more = new TitleButton(QChar(0xE712), {}, "More options", this);
    minimize = new TitleButton(QChar(0xE921), {}, "Minimize", this);
    maximize = new TitleButton(QChar(0xE922), {}, {}, this);        // no tip: Windows shows its snap layouts there
    maximize->setAccessibleName("Maximize or restore");
    close = new TitleButton(QChar(0xE8BB), {}, "Close (keeps running in the system tray)", this);
    minimize->wide = maximize->wide = close->wide = close->closes = true;

    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(2);
    lay->addSpacing(8 + 18 + 8 + QFontMetrics(textFont(12)).horizontalAdvance(APP_NAME) + 14);      // icon and title, see paintEvent
    for (QWidget *b : {refresh, server})
        lay->addWidget(b, 0, Qt::AlignVCenter);
    lay->addSpacing(8);
    for (QWidget *b : {zoomOut, zoomReset, zoomIn})
        lay->addWidget(b, 0, Qt::AlignVCenter);
    lay->addStretch(1);
    lay->addWidget(more, 0, Qt::AlignVCenter);
    lay->addSpacing(6);
    for (QWidget *b : {minimize, maximize, close})
        lay->addWidget(b);
    connect(minimize, &QAbstractButton::clicked, m_window, &QWidget::showMinimized);
    connect(close, &QAbstractButton::clicked, m_window, &QWidget::close);
    m_window->installEventFilter(this);
    setColors("#18191e", "#eceef0");
}

void TitleBar::setColors(const QColor &background, const QColor &text)
{
    m_background = background;
    m_text = text;
    QColor hover = text;
    hover.setAlphaF(0.14f);
    for (auto *b : findChildren<TitleButton *>()) {
        b->textColor = text;
        b->hoverColor = hover;
    }
    update();
    const COLORREF border = RGB(background.red(), background.green(), background.blue());
    const HWND h = reinterpret_cast<HWND>(m_window->winId());
    DwmSetWindowAttribute(h, 34 /* DWMWA_BORDER_COLOR, Windows 11 */, &border, sizeof border);
}
void TitleBar::setZoom(double factor)
{
    zoomReset->setText(QString("%1%").arg(qRound(factor * 100)));
    zoomReset->updateGeometry();
    zoomReset->update();
}
void TitleBar::setRefreshing(bool on)
{
    refresh->setEnabled(!on);
}

void TitleBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), m_background);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    m_window->windowIcon().paint(&p, QRect(8, (height() - 18) / 2, 18, 18));
    QColor c = m_text;
    if (!m_window->isActiveWindow())
        c.setAlphaF(0.6f);
    p.setPen(c);
    p.setFont(textFont(12));
    p.drawText(QRect(34, 0, 300, height()), Qt::AlignVCenter, APP_NAME);
}

bool TitleBar::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_window) {
        if (e->type() == QEvent::WindowStateChange) {
            setVisible(!m_window->isFullScreen());
            maximize->setGlyph(QChar(m_window->isMaximized() ? 0xE923 : 0xE922));
        } else if (e->type() == QEvent::ActivationChange) {
            update();
        }
    }
    return QWidget::eventFilter(o, e);
}

// ================================================================ behaving like a title bar
static int frameHeight(HWND h)
{
    const UINT dpi = GetDpiForWindow(h);
    return GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

bool TitleBar::nativeEvent(void *message, qintptr *result)
{
    const MSG *m = static_cast<MSG *>(message);
    const HWND h = m->hwnd;
    const bool full = m_window->isFullScreen();
    switch (m->message) {
    case WM_NCCALCSIZE: {       // our bar takes the place of Windows' one; the other edges stay
        if (!m->wParam || full)
            return false;
        RECT &r = reinterpret_cast<NCCALCSIZE_PARAMS *>(m->lParam)->rgrc[0];
        const LONG top = r.top;
        *result = DefWindowProcW(h, WM_NCCALCSIZE, m->wParam, m->lParam);
        r.top = top;
        if (IsZoomed(h)) {
            r.top += frameHeight(h);
            APPBARDATA bar = {};
            bar.cbSize = sizeof bar;
            if (SHAppBarMessage(ABM_GETSTATE, &bar) & ABS_AUTOHIDE)
                r.bottom -= 2;      // leaves the edge that brings back a hidden taskbar
        }
        return true;
    }
    case WM_NCHITTEST: {
        if (full || !isVisible())
            return false;
        const LRESULT usual = DefWindowProcW(h, WM_NCHITTEST, m->wParam, m->lParam);
        if (usual != HTCLIENT) {
            *result = usual;
            return true;
        }
        POINT p{GET_X_LPARAM(m->lParam), GET_Y_LPARAM(m->lParam)};
        ScreenToClient(h, &p);
        const double scale = devicePixelRatioF();
        const QPoint at = mapFrom(m_window, QPoint(qFloor(p.x / scale), qFloor(p.y / scale)));
        if (!rect().contains(at))
            return false;
        QWidget *on = childAt(at);
        if (on == maximize)
            *result = HTMAXBUTTON;      // Windows 11 shows the snap layouts for this one
        else if (!IsZoomed(h) && p.y < frameHeight(h) / 2)
            *result = HTTOP;
        else
            *result = on ? HTCLIENT : HTCAPTION;
        return true;
    }
    case WM_NCMOUSEMOVE: {
        const bool on = m->wParam == HTMAXBUTTON;
        maximize->setNcHover(on, on && GetKeyState(VK_LBUTTON) < 0);
        if (on) {
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE | TME_NONCLIENT, h, 0};
            TrackMouseEvent(&t);
        }
        return false;
    }
    case WM_NCMOUSELEAVE:
    case WM_MOUSEMOVE:
        maximize->setNcHover(false, false);
        return false;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        if (m->wParam != HTMAXBUTTON)
            return false;
        maximize->setNcHover(true, true);
        *result = 0;
        return true;
    case WM_NCLBUTTONUP:
        if (m->wParam != HTMAXBUTTON)
            return false;
        maximize->setNcHover(false, false);
        PostMessageW(h, WM_SYSCOMMAND, IsZoomed(h) ? SC_RESTORE : SC_MAXIMIZE, 0);
        *result = 0;
        return true;
    }
    return false;
}
