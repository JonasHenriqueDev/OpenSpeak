// Biblioteca nativa do plugin do Sunbird (phoenix.native). Roda dentro do processo do
// Discord, então é só Win32 e o CRT estático: o motor do OpenSpeak (Qt, FFmpeg, NVENC,
// WebRTC) fica no openspeak-discord.exe, um processo à parte que esta DLL abre e com
// quem conversa por pipes, em linhas JSON. Se o motor cair, o Discord continua de pé.
//
// Exportações chamadas pelo plugin com phoenix.native.call(lib, nome, arg):
//   start  arg = caminho do openspeak-discord.exe  -> "ok" ou "erro: ..."
//   send   arg = uma linha JSON (comando)          -> "ok" ou "erro: ..."
//   poll                                           -> "[eventos...]" (JSON)
//   stop                                           -> "ok"
// O próprio poll manda ao motor {"cmd":"owner","hwnd":N} quando a janela do Discord muda.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace {

struct SunbirdApi {
    uint32_t version;
    uintptr_t context;
    void (*log)(uintptr_t context, uint32_t level, const uint8_t *text, size_t len);
    // ... o resto (hooks, desenho) não é usado aqui.
};

using Reply = void (*)(void *slot, const uint8_t *bytes, size_t len);

constexpr size_t MaxQueuedEvents = 512;

constexpr DWORD PipeBuffer = 1 << 16;

std::mutex g_write; // escrita no stdin do motor (pode bloquear: fora de g_mutex)
std::mutex g_mutex; // protege tudo abaixo
uintptr_t g_context = 0;
void (*g_log)(uintptr_t, uint32_t, const uint8_t *, size_t) = nullptr;
HANDLE g_process = nullptr;
HANDLE g_job = nullptr;
HANDLE g_stdin = nullptr;  // escrita: comandos para o motor
HANDLE g_stdout = nullptr; // leitura: eventos do motor
std::thread g_reader;
std::deque<std::string> g_events;
std::wstring g_exe;
HWND g_owner = nullptr;

void log(uint32_t level, const std::string &text)
{
    if (g_log)
        g_log(g_context, level, reinterpret_cast<const uint8_t *>(text.data()), text.size());
}

void reply(Reply r, void *slot, const std::string &text)
{
    if (r)
        r(slot, reinterpret_cast<const uint8_t *>(text.data()), text.size());
}

std::wstring widen(const std::string &utf8)
{
    if (utf8.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring out(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), out.data(), n);
    return out;
}

std::wstring expandEnv(const std::wstring &path)
{
    const DWORD n = ExpandEnvironmentStringsW(path.c_str(), nullptr, 0);
    if (!n)
        return path;
    std::wstring out(n, L'\0');
    ExpandEnvironmentStringsW(path.c_str(), out.data(), n);
    out.resize(n - 1);
    return out;
}

std::string lastError(const char *what)
{
    return std::string("erro: ") + what + " (" + std::to_string(GetLastError()) + ")";
}

