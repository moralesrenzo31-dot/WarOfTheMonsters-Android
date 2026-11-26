#ifndef PS2_PAD_H
#define PS2_PAD_H

#include <cstddef>
#include <cstdint>

// Dispositivos que alimentam uma porta do jogo: bit n = gamepad n do raylib (0..3), PS2_PAD_DEV_KEYBOARD = teclado.
// Mais de um dispositivo na mesma porta: os botoes se somam; em cada eixo vale o mais longe do centro.
constexpr uint32_t PS2_PAD_DEV_KEYBOARD = 1u << 8;
constexpr int PS2_PAD_MAX_GAMEPADS = 4;
// Mapa porta -> dispositivos, consultado a cada leitura. Sem funcao: porta n = gamepad n, e o teclado na porta 0.
using PS2PadDeviceMapFn = uint32_t (*)(int port);
extern PS2PadDeviceMapFn g_ps2PadDeviceMap;
// Mapas trocaveis (o jogo pode deixar o jogador escolher as teclas e os botoes). Sem funcao vale a tabela fixa do ps2_pad.cpp.
// Botoes do PS2 apertados num gamepad (mascara com 1 = apertado, bits do scePadRead: 0x4000 = X etc.); os eixos seguem fixos.
using PS2PadGamepadButtonsFn = uint16_t (*)(int pad);
extern PS2PadGamepadButtonsFn g_ps2PadGamepadButtons;
// Teclado inteiro: limpa os bits dos botoes apertados em btns (0 = apertado, como no scePadRead) e pode escrever os eixos em data
// (data[4..7]: direito x/y, esquerdo x/y).
using PS2PadKeyboardFn = void (*)(uint16_t &btns, uint8_t *data);
extern PS2PadKeyboardFn g_ps2PadKeyboard;
// Jogador (0..3) que a leitura em curso da porta alimenta (multitap: o slot 1 das portas e o jogador 3 ou 4). Sem funcao, a porta.
// So o roteiro PS2X_PAD o usa ("botao@3").
using PS2PadPlayerOfPortFn = int (*)(int port);
extern PS2PadPlayerOfPortFn g_ps2PadPlayerOfPort;

class PSPadBackend
{
public:
    PSPadBackend() = default;
    ~PSPadBackend() = default;

    bool readState(int port, int slot, uint8_t *data, size_t size);
};

#endif
