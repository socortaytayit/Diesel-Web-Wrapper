// The main window's own title bar: Windows' one can't hold buttons. It keeps what people
// expect of a title bar (moving, double-click, resizing, snap layouts) and takes the
// colours of the web page's sidebar.
#pragma once
#include <QAbstractButton>
#include <QColor>
#include <QWidget>

class QHBoxLayout;
class QMainWindow;

class TitleButton : public QAbstractButton
{
    Q_OBJECT
public:
    TitleButton(QChar glyph, const QString &text, const QString &tip, QWidget *parent = nullptr);
    void setGlyph(QChar g) { m_glyph = g; update(); }
    void setNcHover(bool on, bool down);        // for the maximize button, whose mouse events go to Windows
    QSize sizeHint() const override;
    bool closes = false, wide = false;
    QColor textColor = Qt::white, hoverColor = QColor(255, 255, 255, 30);
protected:
    void paintEvent(QPaintEvent *) override;
    void enterEvent(QEnterEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }
private:
    QChar m_glyph;
    bool m_ncHover = false, m_ncDown = false;
};

class TitleBar : public QWidget
{
    Q_OBJECT
public:
    explicit TitleBar(QMainWindow *window);
    void setColors(const QColor &background, const QColor &text);
    void setZoom(double factor);
    void setRefreshing(bool on);
    // Windows messages of the main window; true when handled.
    bool nativeEvent(void *message, qintptr *result);
    TitleButton *refresh, *server, *zoomOut, *zoomReset, *zoomIn, *more, *minimize, *maximize, *close;
protected:
    void paintEvent(QPaintEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;
private:
    QMainWindow *m_window;
    QColor m_background, m_text;
};
