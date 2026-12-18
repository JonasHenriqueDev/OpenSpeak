#pragma once
// Impede o Windows de suspender o PC e de desligar a tela enquanto ativo (pedido de
// energia "display + system required", visível em `powercfg /requests` com o motivo).
// Usado pelo ScreenshareManager enquanto há uma transmissão sendo assistida, então vale
// para o app e para o motor do plugin do Discord. Não impede o usuário de suspender à mão.

#include <QString>

namespace openspeak {

class KeepAwake {
public:
    explicit KeepAwake(QString reason);
    ~KeepAwake();
    KeepAwake(const KeepAwake &) = delete;
    KeepAwake &operator=(const KeepAwake &) = delete;

    bool active() const { return m_active; }
    void setActive(bool active);

private:
    QString m_reason;
    bool m_active = false;
    void *m_request = nullptr;  // HANDLE do PowerCreateRequest
    bool m_threadState = false; // caiu no SetThreadExecutionState (sem pedido de energia)
    bool m_failLogged = false;  // aviso de falha só uma vez
};

} // namespace openspeak
