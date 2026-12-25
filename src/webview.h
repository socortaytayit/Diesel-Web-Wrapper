// The Diesel web page, shown with Microsoft Edge WebView2.
#pragma once
#include <QList>
#include <QWidget>

struct ICoreWebView2;
struct ICoreWebView2Controller;

class WebView : public QWidget
{
    Q_OBJECT
public:
    explicit WebView(const QString &userDataDir, QWidget *parent = nullptr);
    ~WebView() override;
    void load(const QString &url);
    void showHtml(const QString &html);     // a message of our own instead of the page
    void hardRefresh();                     // reloads the page without using the browser's cache
    void setZoom(double factor);
signals:
    void loaded();
    void unavailable(const QString &reason);
    void shortcut(const QString &name);     // refresh / zoomIn / zoomOut / zoomReset, pressed in the page
protected:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void moveEvent(QMoveEvent *) override;
    void focusInEvent(QFocusEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;
    QPaintEngine *paintEngine() const override { return nullptr; }
private:
    void init();
    void recreate();
    void release();
    void onController(ICoreWebView2Controller *c);
    void onFullScreen(bool on);
    void updateBounds();
    void navigate();
    void fail(const QString &what, long hr);
    QString m_dataDir, m_url, m_html;     // one of the last two is empty
    ICoreWebView2Controller *m_controller = nullptr;
    ICoreWebView2 *m_view = nullptr;
    double m_zoom = 1;
    bool m_started = false;
    QList<qint64> m_crashes;
    Qt::WindowStates m_beforeFullScreen;
};
