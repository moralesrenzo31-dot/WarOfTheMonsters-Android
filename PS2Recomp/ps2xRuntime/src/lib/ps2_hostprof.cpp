// Amostrador de perfil do HOST (Windows): com PS2X_HOSTPROF=1 uma thread suspende cada thread do processo a cada ~1 ms, le o RIP e
// faz um histograma por funcao (via dbghelp + PDB). Grava hostprof.txt a cada 10 s. Diagnostico do projeto WotM, nao e codigo do jogo.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace
{
struct Hist
{
    std::unordered_map<unsigned long long, unsigned> byAddr;
    unsigned total = 0;
};

// Thread vigiada (wotmHostProfWatchThisThread; a do EE): cada amostra guarda o RIP e as primeiras palavras da pilha, para o
// wotmHostProfDump dizer onde ela estava num intervalo (quadro lento). As palavras da pilha que caem em codigo viram a cadeia
// de chamadas aproximada (heuristica: sem desenrolar de verdade, pode haver enderecos de retorno velhos no meio).
constexpr size_t kRing = 4096, kStackWords = 256;
struct Sample
{
    long long t = 0;   // steady_clock, ns
    unsigned long long rip = 0;
    unsigned long long stk[kStackWords] = {};
};
std::atomic<DWORD> g_watchTid{0};
std::atomic<long long> g_frameStartNs{0};   // inicio do quadro atual da thread vigiada (PS2X_HOSTPROF=3)
std::mutex g_ringMutex, g_symMutex;   // dbghelp nao e seguro entre threads
std::vector<Sample> g_ring;
size_t g_ringNext = 0;
std::atomic<bool> g_symReady{false};

std::string symName(HANDLE proc, unsigned long long addr, bool *isCode = nullptr)
{
    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
    SYMBOL_INFO *sym = reinterpret_cast<SYMBOL_INFO *>(buf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;
    DWORD64 disp = 0;
    if (SymFromAddr(proc, addr, &disp, sym) && disp < 0x10000)
    {
        if (isCode)
            *isCode = true;
        return sym->Name;
    }
    if (isCode)
        *isCode = false;
    char tmp[40];
    static const unsigned long long exeBase = reinterpret_cast<unsigned long long>(GetModuleHandleW(nullptr));
    if (addr >= exeBase && addr - exeBase < 0x10000000ull)
        std::snprintf(tmp, sizeof(tmp), "exe+0x%llx", addr - exeBase);   // sem PDB: procure no ps2EntryRunner.map
    else
        std::snprintf(tmp, sizeof(tmp), "0x%llx", addr);
    return tmp;
}

void report(std::map<DWORD, Hist> &hist, HANDLE proc)
{
    std::lock_guard<std::mutex> symLock(g_symMutex);
    FILE *f = std::fopen("hostprof.txt", "w");
    if (!f)
        return;
    for (auto &kv : hist)
    {
        if (kv.second.total < 50)
            continue;
        std::unordered_map<std::string, unsigned> byName;
        for (auto &a : kv.second.byAddr)
        {
            alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
            SYMBOL_INFO *sym = reinterpret_cast<SYMBOL_INFO *>(buf);
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 255;
            DWORD64 disp = 0;
            std::string name = "?";
            if (SymFromAddr(proc, a.first, &disp, sym))
                name = sym->Name;
            else
            {
                char tmp[40];
                std::snprintf(tmp, sizeof(tmp), "0x%llx", a.first);
                name = tmp;
            }
            byName[name] += a.second;
        }
        std::vector<std::pair<std::string, unsigned>> v(byName.begin(), byName.end());
        std::sort(v.begin(), v.end(), [](auto &x, auto &y) { return x.second > y.second; });
        std::fprintf(f, "== thread %lu: %u amostras\n", (unsigned long)kv.first, kv.second.total);
        for (size_t i = 0; i < v.size() && i < 30; ++i)
            std::fprintf(f, "  %5.1f%%  %s\n", 100.0 * v[i].second / kv.second.total, v[i].first.c_str());
    }
    std::fclose(f);
}

void samplerMain()
{
    HANDLE proc = GetCurrentProcess();
    SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME);
    {
        std::lock_guard<std::mutex> symLock(g_symMutex);
        SymInitialize(proc, nullptr, TRUE);
    }
    g_symReady.store(true);
    {
        std::lock_guard<std::mutex> lk(g_ringMutex);
        g_ring.resize(kRing);
    }
    Sample cur;
    const DWORD self = GetCurrentThreadId();
    std::map<DWORD, Hist> hist;
    auto lastReport = std::chrono::steady_clock::now();
    std::vector<DWORD> tids;
    int refresh = 0;
    const auto startTime = std::chrono::steady_clock::now();
    const char *skipEnv = std::getenv("PS2X_HOSTPROF_SKIP");
    const int skipSecs = skipEnv ? std::atoi(skipEnv) : 0;
    bool skipDone = skipSecs <= 0;
    // PS2X_HOSTPROF=2: so a thread vigiada (a do EE), sem suspender as outras; perturba menos o processo.
    // PS2X_HOSTPROF=3: acorda a cada 50 ms e so amostra a thread vigiada quando o quadro dela ja passou de 100 ms
    // (wotmHostProfFrameStart): para travadas que somem com o amostrador de 1 ms ligado.
    const char *modeEnv = std::getenv("PS2X_HOSTPROF");
    const bool slowOnly = modeEnv && modeEnv[0] == '3';
    const bool onlyWatched = modeEnv && (modeEnv[0] == '2' || slowOnly);
    FILE *rawFile = std::getenv("PS2X_HOSTPROF_RAW") ? std::fopen("hostprof_raw.txt", "w") : nullptr;
    const unsigned long long exeBase = reinterpret_cast<unsigned long long>(GetModuleHandleW(nullptr));
    const unsigned long long exeSize = 0x10000000ull;
    std::vector<unsigned long long> rawOutside;   // RIPs fora do exe desde o ultimo flush (nome resolvido no flush, "#sym")
    std::unordered_map<unsigned long long, bool> rawNamed;
    for (;;)
    {
        if (onlyWatched)
        {
            tids.clear();
            const long long start = g_frameStartNs.load(std::memory_order_relaxed);
            const long long nowNs = std::chrono::steady_clock::now().time_since_epoch().count();
            if (const DWORD w = g_watchTid.load())
                if (!slowOnly || (start != 0 && nowNs - start > 100000000ll))
                    tids.push_back(w);
        }
        else if (refresh-- <= 0)
        {
            refresh = 200;
            tids.clear();
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snap != INVALID_HANDLE_VALUE)
            {
                THREADENTRY32 te;
                te.dwSize = sizeof(te);
                for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
                    if (te.th32OwnerProcessID == GetCurrentProcessId() && te.th32ThreadID != self)
                        tids.push_back(te.th32ThreadID);
                CloseHandle(snap);
            }
        }
        for (DWORD tid : tids)
        {
            HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
            if (!th)
                continue;
            if (SuspendThread(th) != (DWORD)-1)
            {
                // Sem alocar nada enquanto a thread esta suspensa (ela pode segurar o lock do heap).
                CONTEXT ctx;
                ctx.ContextFlags = CONTEXT_CONTROL;
                const bool got = GetThreadContext(th, &ctx) != 0;
                const unsigned long long rip = got ? ctx.Rip : 0ull;
                const bool watched = got && tid == g_watchTid.load(std::memory_order_relaxed);
                SIZE_T read = 0;
                if (watched)
                {
                    cur.t = std::chrono::steady_clock::now().time_since_epoch().count();
                    cur.rip = rip;
                    std::memset(cur.stk, 0, sizeof(cur.stk));
                    ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(ctx.Rsp), cur.stk, sizeof(cur.stk), &read);
                }
                ResumeThread(th);
                if (watched)
                {
                    std::lock_guard<std::mutex> lk(g_ringMutex);
                    g_ring[g_ringNext++ % kRing] = cur;
                }
                // PS2X_HOSTPROF_RAW: cada amostra da thread vigiada vira uma linha "rip w1 w2 ..." (RVA em hex; as palavras da pilha
                // que caem no executavel), para resolver pelo .map (que tem as funcoes estaticas) e somar o tempo inclusivo.
                if (watched && rawFile && skipDone)
                {
                    const unsigned long long n = read / sizeof(unsigned long long);
                    std::fprintf(rawFile, "%llx", rip - exeBase);
                    if (rip < exeBase || rip - exeBase >= exeSize)
                        rawOutside.push_back(rip);
                    for (unsigned long long i = 0, k = 0; i < n && k < 48; ++i)
                        if (cur.stk[i] > exeBase && cur.stk[i] - exeBase < exeSize)
                        {
                            std::fprintf(rawFile, " %llx", cur.stk[i] - exeBase);
                            ++k;
                        }
                    std::fputc(10, rawFile);
                }
                if (got)
                {
                    Hist &h = hist[tid];
                    ++h.byAddr[rip];
                    ++h.total;
                }
            }
            CloseHandle(th);
        }
        Sleep(slowOnly ? 50 : 1);
        const auto now = std::chrono::steady_clock::now();
        if (!skipDone && now - startTime > std::chrono::seconds(skipSecs))
        {
            skipDone = true;
            hist.clear();
        }
        if (now - lastReport > std::chrono::seconds(10))
        {
            lastReport = now;
            if (rawFile)
            {
                // nome (modulo!funcao pelos exports/PDB do sistema) de cada RIP de fora do exe: "#sym <rva igual ao da linha> <nome>"
                std::lock_guard<std::mutex> symLock(g_symMutex);
                for (const unsigned long long r : rawOutside)
                {
                    if (rawNamed.count(r))
                        continue;
                    rawNamed[r] = true;
                    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
                    SYMBOL_INFO *sym = reinterpret_cast<SYMBOL_INFO *>(buf);
                    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
                    sym->MaxNameLen = 255;
                    DWORD64 disp = 0;
                    IMAGEHLP_MODULE64 mod{};
                    mod.SizeOfStruct = sizeof(mod);
                    const char *mname = SymGetModuleInfo64(proc, r, &mod) ? mod.ModuleName : "?";
                    const char *fname = SymFromAddr(proc, r, &disp, sym) ? sym->Name : "?";
                    std::fprintf(rawFile, "#sym %llx %s!%s%c", r - exeBase, mname, fname, 10);
                }
                rawOutside.clear();
                std::fflush(rawFile);
            }
            report(hist, proc);
        }
    }
}

} // namespace

