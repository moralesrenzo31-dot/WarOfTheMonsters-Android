#include "ps2_runtime.h"
#include "games_database.h"
#if defined(PS2X_ENABLE_DEBUG_UI) && !defined(PLATFORM_VITA)
#include "ps2_debug_panel.h"
#endif

#ifdef _DEBUG
#include "ps2_log.h"
#endif

#include <iostream>
#include <string>
#include <filesystem>
#include <exception>
#include <algorithm>
#include <cstdlib>

#if defined(__ANDROID__)
#include <android/log.h>
#include <unistd.h>
#include <thread>
#include <cstdio>
#include <cstring>
#endif

namespace
{
#if defined(__ANDROID__)
    int g_logcatPipeFds[2]{-1, -1};
    std::thread g_logcatThread;

    void stopLogcatRedirect()
    {
        std::fflush(stdout);
        std::fflush(stderr);
        close(STDOUT_FILENO);
        close(STDERR_FILENO);
        if (g_logcatPipeFds[1] >= 0)
        {
            close(g_logcatPipeFds[1]);
            g_logcatPipeFds[1] = -1;
        }
        if (g_logcatThread.joinable())
        {
            g_logcatThread.join();
        }
    }

    void redirectStdioToLogcat()
    {
        if (pipe(g_logcatPipeFds) != 0)
        {
            return;
        }

        setvbuf(stdout, nullptr, _IOLBF, 0);
        setvbuf(stderr, nullptr, _IONBF, 0);
        dup2(g_logcatPipeFds[1], STDOUT_FILENO);
        dup2(g_logcatPipeFds[1], STDERR_FILENO);

        g_logcatThread = std::thread([]()
                                     {
                                         FILE *reader = fdopen(g_logcatPipeFds[0], "r");
                                         if (!reader)
                                         {
                                             return;
                                         }
                                         char line[1024];
                                         while (fgets(line, sizeof(line), reader))
                                         {
                                             size_t len = std::strlen(line);
                                             if (len > 0 && line[len - 1] == '\n')
                                             {
                                                 line[len - 1] = '\0';
                                             }
                                             __android_log_write(ANDROID_LOG_INFO, "ps2x", line);
                                         }
                                         fclose(reader);
                                         g_logcatPipeFds[0] = -1;
                                     });
        if (std::atexit(stopLogcatRedirect) != 0)
        {
            close(STDOUT_FILENO);
            close(STDERR_FILENO);
            close(g_logcatPipeFds[1]);
            g_logcatPipeFds[1] = -1;
            if (g_logcatThread.joinable())
            {
                g_logcatThread.join();
            }
        }
    }
#endif

    void setupTerminateLogger() // to help on release build crashs
    {
        std::set_terminate([]()
                           {
                               std::cerr << "[terminate] unhandled exception" << std::endl;
                               const std::exception_ptr ep = std::current_exception();
                               if (ep)
                               {
                                   try
                                   {
                                       std::rethrow_exception(ep);
                                   }
                                   catch (const std::system_error &e)
                                   {
                                       std::cerr << "[terminate] std::system_error code=" << e.code().value()
                                                 << " category=" << e.code().category().name()
                                                 << " message=" << e.what() << std::endl;
                                   }
                                   catch (const std::exception &e)
                                   {
                                       std::cerr << "[terminate] std::exception: " << e.what() << std::endl;
                                   }
                                   catch (...)
                                   {
                                       std::cerr << "[terminate] non-std exception" << std::endl;
                                   }
                               }
                               std::abort(); });
    }

    std::string normalizeGameId(const std::string &folderName)
    {
        std::string result = folderName;

        size_t underscore = result.find('_');
        if (underscore != std::string::npos)
            result[underscore] = '-';

        size_t dot = result.find('.');
        if (dot != std::string::npos)
            result.erase(dot, 1);

        std::ranges::transform(result, result.begin(), [](unsigned char character)
                               { return static_cast<char>(std::toupper(character)); });

        return result;
    }

