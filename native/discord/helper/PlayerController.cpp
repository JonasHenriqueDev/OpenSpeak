#include "PlayerController.h"

#include "DiscordBridge.h"

#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickView>
#include <QScreen>
#include <QSettings>
#include <QSurfaceFormat>

#include <algorithm>

#include <windows.h>

namespace openspeak {

namespace {
bool readRect(HWND hwnd, bool client, int out[4])
{
    if (!hwnd || !IsWindow(hwnd))
        return false;
    if (client) {
        RECT c;
        POINT origin{0, 0};
        if (!GetClientRect(hwnd, &c) || !ClientToScreen(hwnd, &origin))
            return false;
        out[0] = origin.x;
        out[1] = origin.y;
        out[2] = c.right - c.left;
        out[3] = c.bottom - c.top;
    } else {
        RECT r;
        if (!GetWindowRect(hwnd, &r))
            return false;
        out[0] = r.left;
        out[1] = r.top;
        out[2] = r.right - r.left;
        out[3] = r.bottom - r.top;
    }
    return true;
}

bool sameRect(const int a[4], const int b[4]) { return std::equal(a, a + 4, b); }
} // namespace

PlayerController::PlayerController(DiscordBridge *bridge, QObject *parent) : QObject(parent), m_bridge(bridge)
{
    m_follow.setInterval(100);
    connect(&m_follow, &QTimer::timeout, this, &PlayerController::follow);
    // Onde o PiP ficou da última vez.
    const QRectF saved = QSettings().value(QStringLiteral("discord/pipRect")).toRectF();
    if (saved.width() > 0.05 && saved.height() > 0.05 && saved.width() <= 1 && saved.height() <= 1)
        m_frac = saved;
}

void PlayerController::saveFrac() { QSettings().setValue(QStringLiteral("discord/pipRect"), m_frac); }

PlayerController::~PlayerController() { delete m_view; }

void PlayerController::ensureView()
{
    if (m_view)
        return;
    m_view = new QQuickView;
    // Opaca: o vídeo precisa de uma janela sem canal alfa.
    QSurfaceFormat format = m_view->format();
    format.setAlphaBufferSize(0);
    m_view->setFormat(format);
    m_view->setTitle(QStringLiteral("OpenSpeak"));
    m_view->setColor(Qt::black);
    // Tool: sem botão na barra de tarefas; a dona (Discord) é definida em applyOwner.
    m_view->setFlags(Qt::Tool | Qt::FramelessWindowHint);
    m_view->setResizeMode(QQuickView::SizeRootObjectToView);
    m_view->setMinimumSize(QSize(240, 135));
    m_view->rootContext()->setContextProperty(QStringLiteral("bridge"), m_bridge);
    m_view->rootContext()->setContextProperty(QStringLiteral("player"), this);
    m_view->setSource(QUrl(QStringLiteral("qrc:/Player.qml")));
    for (const QQmlError &error : m_view->errors())
        qWarning().noquote() << "player:" << error.toString();
    m_view->resize(960, 540);
}

void PlayerController::setOwner(quintptr hwnd)
{
    if (m_owner == hwnd)
        return;
    m_owner = hwnd;
    std::fill(std::begin(m_ownerRect), std::end(m_ownerRect), 0);
    if (m_view && m_visible) {
        applyOwner();
        place();
    }
}

void PlayerController::applyOwner()
{
    if (!m_view)
        return;
    // Dono entre processos: fica sempre acima do Discord e some quando ele minimiza.
    // O Qt zera o dono ao mostrar a janela: por isso vale depois do show() e é conferido
    // de novo em follow(). Sem dono, clicar no Discord cobria o player.
    const HWND self = HWND(m_view->winId());
    if (GetWindow(self, GW_OWNER) != HWND(m_owner))
        SetWindowLongPtrW(self, GWLP_HWNDPARENT, LONG_PTR(m_owner));
}

void PlayerController::showPlayer()
{
    ensureView();
    m_visible = true;
    if (m_owner && IsWindow(HWND(m_owner))) {
        place();
    } else if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect area = screen->availableGeometry();
        m_view->setPosition(area.center() - QPoint(m_view->width() / 2, m_view->height() / 2));
    }
    m_view->show();
    applyOwner();
    m_view->raise();
    m_follow.start();
    qInfo().noquote() << "player aberto" << m_view->geometry() << "dono" << m_owner;
}

void PlayerController::hidePlayer()
{
    m_visible = false;
    m_follow.stop();
    if (m_view)
        m_view->hide();
}

void PlayerController::place()
{
    if (!m_view || !readRect(HWND(m_owner), true, m_ownerRect))
        return;
    const int x = m_ownerRect[0], y = m_ownerRect[1], w = m_ownerRect[2], h = m_ownerRect[3];
    int rect[4];
    if (m_fill) {
        rect[0] = x;
        rect[1] = y;
        rect[2] = w;
        rect[3] = h;
    } else {
        if (m_frac.isEmpty()) {
            // PiP padrão: 36% da largura do Discord, 16:9, no canto de baixo à direita.
            const double pw = 0.36, ph = pw * w * 9.0 / 16.0 / std::max(1, h);
            const double mx = 24.0 / std::max(1, w), my = 96.0 / std::max(1, h); // acima da caixa de mensagem
            m_frac = QRectF(1.0 - pw - mx, std::max(0.0, 1.0 - ph - my), pw, std::min(ph, 1.0));
        }
        rect[0] = x + int(m_frac.x() * w);
        rect[1] = y + int(m_frac.y() * h);
        rect[2] = std::max(240, int(m_frac.width() * w));
        rect[3] = std::max(135, int(m_frac.height() * h));
    }
    SetWindowPos(HWND(m_view->winId()), nullptr, rect[0], rect[1], rect[2], rect[3], SWP_NOZORDER | SWP_NOACTIVATE);
    readRect(HWND(m_view->winId()), false, m_playerRect);
}

void PlayerController::follow()
{
    if (!m_view || !m_visible)
        return;
    int owner[4];
    if (!readRect(HWND(m_owner), true, owner))
        return;
    if (IsIconic(HWND(m_owner)))
        return; // o Windows já escondeu a janela "possuída"
    applyOwner();
    if (!sameRect(owner, m_ownerRect)) {
        place(); // o Discord mudou: o player acompanha
        return;
    }
    int self[4];
    if (m_fill || !readRect(HWND(m_view->winId()), false, self) || sameRect(self, m_playerRect))
        return;
    // O usuário arrastou ou redimensionou: guarda em frações do Discord.
    std::copy(self, self + 4, m_playerRect);
    const double w = std::max(1, owner[2]), h = std::max(1, owner[3]);
    m_frac = QRectF((self[0] - owner[0]) / w, (self[1] - owner[1]) / h, self[2] / w, self[3] / h);
    saveFrac();
}

void PlayerController::startMove()
{
    if (!m_view)
        return;
    if (m_fill) {
        // Arrastar a partir do modo cheio volta ao tamanho de antes.
        m_fill = false;
        emit fillingChanged();
        place();
    }
    m_view->startSystemMove();
}

void PlayerController::startResize(int edges)
{
    if (m_view && !m_fill)
        m_view->startSystemResize(Qt::Edges(edges));
}

void PlayerController::toggleFill()
{
    m_fill = !m_fill;
    emit fillingChanged();
    place();
}

} // namespace openspeak