void wotmHostProfInit()
{
    static bool once = false;
    if (once)
        return;
    once = true;
    if (std::getenv("PS2X_HOSTPROF"))
        std::thread(samplerMain).detach();
}

// Tempo de CPU (usuario + kernel) da thread que chama, em ms (WOTM_FIELDLOG: distingue quadro lento girando de quadro bloqueado)
double wotmThreadCpuMs()
{
    FILETIME c, e, k, u;
    if (!GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u))
        return 0.0;
    const unsigned long long kk = (static_cast<unsigned long long>(k.dwHighDateTime) << 32) | k.dwLowDateTime;
    const unsigned long long uu = (static_cast<unsigned long long>(u.dwHighDateTime) << 32) | u.dwLowDateTime;
    return (kk + uu) / 10000.0;   // unidades de 100 ns
}

// Marca o inicio de um quadro da thread vigiada (PS2X_HOSTPROF=3 so amostra quadros que passam de 100 ms)
void wotmHostProfFrameStart()
{
    g_frameStartNs.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
}

// A thread que chama passa a ser a vigiada (uma so; a ultima chamada vale)
void wotmHostProfWatchThisThread()
{
    g_watchTid.store(GetCurrentThreadId());
}

// Palavra da pilha que pode ser endereco de retorno: dentro de um modulo carregado (o exe ou uma DLL)
static bool inModule(HANDLE proc, unsigned long long a)
{
    return a >= 0x10000 && SymGetModuleBase64(proc, a) != 0;
}