/// Maior janela visível e sem dona do próprio processo: a do Discord.
HWND findDiscordWindow()
{
    struct Search {
        DWORD pid;
        HWND best;
        long long area;
    } search{GetCurrentProcessId(), nullptr, 0};
    EnumWindows(
        [](HWND hwnd, LPARAM param) -> BOOL {
            auto *s = reinterpret_cast<Search *>(param);
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            // Minimizada, a janela do Discord encolhe: fica a que o motor já conhece.
            if (pid != s->pid || !IsWindowVisible(hwnd) || IsIconic(hwnd) || GetWindow(hwnd, GW_OWNER))
                return TRUE;
            RECT r;
            if (!GetWindowRect(hwnd, &r))
                return TRUE;
            const long long area = (long long)(r.right - r.left) * (r.bottom - r.top);
            if (area > s->area) {
                s->area = area;
                s->best = hwnd;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.best;
}

/// Escreve uma linha no stdin do motor. Chamada com g_write e sem g_mutex: se o motor
/// demorar a ler, o leitor dos eventos não fica preso esperando.
bool writeLine(std::string line)
{
    HANDLE pipe;
    {
        std::lock_guard lock(g_mutex);
        pipe = g_stdin;
    }
    if (!pipe)
        return false;
    line.push_back('\n');
    DWORD written = 0;
    return WriteFile(pipe, line.data(), DWORD(line.size()), &written, nullptr) && written == line.size();
}

void readerLoop(HANDLE pipe)
{
    std::string buffer;
    char chunk[4096];
    DWORD got = 0;
    while (ReadFile(pipe, chunk, sizeof chunk, &got, nullptr) && got > 0) {
        buffer.append(chunk, got);
        size_t start = 0;
        for (size_t end; (end = buffer.find('\n', start)) != std::string::npos; start = end + 1) {
            std::string line = buffer.substr(start, end - start);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.size() < 2 || line[0] != '{')
                continue; // só eventos JSON
            std::lock_guard lock(g_mutex);
            g_events.push_back(std::move(line));
            while (g_events.size() > MaxQueuedEvents)
                g_events.pop_front();
        }
        buffer.erase(0, start);
    }
    std::lock_guard lock(g_mutex);
    g_events.push_back(R"({"ev":"exited"})");
}

void closeHandle(HANDLE &h)
{
    if (h) {
        CloseHandle(h);
        h = nullptr;
    }
}

/// Encerra o motor: fecha o stdin (ele sai sozinho) e, se demorar, mata.
void stopHelper()
{
    HANDLE process = nullptr;
    {
        std::lock_guard write(g_write);
        std::lock_guard lock(g_mutex);
        closeHandle(g_stdin);
        process = g_process;
        g_process = nullptr;
    }
    if (process) {
        // Roda na thread do plugin: espera pouco antes de matar.
        if (WaitForSingleObject(process, 1500) != WAIT_OBJECT_0)
            TerminateProcess(process, 1);
        WaitForSingleObject(process, 1000);
        CloseHandle(process);
    }
    if (g_reader.joinable()) {
        // Outro processo pode ter herdado a ponta de escrita e manter o pipe aberto:
        // cancela a leitura presa em vez de esperar para sempre.
        HANDLE thread = g_reader.native_handle();
        if (WaitForSingleObject(thread, 1000) != WAIT_OBJECT_0)
            CancelSynchronousIo(thread);
        g_reader.join();
    }
    std::lock_guard lock(g_mutex);
    closeHandle(g_stdout);
    closeHandle(g_job);
    g_owner = nullptr;
}

std::string startHelper(const std::wstring &exe)
{
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE childIn = nullptr, parentIn = nullptr, parentOut = nullptr, childOut = nullptr;
    if (!CreatePipe(&childIn, &parentIn, &inherit, PipeBuffer))
        return lastError("CreatePipe");
    if (!CreatePipe(&parentOut, &childOut, &inherit, PipeBuffer)) {
        CloseHandle(childIn);
        CloseHandle(parentIn);
        return lastError("CreatePipe");
    }
    SetHandleInformation(parentIn, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(parentOut, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);

    // Herda só os três pipes, não os outros identificadores do Discord.
    HANDLE inherited[3] = {childIn, childOut, nul};
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::string attrBuffer(attrSize, '\0');
    auto *attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuffer.data());
    InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize);
    UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                              nul != INVALID_HANDLE_VALUE ? sizeof inherited : 2 * sizeof(HANDLE), nullptr, nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = childIn;
    si.StartupInfo.hStdOutput = childOut;
    si.StartupInfo.hStdError = nul != INVALID_HANDLE_VALUE ? nul : childOut;
    si.lpAttributeList = attrs;

    std::wstring dir = exe.substr(0, exe.find_last_of(L"\\/"));
    std::wstring cmdline = L"\"" + exe + L"\"";
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(exe.c_str(), cmdline.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                                   dir.empty() ? nullptr : dir.c_str(), &si.StartupInfo, &pi);
    const std::string error = ok ? std::string() : lastError("CreateProcess");
    DeleteProcThreadAttributeList(attrs);
    CloseHandle(childIn);
    CloseHandle(childOut);
    if (nul != INVALID_HANDLE_VALUE)
        CloseHandle(nul);
    if (!ok) {
        CloseHandle(parentIn);
        CloseHandle(parentOut);
        return error;
    }
    // O motor morre junto com o Discord, mesmo num fechamento abrupto.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits)
            || !AssignProcessToJobObject(job, pi.hProcess)) {
            CloseHandle(job);
            job = nullptr;
        }
    }
    if (!job) // ainda sai sozinho quando o stdin fecha
        log(1, "OpenSpeak: o motor não entrou no job (" + std::to_string(GetLastError()) + ")");
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    std::lock_guard lock(g_mutex);
    g_process = pi.hProcess;
    g_job = job;
    g_stdin = parentIn;
    g_stdout = parentOut;
    g_exe = exe;
    g_events.clear();
    g_reader = std::thread(readerLoop, parentOut);
    return "ok";
}

