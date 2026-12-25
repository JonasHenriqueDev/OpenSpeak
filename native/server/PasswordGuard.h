#pragma once
// Limite de tentativas da senha do servidor por IP (lógica pura, testável): depois de
// MaxFailures erros em WindowMs, o IP espera BlockMs. Só conta erro: entrar
// muitas vezes com a senha certa não barra (quem divide o IP com o errado espera junto). Retomada de sessão não passa por aqui.

#include <QHash>
#include <QString>

namespace openspeak {

class PasswordGuard {
public:
    static constexpr int MaxFailures = 10;
    static constexpr qint64 WindowMs = 10 * 60'000;
    static constexpr qint64 BlockMs = 10 * 60'000;

    bool blocked(const QString &ip, qint64 nowMs) const
    {
        const auto it = m_entries.constFind(ip);
        return it != m_entries.constEnd() && nowMs < it->blockedUntil;
    }

    void fail(const QString &ip, qint64 nowMs)
    {
        // Sem crescer para sempre: some o que já venceu.
        if (m_entries.size() >= 1000)
            m_entries.removeIf([nowMs](const auto &e) {
                return nowMs - e.value().firstAt >= WindowMs && nowMs >= e.value().blockedUntil;
            });
        Entry &entry = m_entries[ip];
        if (entry.failures == 0 || nowMs - entry.firstAt >= WindowMs)
            entry = Entry{0, nowMs, 0};
        if (++entry.failures >= MaxFailures)
            entry = Entry{0, nowMs, nowMs + BlockMs};
    }

private:
    struct Entry {
        int failures = 0;
        qint64 firstAt = 0;
        qint64 blockedUntil = 0;
    };
    QHash<QString, Entry> m_entries;
};

} // namespace openspeak
