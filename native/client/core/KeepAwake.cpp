#include "KeepAwake.h"

#include <QDebug>

#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace openspeak {

KeepAwake::KeepAwake(QString reason) : m_reason(std::move(reason)) {}

KeepAwake::~KeepAwake()
{
    setActive(false);
#ifdef Q_OS_WIN
    if (m_request)
        CloseHandle(m_request);
#endif
}

void KeepAwake::setActive(bool active)
{
    if (active == m_active)
        return;
#ifdef Q_OS_WIN
    if (active) {
        if (!m_request) {
            REASON_CONTEXT ctx{};
            ctx.Version = POWER_REQUEST_CONTEXT_VERSION;
            ctx.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
            ctx.Reason.SimpleReasonString = const_cast<LPWSTR>(reinterpret_cast<LPCWSTR>(m_reason.utf16()));
            HANDLE h = PowerCreateRequest(&ctx);
            if (h != INVALID_HANDLE_VALUE)
                m_request = h;
        }
        bool display = m_request && PowerSetRequest(m_request, PowerRequestDisplayRequired);
        bool system = display && PowerSetRequest(m_request, PowerRequestSystemRequired);
        bool ok = system;
        if (!ok) {
            // Pedido incompleto não vale: desfaz o que pegou e usa o estado da thread
            // (a principal, a mesma que libera). Liberado sempre, pois o retorno (estado
            // anterior) pode ser 0 mesmo quando funciona.
            if (display)
                PowerClearRequest(m_request, PowerRequestDisplayRequired);
            m_threadState = true;
            ok = SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED) != 0;
        }
        if (!ok) {
            // Não marca como ativo: a próxima atualização tenta de novo.
            if (!m_failLogged)
                qWarning().noquote() << "energia: não consegui bloquear a suspensão e o desligamento da tela";
            m_failLogged = true;
            return;
        }
        m_active = true;
        qInfo().noquote() << "energia: suspensão e desligamento da tela bloqueados";
    } else {
        m_active = false;
        if (m_request) {
            PowerClearRequest(m_request, PowerRequestDisplayRequired);
            PowerClearRequest(m_request, PowerRequestSystemRequired);
        }
        if (m_threadState) {
            SetThreadExecutionState(ES_CONTINUOUS);
            m_threadState = false;
        }
        qInfo().noquote() << "energia: suspensão e tela liberadas";
    }
#else
    m_active = active;
#endif
}

} // namespace openspeak
