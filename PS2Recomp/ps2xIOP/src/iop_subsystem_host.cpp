// WoTM (passo 6 de docs/passos/FRONTEIRA.md no repo WoTM): IopSubsystem do executavel do jogo (wotm), no lugar de
// iop_subsystem.cpp. Sem interpretador do IOP e sem os modulos HLE (mcserv, dbcman, libsd): nenhum IRX sobe (o hook de
// sceSifLoadModule em native/runtime/wotm_snd.inc), pad, CD e memory card sao stubs do lado do EE e o som e nativo, entao nenhum
// RPC tem servidor. Desde o passo 9 tambem nao ha RAM do IOP (allocateMemory e afins abaixo). O ps2EntryRunner continua com o IOP
// emulado (iop_subsystem.cpp).
#include "ps2x/iop/iop_subsystem.h"

#include <cstdio>

namespace ps2x::iop
{
    namespace
    {
        void warnNoRam(const char *what, uint32_t address, size_t size)
        {
            static unsigned count = 0;
            if (count++ < 4u)
                std::fprintf(stderr, "[iop] memoria do IOP pedida (%s, addr=0x%08x, 0x%zx bytes): o wotm nao tem RAM do IOP (FRONTEIRA passo 9)\n",
                             what, address, size);
        }
    }

    class IopSubsystem::Impl
    {
    };

    IopSubsystem::IopSubsystem(IopHost &)
        : m_impl(std::make_unique<Impl>())
    {
    }

    IopSubsystem::~IopSubsystem() = default;
    IopSubsystem::IopSubsystem(IopSubsystem &&) noexcept = default;
    IopSubsystem &IopSubsystem::operator=(IopSubsystem &&) noexcept = default;

    void IopSubsystem::reset()
    {
    }

    ModuleLoadResult IopSubsystem::loadModule(std::string_view, const void *, uint32_t)
    {
        return {true, -1, -1};
    }

    ModuleLoadResult IopSubsystem::loadModuleBuffer(uint32_t, const void *, uint32_t)
    {
        return {true, -1, -1};
    }

    bool IopSubsystem::stopModule(int32_t, int32_t *)
    {
        return false;
    }

    void IopSubsystem::runEeCycles(uint64_t) noexcept
    {
    }

    RpcAbi IopSubsystem::selectRpcAbi(const RpcAbiRequest &) const
    {
        return RpcAbi::RuntimeDefault;
    }

    bool IopSubsystem::canBindRpc(uint32_t) const noexcept
    {
        return false;
    }

    RpcResult IopSubsystem::handleRpc(const RpcRequest &)
    {
        return {};
    }

    void IopSubsystem::onSifTransfer(const SifTransfer &)
    {
    }

    // Sem RAM do IOP: com os filmes nativos (ligados por padrao no wotm, main.cpp) nada do jogo pede memoria do IOP. Medido em
    // 2026-10-19 no menu pelo roteiro de pad ate a luta e numa luta de 4 monstros. So o decodificador de filme do proprio jogo
    // (strFileOpen/strFileClose, sendToIOP) a usaria, e ele espera a IPU, que nao existe: sem os filmes nativos o jogo ja parava
    // ali. Se algo pedir, falha com um aviso.
    uint32_t IopSubsystem::allocateMemory(uint32_t size, uint32_t)
    {
        warnNoRam("sceSifAllocIopHeap", 0u, size);
        return 0u;
    }

    bool IopSubsystem::freeMemory(uint32_t address)
    {
        warnNoRam("sceSifFreeIopHeap", address, 0u);
        return false;
    }

    bool IopSubsystem::readMemory(uint32_t address, void *, size_t size) const
    {
        warnNoRam("leitura", address, size);
        return false;
    }

    bool IopSubsystem::writeMemory(uint32_t address, const void *, size_t size)
    {
        warnNoRam("escrita", address, size);
        return false;
    }

    bool IopSubsystem::zeroMemory(uint32_t address, size_t size)
    {
        warnNoRam("zerar", address, size);
        return false;
    }

    bool IopSubsystem::isMemoryRange(uint32_t address, size_t size) const
    {
        warnNoRam("intervalo", address, size);
        return false;
    }

    DebugSnapshot IopSubsystem::debugSnapshot() const
    {
        return {};
    }
}
