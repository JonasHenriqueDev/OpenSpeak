// GetDpiForWindow é do Windows 10.
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0A00
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include "PanelController.h"

#include "DiscordBridge.h"
#include "ScreenshareManager.h"
#include "SourceThumbnails.h"

#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickView>
#include <QQuickWindow>
#include <QScreen>

#include <algorithm>

#include <windows.h>

namespace openspeak {

PanelController::PanelController(DiscordBridge *bridge, ScreenshareManager *share, QObject *parent)
    : QObject(parent), m_bridge(bridge), m_share(share), m_thumbnails(new SourceThumbnails(this))
{
}

PanelController::~PanelController() { delete m_view; }

void PanelController::ensureView()
{
    if (m_view)
        return;
    // Cantos arredondados do Panel.qml: a janela precisa de canal alfa.
    QQuickWindow::setDefaultAlphaBuffer(true);
    m_view = new QQuickView;
    m_view->setTitle(QStringLiteral("OpenSpeak"));
    m_view->setColor(Qt::transparent);
    // Tool: sem botão na barra de tarefas; a dona (Discord) é definida em applyOwner.
    m_view->setFlags(Qt::Tool | Qt::FramelessWindowHint);
    m_view->setResizeMode(QQuickView::SizeRootObjectToView);
    m_view->rootContext()->setContextProperty(QStringLiteral("bridge"), m_bridge);
    m_view->rootContext()->setContextProperty(QStringLiteral("panel"), this);
    m_view->rootContext()->setContextProperty(QStringLiteral("Screenshare"), m_share);
    m_view->rootContext()->setContextProperty(QStringLiteral("SourceThumbnails"), m_thumbnails);
    m_view->setSource(QUrl(QStringLiteral("qrc:/Panel.qml")));
    for (const QQmlError &error : m_view->errors())
        qWarning().noquote() << "painel:" << error.toString();
    if (!m_view->errors().isEmpty())
        QMetaObject::invokeMethod(m_bridge, "reportError", Qt::QueuedConnection,
                                  Q_ARG(QString, QStringLiteral("O painel do OpenSpeak não abriu (veja o registro).")));
    m_view->resize(820, 620);
    // Fechada por fora (Alt+F4): passa por hidePanel, que solta a prévia e as miniaturas.
    connect(m_view, &QWindow::visibleChanged, this, [this](bool visible) {
        if (!visible && m_shown)
            hidePanel();
    });
}

void PanelController::setOwner(quintptr hwnd)
{
    if (m_owner == hwnd)
        return;
    m_owner = hwnd;
    if (m_view && m_shown)
        applyOwner();
}

void PanelController::applyOwner()
{
    if (m_view)
        SetWindowLongPtrW(HWND(m_view->winId()), GWLP_HWNDPARENT, LONG_PTR(m_owner));
}

void PanelController::center()
{
    RECT c;
    POINT origin{0, 0};
    const HWND owner = HWND(m_owner);
    if (owner && IsWindow(owner) && !IsIconic(owner) && GetClientRect(owner, &c) && ClientToScreen(owner, &origin)) {
        // Pixels físicos: cabe dentro do Discord, com folga.
        // Escala do monitor em que o Discord está (não o principal).
        const UINT dpi = GetDpiForWindow(owner);
        const double dpr = dpi ? dpi / 96.0 : m_view->devicePixelRatio();
        const int cw = c.right - c.left, ch = c.bottom - c.top;
        // Cabe no Discord; o mínimo só vale quando o Discord tem espaço para ele.
        const int w = std::min(std::max(int(420 * dpr), std::min(int(820 * dpr), int(cw * 0.94))), cw);
        const int h = std::min(std::max(int(360 * dpr), std::min(int(620 * dpr), int(ch * 0.92))), ch);
        SetWindowPos(HWND(m_view->winId()), nullptr, origin.x + (cw - w) / 2, origin.y + (ch - h) / 2, w, h,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect area = screen->availableGeometry();
        m_view->setPosition(area.center() - QPoint(m_view->width() / 2, m_view->height() / 2));
    }
}

void PanelController::showPanel()
{
    ensureView();
    const bool wasShown = m_shown;
    m_shown = true;
    applyOwner();
    if (!wasShown)
        center();
    m_view->show();
    m_view->raise();
    m_view->requestActivate();
    if (!wasShown)
        emit shownChanged();
}

void PanelController::hidePanel()
{
    if (!m_shown)
        return;
    m_shown = false;
    if (m_view)
        m_view->hide();
    emit shownChanged();
}

void PanelController::startMove()
{
    if (m_view)
        m_view->startSystemMove();
}

} // namespace openspeak