    std::filesystem::path getExecutablePath(int argc, char *argv[])
    {
        if (const char *envBoot = std::getenv("PS2X_BOOT_ELF"))
        {
            if (envBoot[0] != '\0')
            {
                std::cout << "Using PS2X_BOOT_ELF env path: " << envBoot << std::endl;
                return std::filesystem::path(envBoot);
            }
        }
        if (argc >= 2 && argv[1] && argv[1][0] != '\0')
        {
            std::cout << "Using argv boot path" << std::endl;
            return std::filesystem::path(argv[1]);
        }
#if defined(PS2X_DEFAULT_BOOT_ELF)
        std::cout << "Using default boot file" << std::endl;
        const std::filesystem::path configuredPath = std::filesystem::path(PS2X_DEFAULT_BOOT_ELF);
#if defined(PLATFORM_VITA)
        return configuredPath;
#endif
        if (configuredPath.is_absolute())
        {
            return configuredPath;
        }
        return (std::filesystem::current_path() / configuredPath).lexically_normal();
#else
        throw std::runtime_error("Unable to determine executable path. Pass the guest ELF as argv[1] or define PS2X_DEFAULT_BOOT_ELF.");
#endif
    }
}

#include "ps2_runtime_macros.h"
#include "wotm_syms.h"   // wotm::sym / wotm::fn (native/; no runtime cobaia, enderecos do ELF nmall)
#include "wotm_version.hpp"   // WOTM_VERSION (native/; git describe, gravado pelo build_runtime.ps1)
std::filesystem::path wotmStandalonePrepare();   // native/runtime/wotm_standalone.cpp: wotm.exe sem argumento (pastas, ISO, ELF, log)

// Hook de teste: pula os filmes (decoder IPU do jogo ainda nao tem backend).
// Faz o que o fim natural faria: movieRequested=1, movieIsCompletelyFinished=1.
static void hook_skipMovie(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    WRITE32(wotm::sym::movieRequested, 1u);
    WRITE32(wotm::sym::movieIsCompletelyFinished, 1u);
}

