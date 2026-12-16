#include "PanelController.h"

#include "DiscordBridge.h"
#include "ScreenshareManager.h"
#include "SourceThumbnails.h"

#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickView>
#include <QQuickWindow>
#include <QSurfaceFormat>
#include <QScreen>

#include <algorithm>

#include <windows.h>

namespace openspeak {

namespace {
constexpr int ReleasePollMs = 15;
constexpr int ReleaseMaxMs = 3'000; // botão preso (ou o evento não veio do mouse): abre assim mesmo

/// Área cliente da janela, em pixels físicos da tela.
bool clientRect(HWND hwnd, int out[4])
{
    RECT c;
    POINT origin{0, 0};
    if (!hwnd || !IsWindow(hwnd) || !GetClientRect(hwnd, &c) || !ClientToScreen(hwnd, &origin))
        return false;
    out[0] = origin.x;
    out[1] = origin.y;
    out[2] = c.right - c.left;
    out[3] = c.bottom - c.top;
    return out[2] > 0 && out[3] > 0;
}
} // namespace

PanelController::PanelController(DiscordBridge *bridge, ScreenshareManager *share, QObject *parent)
    : QObject(parent), m_bridge(bridge), m_share(share), m_thumbnails(new SourceThumbnails(this))
{
    m_waitRelease.setInterval(ReleasePollMs);
    connect(&m_waitRelease, &QTimer::timeout, this, [this] {
        m_waitedMs += ReleasePollMs;
        // O botão principal (o físico direito com os botões trocados nas configurações).
        const int button = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
        if ((GetAsyncKeyState(button) & 0x8000) && m_waitedMs < ReleaseMaxMs)
            return;
        m_waitRelease.stop();
        reveal();
    });
    m_follow.setInterval(100);
    connect(&m_follow, &QTimer::timeout, this, &PanelController::follow);
}

PanelController::~PanelController() { delete m_view; }

void PanelController::ensureView()
{
    if (m_view)
        return;
    m_view = new QQuickView;
    // Fundo escurecido semitransparente e cartão arredondado: só esta janela tem canal alfa.
    // (QQuickWindow::setDefaultAlphaBuffer valeria também para o player criado depois, e a
    // janela dele ficava transparente: só o som da transmissão assistida aparecia.)
    QSurfaceFormat format = m_view->format();
    format.setAlphaBufferSize(8);
    m_view->setFormat(format);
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
    m_view->resize(1100, 760);
    // Fechada por fora (Alt+F4): passa por hidePanel, que solta a prévia e as miniaturas.
    connect(m_view, &QWindow::visibleChanged, this, [this](bool visible) {
        if (!visible && m_shown)
            hidePanel(false);
    });
}

void PanelController::setOwner(quintptr hwnd)
{
    if (m_owner == hwnd)
        return;
    m_owner = hwnd;
    std::fill(std::begin(m_ownerRect), std::end(m_ownerRect), 0);
    if (m_view && m_shown) {
        applyOwner();
        place();
    }
}

void PanelController::applyOwner()
{
    // Dono entre processos: fica sempre acima do Discord e some quando ele minimiza.
    // O Qt zera o dono ao mostrar a janela: vale depois do show() e é conferido em follow().
    if (!m_view)
        return;
    const HWND self = HWND(m_view->winId());
    if (GetWindow(self, GW_OWNER) != HWND(m_owner))
        SetWindowLongPtrW(self, GWLP_HWNDPARENT, LONG_PTR(m_owner));
}

void PanelController::showPanel()
{
    if (m_shown || m_waitRelease.isActive())
        return;
    ensureView();
    m_waitedMs = 0;
    m_waitRelease.start();
}

void PanelController::reveal()
{
    // QML com erro: uma janela vazia cobriria o Discord inteiro. Avisa e não abre.
    if (!m_view || m_view->status() != QQuickView::Ready) {
        QMetaObject::invokeMethod(m_bridge, "reportError", Qt::QueuedConnection,
                                  Q_ARG(QString, QStringLiteral("O painel do OpenSpeak não abriu (veja o registro).")));
        return;
    }
    m_shown = true;
    std::fill(std::begin(m_ownerRect), std::end(m_ownerRect), 0);
    place();
    m_view->show();
    applyOwner();
    m_view->raise();
    m_view->requestActivate();
    m_follow.start();
    emit shownChanged();
}

void PanelController::hidePanel(bool returnFocus)
{
    m_waitRelease.stop();
    if (!m_shown)
        return;
    m_shown = false;
    m_follow.stop();
    if (m_view)
        m_view->hide();
    // Como um modal do Discord: o foco volta para ele.
    if (returnFocus && m_owner && IsWindow(HWND(m_owner)) && !IsIconic(HWND(m_owner)))
        SetForegroundWindow(HWND(m_owner));
    emit shownChanged();
}

void PanelController::place()
{
    if (!m_view)
        return;
    int rect[4];
    if (clientRect(HWND(m_owner), rect)) {
        std::copy(rect, rect + 4, m_ownerRect);
        // Cobre a área do Discord inteira: o fundo escurecido é o do modal.
        SetWindowPos(HWND(m_view->winId()), nullptr, rect[0], rect[1], rect[2], rect[3], SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    // Sem a janela do Discord: o tamanho padrão no centro da tela principal.
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect area = screen->availableGeometry();
        m_view->resize(std::min(1100, area.width()), std::min(760, area.height()));
        m_view->setPosition(area.center() - QPoint(m_view->width() / 2, m_view->height() / 2));
    }
}

void PanelController::follow()
{
    if (!m_view || !m_shown || IsIconic(HWND(m_owner)))
        return; // minimizado: o Windows já escondeu a janela "possuída"
    applyOwner();
    int rect[4];
    if (clientRect(HWND(m_owner), rect) && !std::equal(rect, rect + 4, m_ownerRect))
        place(); // o Discord foi movido ou redimensionado
}

} // namespace openspeak