bool helperRunning()
{
    std::lock_guard lock(g_mutex);
    return g_process && WaitForSingleObject(g_process, 0) == WAIT_TIMEOUT;
}

} // namespace

extern "C" {

__declspec(dllexport) int sunbird_native_init(const SunbirdApi *api)
{
    if (!api)
        return 1;
    g_context = api->context;
    g_log = api->log;
    log(2, "OpenSpeak: biblioteca nativa carregada");
    return 0;
}

__declspec(dllexport) void sunbird_native_unload(void)
{
    stopHelper();
    g_log = nullptr;
}

__declspec(dllexport) void start(const uint8_t *arg, size_t len, Reply r, void *slot)
{
    const std::wstring exe = expandEnv(widen(std::string(reinterpret_cast<const char *>(arg), len)));
    if (exe.empty())
        return reply(r, slot, "erro: caminho do openspeak-discord.exe vazio");
    bool same;
    {
        std::lock_guard lock(g_mutex);
        same = exe == g_exe;
    }
    if (same && helperRunning())
        return reply(r, slot, "ok");
    stopHelper();
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES)
        return reply(r, slot, "erro: não achei o openspeak-discord.exe nesse caminho");
    const std::string result = startHelper(exe);
    log(result == "ok" ? 2 : 0, "OpenSpeak: motor " + (result == "ok" ? std::string("iniciado") : result));
    reply(r, slot, result);
}

__declspec(dllexport) void send(const uint8_t *arg, size_t len, Reply r, void *slot)
{
    std::string line(reinterpret_cast<const char *>(arg), len);
    for (char &c : line)
        if (c == '\n' || c == '\r')
            c = ' '; // uma linha por comando
    // O painel do motor abre por um clique no Discord: deixa o motor tomar o primeiro plano
    // (o Windows só deixa quem recebeu o clique, este processo, passar a vez).
    {
        std::lock_guard lock(g_mutex);
        if (g_process)
            AllowSetForegroundWindow(GetProcessId(g_process));
    }
    std::lock_guard write(g_write);
    reply(r, slot, writeLine(std::move(line)) ? "ok" : "erro: o motor não está rodando");
}

__declspec(dllexport) void poll(const uint8_t *, size_t, Reply r, void *slot)
{
    // A janela do Discord pode ser recriada: o player acompanha a atual.
    const HWND window = findDiscordWindow();
    bool tell = false;
    {
        std::lock_guard lock(g_mutex);
        tell = window && window != g_owner && g_stdin;
        if (tell)
            g_owner = window;
    }
    if (tell) {
        std::lock_guard write(g_write);
        writeLine("{\"cmd\":\"owner\",\"hwnd\":" + std::to_string(reinterpret_cast<uintptr_t>(window)) + "}");
    }
    std::lock_guard lock(g_mutex);
    std::string out = "[";
    for (size_t i = 0; i < g_events.size(); ++i) {
        if (i)
            out.push_back(',');
        out += g_events[i];
    }
    out.push_back(']');
    g_events.clear();
    reply(r, slot, out);
}

__declspec(dllexport) void stop(const uint8_t *, size_t, Reply r, void *slot)
{
    stopHelper();
    reply(r, slot, "ok");
}

} // extern "C"