// Corte na fronteira da engine (sem VU1/GS emulado): o VU1 do runtime executa microcodigo invalido e o DMA do VIF1
// nunca conclui. rtWaitForVu1 esperava objsInPacket|objsInAlphaPacket zerarem (quem zerava era hierDmaHandler).
static void hook_noop(uint8_t *, R5900Context *, PS2Runtime *) {}
void wotmFmvInstall(PS2Runtime &runtime); // wotm_live.inc (PS2X_FMV)
void wotmSndInstall(PS2Runtime &runtime); // wotm_snd.inc (PS2X_SND)
void wotmBoot(const char *fmt, ...);       // wotm_live.inc: rastro do boot (etapa no stderr e na tela preta)
int wotmVu1CmpMain(int argc, char **argv);  // wotm_vu1check.inc: `--vu1cmp <instantaneo>`, checagem VU1 x nativo sem jogo
static void hook_ret1(uint8_t *, R5900Context *ctx, PS2Runtime *) { setReturnS32(ctx, 1); } // CMovie::Update: "terminou"
extern bool g_wotmVu1Tap;   // ps2_memory.cpp (checagem VU1 x nativo)
void wotmFlareCapture(const uint8_t *rdram); // wotm_live.inc
static PS2Runtime::RecompiledFunction g_origFlushObjQ = nullptr;
static void hook_flushObjQ(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    if (g_wotmVu1Tap && g_origFlushObjQ)   // quadro amostrado pela checagem VU1 x nativo (wotm_vu1check.inc): o DMA vai ao VIF1/VU1
    {
        g_origFlushObjQ(rdram, ctx, runtime);
        return;
    }
    WRITE32(wotm::sym::objsInPacket, 0u); // objsInPacket
    WRITE32(wotm::sym::objsInAlphaPacket, 0u); // objsInAlphaPacket
}
// rtWaitForVu1 (menus: userintMain entre o hier(0,0) e o hier(0,1)) espera o hierFlushObjQ da interrupcao do DMA do VIF1 despachar
// o ultimo pacote do hier, com a OT de alfa. Sem VU1 nao ha o que esperar; no quadro amostrado pela checagem VU1 x nativo o pacote
// sai aqui, como no PS2 (antes do letterbox e do fade que o userintMain manda pelo PATH3). Sem isso o hier(0,1) reiniciava os
// pacotes com a OT pendente e os objetos de alfa dos menus saiam como "so o nativo desenha".
static void hook_waitVu1(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    if (g_wotmVu1Tap && g_origFlushObjQ && (READ32(wotm::sym::objsInPacket) || READ32(wotm::sym::objsInAlphaPacket)))
    {
        R5900Context temp = *ctx;
        g_origFlushObjQ(rdram, &temp, runtime);
    }
}
// Relogio do jogo. O jogo mede a duracao da logica de cada quadro pelo timer 1 (fields = ticks / 9619; updateRate =
// 60 / fields; a fisica integra com dt = 1 / updateRate). O timer anda pelo relogio virtual do EE, e o particleDraw tem
// um laco (0x21B8A0) que espera objsInPacket | objsInAlphaPacket zerarem (conclusao do VU1). Sem VU1 quem os zerava era
// a apresentacao (60 Hz): o laco girava queimando 32 ciclos virtuais por volta e o jogo media 2 a 4 fields por quadro
// aleatoriamente (updateRate 15/20/60 alternando; giro do monstro e mola do pelo instaveis).
// Agora: os contadores sao zerados na entrada do particleDraw (sem VU1 nao ha o que esperar), as voltas no laco nao
// contam ciclos, e o relogio virtual acompanha o de parede enquanto a logica roda (EeScheduler::checkpointDue): o jogo
// mede a duracao real da logica, como no PS2 (2 fields, rate 30, na luta).
extern uint32_t g_wotmFreeSpinPc, g_wotmFreeSpinZero[2];
static PS2Runtime::RecompiledFunction g_particleDraw = nullptr;
#if defined(__ANDROID__)
static PS2Runtime::RecompiledFunction g_origAddFlare = nullptr;
static PS2Runtime::RecompiledFunction g_origTestFlareZ = nullptr;
static PS2Runtime::RecompiledFunction g_origHierShadow = nullptr;
static PS2Runtime::RecompiledFunction g_origPsObjectCull = nullptr;
static void hook_addFlareAndroid(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    if (g_wotmVu1Tap && g_origAddFlare)
    {
        g_origAddFlare(rdram, ctx, runtime);
        return;
    }
    ctx->pc = GPR_U32(ctx, 31);
}
static void hook_testFlareZAndroid(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    if (g_wotmVu1Tap && g_origTestFlareZ)
    {
        g_origTestFlareZ(rdram, ctx, runtime);
        return;
    }
    const uint32_t v = GPR_U32(ctx, 4) & 1u;
    WRITE32(wotm::sym::lensFlareIndex + 4u * v, 0u);
    ctx->pc = GPR_U32(ctx, 31);
}
static void hook_hierShadowAndroid(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    if (g_wotmVu1Tap && g_origHierShadow)
    {
        g_origHierShadow(rdram, ctx, runtime);
        return;
    }
    // Native renderer collects shadow blockers directly from psBlkLst; skip redundant PS2 VU1 psBlkDma traversal.
    WRITE32(wotm::sym::psBlkIdx, 0u);
    WRITE32(wotm::sym::psBlkDma + 0u, 0x70000000u);
    WRITE32(wotm::sym::psBlkDma + 4u, 0u);
    WRITE32(wotm::sym::psBlkDma + 8u, 0u);
    WRITE32(wotm::sym::psBlkDma + 12u, 0u);
    ctx->pc = GPR_U32(ctx, 31);
}
static void hook_psObjectCullAndroid(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    if (g_wotmVu1Tap && g_origPsObjectCull)
    {
        g_origPsObjectCull(rdram, ctx, runtime);
        return;
    }
    // Native drawShadows() does its own receiver culling; skip per-object PS2 shadow-receiver DMA loops.
    ctx->pc = GPR_U32(ctx, 31);
}
#endif
static void hook_particleDraw(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
{
    // Quadro amostrado pela checagem VU1 x nativo: o fim do hier deixa o ultimo pacote (a OT de alfa com os objetos que a travessia
    // guarda na hierAlpList: OBJECT 0x8000, e 0x4000 durante o fade de LOD) para o hierFlushObjQ da interrupcao do DMA do VIF1, que
    // no PS2 chega antes daqui. Zerar os contadores sem disparar perdia a OT, e esses objetos saiam como "so o nativo desenha".
    if (g_wotmVu1Tap && g_origFlushObjQ && (READ32(wotm::sym::objsInPacket) || READ32(wotm::sym::objsInAlphaPacket)))
    {
        R5900Context temp = *ctx;
        g_origFlushObjQ(rdram, &temp, runtime);
    }
    WRITE32(wotm::sym::objsInPacket, 0u);
    WRITE32(wotm::sym::objsInAlphaPacket, 0u);
    g_particleDraw(rdram, ctx, runtime);
    wotmFlareCapture(rdram);   // lens flare projetado e testado (wotm_live.inc)
}

int main(int argc, char *argv[])
{
#if defined(__ANDROID__)
    redirectStdioToLogcat();
#endif
    setupTerminateLogger();
    if (argc >= 2 && std::strcmp(argv[1], "--vu1cmp") == 0)   // checagem VU1 x nativo a partir de um instantaneo (wotm_vu1check.inc)
        return wotmVu1CmpMain(argc, argv);
    std::filesystem::path standaloneElf;
#if !PS2X_HW_EMU && !defined(__ANDROID__)
    // Aberto direto, sem o ELF no argumento (dois cliques, release): native/runtime/wotm_standalone.cpp acha a pasta de dados, pede
    // a ISO na primeira execucao, grava o ELF e manda o log para wotm.log
    if (argc < 2)
    {
        standaloneElf = wotmStandalonePrepare();
        if (standaloneElf.empty())
            return 1;
    }
#endif
    if (standaloneElf.empty())   // primeira linha do log, para casar o relato com o build e o PDB (sem argumento, o standalone a escreve)
        std::fprintf(stderr, "[wotm] War of the Monsters Recompiled %s\n", WOTM_VERSION);
#if !PS2X_HW_EMU || defined(__ANDROID__)
#if defined(__ANDROID__) && !PS2X_HAS_FFMPEG
    // Bundled libmpeg2 handles native PSS FMV playback when PS2X_FMV is active.
    if (!std::getenv("PS2X_FMV"))
    {
        // Only leave skip unset so PS2X_FMV=1 defaults on below unless caller asked to skip.
    }
#endif
    // Executavel do jogo (wotm): sem GS, VU1 e VIF1, o modo nativo e o unico. Os cortes que o ps2EntryRunner liga por PS2X_NO_VU1,
    // PS2X_NO_VIF1 e PS2X_NO_GS (ganchos de hierFlushObjQ/rtWaitForVu1/particleDraw abaixo, conclusao do pacote e fundo preto em
    // wotm_scene.inc) ficam sempre ligados, e o desenho nativo (PS2X_SCENE) tambem: sem ele a janela fica preta.
    for (const char *name : {"PS2X_NO_VU1", "PS2X_NO_VIF1", "PS2X_NO_GS", "PS2X_SCENE"})
    {
#ifdef _WIN32
        _putenv_s(name, "1");
#else
        setenv(name, "1", 1);
#endif
    }
    // Filmes nativos por padrao (passo 9): o decodificador do jogo espera a IPU, que nao existe, e era o unico que pedia memoria do
    // IOP (que o wotm nao tem mais). PS2X_SKIP_MOVIES/PS2X_SKIP_CMOVIE continuam pulando, como antes.
    if (!std::getenv("PS2X_FMV") && !std::getenv("PS2X_SKIP_MOVIES") && !std::getenv("PS2X_SKIP_CMOVIE"))
    {
#ifdef _WIN32
        _putenv_s("PS2X_FMV", "1");
#else
        setenv("PS2X_FMV", "1", 1);
#endif
    }
#endif
    wotmBoot("iniciando o runtime");

    try
    {
        std::filesystem::path pathObj = standaloneElf.empty() ? getExecutablePath(argc, argv) : standaloneElf;
#if defined(__ANDROID__)
        {
            std::error_code ec;
            if (!pathObj.parent_path().empty())
                std::filesystem::current_path(pathObj.parent_path(), ec);
        }
#endif

        std::string filePathStr = pathObj.string();
        std::string elfName = pathObj.filename().string();

        // Titulo da janela do port (o do PS2Recomp era "PS2-Recomp | <jogo> | <elf>").
        std::string windowTitle = "War of the Monsters Recompiled! " WOTM_VERSION;

        PS2Runtime runtime;
#if defined(PS2X_ENABLE_DEBUG_UI) && !defined(PLATFORM_VITA)
        // This hook is to prevent leak rlimgui deps to recompiler etc
        PS2DebugPanel debugPanel;
        runtime.setDebugUiCallbacks(
            [](PS2Runtime &rt, void *userData)
            {
                (void)rt;
                static_cast<PS2DebugPanel *>(userData)->initialize();
            },
            [](PS2Runtime &rt, void *userData)
            {
                static_cast<PS2DebugPanel *>(userData)->draw(rt);
            },
            [](PS2Runtime &rt, void *userData)
            {
                (void)rt;
                static_cast<PS2DebugPanel *>(userData)->shutdown();
            },
            &debugPanel);
#endif
        if (!runtime.initialize(windowTitle.c_str()))
        {
            std::cerr << "Failed to initialize PS2 runtime" << std::endl;
            return 1;
        }

        if (const char *cdImg = std::getenv("PS2X_CD_IMAGE"))
        {
            PS2Runtime::IoPaths io = PS2Runtime::getIoPaths();
            io.cdImage = cdImg;
            runtime.setIoPaths(io);
        }

        wotmBoot("carregando o ELF %s", elfName.c_str());
        if (!runtime.loadELF(filePathStr))
        {
            std::cerr << "Failed to load ELF file: " << filePathStr << std::endl;
            return 1;
        }

        wotmBoot("instalando hooks (filmes, som nativo)");
        if (std::getenv("PS2X_SKIP_MOVIES"))
        {
            runtime.registerFunction(wotm::fn::playMpegMovieWithDB__FPcb, hostLeaf<hook_skipMovie>); // playMpegMovieWithDB
            runtime.registerFunction(wotm::fn::playMpegMovie__FPc, hostLeaf<hook_skipMovie>); // playMpegMovie
            runtime.registerFunction(wotm::fn::updateMpegMovieDecoding__Fb, hostLeaf<hook_skipMovie>); // updateMpegMovieDecoding (corpo da thread)
            std::cout << "[hook] filmes pulados" << std::endl;
        }
        if (std::getenv("PS2X_SKIP_CMOVIE")) // caminho CMovie (menu): Play vira no-op, Update devolve 1
        {
            runtime.registerFunction(wotm::fn::Play__6CMoviebPc, hostLeaf<hook_noop>); // CMovie::Play
            runtime.registerFunction(wotm::fn::Update__6CMovieb, hostLeaf<hook_ret1>); // CMovie::Update
            std::cout << "[hook] CMovie::Play/Update pulados" << std::endl;
        }
        if (std::getenv("PS2X_FMV")) // filmes nativos (native/wotm_fmv.hpp, em wotm_live.inc): substitui os hooks de pular filme acima
            wotmFmvInstall(runtime);
        // som nativo (native/wotm_snd.hpp, em wotm_snd.inc): o 989snd nao sobe no IOP emulado (sem SPU2)
        wotmSndInstall(runtime);

        if (const char *noop = std::getenv("PS2X_NOOP")) // lista de enderecos hex separados por virgula: funcoes viram no-op
        {
            std::string s(noop);
            size_t pos = 0;
            while (pos < s.size())
            {
                size_t end = s.find(',', pos);
                if (end == std::string::npos) end = s.size();
                const std::string tok = s.substr(pos, end - pos);
                pos = end + 1;
                if (tok.empty()) continue;
                const uint32_t addr = static_cast<uint32_t>(std::strtoul(tok.c_str(), nullptr, 16));
                runtime.registerFunction(addr, hostLeaf<hook_noop>);
                std::cout << "[hook] no-op em 0x" << std::hex << addr << std::dec << std::endl;
            }
        }
        if (const char *nv = std::getenv("PS2X_NO_VU1"))
        {
            runtime.registerFunction(wotm::fn::rtWaitForVu1__Fv, hostLeaf<hook_waitVu1>);     // rtWaitForVu1 (so despacha no quadro amostrado)
            if (nv[0] != '2') // PS2X_NO_VU1=2: o DMA do quadro segue (PS2X_VIF1_UPLOADS leva as texturas/CLUTs ao GS) sem esperar o VU1
            {
                g_origFlushObjQ = runtime.lookupFunction(wotm::fn::hierFlushObjQ__Fv);
                runtime.registerFunction(wotm::fn::hierFlushObjQ__Fv, hostLeaf<hook_flushObjQ>);   // hierFlushObjQ (nao dispara o DMA do VIF1)
                // relogio do jogo (comentario acima)
#ifdef WOTM_SYMS_NM
                // cobaia: o laco de espera do particleDraw reescrito nao tem endereco conhecido. Pc impar nunca casa; o laco nem
                // gira (os contadores sao zerados na entrada) e o valor diferente de 0 mantem o relogio do jogo
                g_wotmFreeSpinPc = 0x1u;
#else
                g_wotmFreeSpinPc = 0x0021B8A0u;   // laco de espera dentro do particleDraw (sem simbolo)
#endif
                g_wotmFreeSpinZero[0] = wotm::sym::objsInPacket;   // objsInPacket
                g_wotmFreeSpinZero[1] = wotm::sym::objsInAlphaPacket;   // objsInAlphaPacket
                if ((g_particleDraw = runtime.lookupFunction(wotm::fn::particleDraw__Fi)))
                    runtime.registerFunction(wotm::fn::particleDraw__Fi, hook_particleDraw);
#if defined(__ANDROID__)
                if (std::getenv("WOTM_FLARE") == nullptr)
                {
                    if ((g_origAddFlare = runtime.lookupFunction(wotm::fn::particleAddLensFlareToList__FP13_ParticleTypei)))
                        runtime.registerFunction(wotm::fn::particleAddLensFlareToList__FP13_ParticleTypei, hook_addFlareAndroid);
                    if ((g_origTestFlareZ = runtime.lookupFunction(wotm::fn::particleLensFlareTestZbuffer__Fi)))
                        runtime.registerFunction(wotm::fn::particleLensFlareTestZbuffer__Fi, hook_testFlareZAndroid);
                }
                if ((g_origHierShadow = runtime.lookupFunction(wotm::fn::hierShadow__Fii)))
                    runtime.registerFunction(wotm::fn::hierShadow__Fii, hook_hierShadowAndroid);
                if ((g_origPsObjectCull = runtime.lookupFunction(wotm::fn::psObjectCull)))
                    runtime.registerFunction(wotm::fn::psObjectCull, hook_psObjectCullAndroid);
#endif
            }
            std::cout << "[hook] VU1/DMA do VIF1 cortados (rtWaitForVu1, hierFlushObjQ"
                      << (g_wotmFreeSpinPc ? "; sem espera em particleDraw)" : ")") << std::endl;
        }

        runtime.run();

#ifdef _DEBUG
        ps2_log::print_saved_location();
#endif
        std::cout.flush();
        std::cerr.flush();
        std::_Exit(0);
    }
    catch (const std::exception &e)
    {
        std::cerr << "[main] fatal exception: " << e.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "[main] fatal exception: unknown" << std::endl;
    }

    std::cout.flush();
    std::cerr.flush();
    std::_Exit(1);
}