// Onde a thread vigiada esteve entre t0 e t1 (steady_clock, ns): amostras agrupadas pelo RIP e pelas 8 primeiras palavras da
// pilha que caem num modulo, as mais frequentes primeiro, no stderr com o prefixo [hostprof]. No maximo um despejo a cada 2 s
// (o despejo roda na propria thread vigiada e deixa o quadro seguinte mais longo).
void wotmHostProfDump(long long t0, long long t1, const char *tag)
{
    static long long lastDump = 0;
    if (!g_symReady.load() || t1 - lastDump < 2000000000ll)
        return;
    lastDump = t1;
    std::vector<Sample> sel;
    {
        std::lock_guard<std::mutex> lk(g_ringMutex);
        for (const Sample &s : g_ring)
            if (s.t >= t0 && s.t <= t1)
                sel.push_back(s);
    }
    std::lock_guard<std::mutex> symLock(g_symMutex);
    HANDLE proc = GetCurrentProcess();
    std::unordered_map<std::string, unsigned> sig;
    for (const Sample &s : sel)
    {
        std::string key = symName(proc, s.rip);
        int n = 0;
        for (size_t i = 0; i < kStackWords && n < 8; ++i)
        {
            const unsigned long long w = s.stk[i];
            if (!inModule(proc, w))
                continue;
            const std::string name = symName(proc, w);
            key += " < " + name;
            ++n;
        }
        ++sig[key];
    }
    std::vector<std::pair<std::string, unsigned>> v(sig.begin(), sig.end());
    std::sort(v.begin(), v.end(), [](auto &x, auto &y) { return x.second > y.second; });
    std::fprintf(stderr, "[hostprof] %s: %zu amostras da thread vigiada em %.1f ms\n", tag, sel.size(), (t1 - t0) / 1e6);
    for (size_t i = 0; i < v.size() && i < 8; ++i)
        std::fprintf(stderr, "[hostprof]   %4u  %s\n", v[i].second, v[i].first.c_str());
}
#else
void wotmHostProfInit() {}
double wotmThreadCpuMs() { return 0.0; }
void wotmHostProfFrameStart() {}
void wotmHostProfWatchThisThread() {}
void wotmHostProfDump(long long, long long, const char *) {}
#endif
