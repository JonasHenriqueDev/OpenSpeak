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
    m_active = active;
#ifdef Q_OS_WIN
    if (active) {
        if (!m_request) {
            REASON_CONTEXT ctx{};
            ctx.Version = POWER_REQUEST_CONTEXT_VERSION;
            ctx.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
            ctx.Reason.SimpleReasonString = reinterpret_cast<LPWSTR>(const_cast<char16_t *>(m_reason.utf16()));
            HANDLE h = PowerCreateRequest(&ctx);
            if (h != INVALID_HANDLE_VALUE)
                m_request = h;
        }
        bool ok = m_request && PowerSetRequest(m_request, PowerRequestDisplayRequired)
                  && PowerSetRequest(m_request, PowerRequestSystemRequired);
        if (!ok) {
            if (m_request)
                PowerClearRequest(m_request, PowerRequestDisplayRequired);
            // Sem pedido de energia: o estado da thread (a principal, a mesma que libera).
            m_threadState = SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED) != 0;
            ok = m_threadState;
        }
        qInfo().noquote() << "energia: suspensão e desligamento da tela bloqueados" << (ok ? "" : "(falhou)");
    } else {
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
#endif
}

} // namespace openspeak
