#include "runtime/ps2_pad.h"
#include "ps2_host_backend.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

PS2PadDeviceMapFn g_ps2PadDeviceMap = nullptr;
PS2PadGamepadButtonsFn g_ps2PadGamepadButtons = nullptr;
PS2PadKeyboardFn g_ps2PadKeyboard = nullptr;
PS2PadPlayerOfPortFn g_ps2PadPlayerOfPort = nullptr;

namespace
{
    constexpr uint8_t kPadAnalogMarker = 0x73;
    constexpr uint8_t kPadStickCenter = 0x80;

    constexpr uint16_t PAD_LEFT = 0x0080u;
    constexpr uint16_t PAD_DOWN = 0x0040u;
    constexpr uint16_t PAD_RIGHT = 0x0020u;
    constexpr uint16_t PAD_UP = 0x0010u;
    constexpr uint16_t PAD_START = 0x0008u;
    constexpr uint16_t PAD_R3 = 0x0004u;
    constexpr uint16_t PAD_L3 = 0x0002u;
    constexpr uint16_t PAD_SELECT = 0x0001u;
    constexpr uint16_t PAD_SQUARE = 0x8000u;
    constexpr uint16_t PAD_CROSS = 0x4000u;
    constexpr uint16_t PAD_CIRCLE = 0x2000u;
    constexpr uint16_t PAD_TRIANGLE = 0x1000u;
    constexpr uint16_t PAD_R1 = 0x0800u;
    constexpr uint16_t PAD_L1 = 0x0400u;
    constexpr uint16_t PAD_R2 = 0x0200u;
    constexpr uint16_t PAD_L2 = 0x0100u;

    uint32_t defaultDeviceMap(int port)
    {
        uint32_t devs = port >= 0 && port < PS2_PAD_MAX_GAMEPADS ? 1u << port : 0u;
        if (port == 0)
            devs |= PS2_PAD_DEV_KEYBOARD;
        return devs;
    }

    // Eixo: fica o valor mais longe do centro entre os dispositivos da porta
    void mergeAxis(uint8_t &dst, uint8_t v)
    {
        if (std::abs(int(v) - 0x80) > std::abs(int(dst) - 0x80))
            dst = v;
    }

    void readGamepad(int pad, int port, uint16_t &btns, uint8_t *data)
    {
        static const struct { int button; uint16_t mask; } kMap[] = {
            {GAMEPAD_BUTTON_LEFT_FACE_UP, PAD_UP}, {GAMEPAD_BUTTON_LEFT_FACE_DOWN, PAD_DOWN},
            {GAMEPAD_BUTTON_LEFT_FACE_LEFT, PAD_LEFT}, {GAMEPAD_BUTTON_LEFT_FACE_RIGHT, PAD_RIGHT},
            {GAMEPAD_BUTTON_RIGHT_FACE_DOWN, PAD_CROSS}, {GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, PAD_CIRCLE},
            {GAMEPAD_BUTTON_RIGHT_FACE_LEFT, PAD_SQUARE}, {GAMEPAD_BUTTON_RIGHT_FACE_UP, PAD_TRIANGLE},
            {GAMEPAD_BUTTON_LEFT_TRIGGER_1, PAD_L1}, {GAMEPAD_BUTTON_RIGHT_TRIGGER_1, PAD_R1},
            {GAMEPAD_BUTTON_LEFT_TRIGGER_2, PAD_L2}, {GAMEPAD_BUTTON_RIGHT_TRIGGER_2, PAD_R2},
            {GAMEPAD_BUTTON_MIDDLE_RIGHT, PAD_START}, {GAMEPAD_BUTTON_MIDDLE_LEFT, PAD_SELECT},
            {GAMEPAD_BUTTON_LEFT_THUMB, PAD_L3}, {GAMEPAD_BUTTON_RIGHT_THUMB, PAD_R3},
        };
        if (g_ps2PadGamepadButtons)
            btns &= static_cast<uint16_t>(~g_ps2PadGamepadButtons(pad));
        else
            for (const auto &m : kMap)
                if (IsGamepadButtonDown(pad, m.button))
                    btns &= ~m.mask;

        float lx = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_X);
        float ly = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_Y);
        float rx = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_RIGHT_X);
        float ry = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_RIGHT_Y);
        // PS2X_PADLOG: nome de cada gamepad lido (e a porta) e cada mudanca dos eixos (>= 0,05) no stderr, com o horario.
        // PS2X_PAD_DEADZONE=<0..1>: zera o eixo com |valor| abaixo do limite (padrao 0,25; 0 = sem zona morta).
        static const bool padLog = std::getenv("PS2X_PADLOG") != nullptr;
        static const float deadzone = std::getenv("PS2X_PAD_DEADZONE") ? static_cast<float>(std::atof(std::getenv("PS2X_PAD_DEADZONE"))) : 0.25f;
        if (padLog)
        {
            static int namedPort[PS2_PAD_MAX_GAMEPADS] = {-1, -1, -1, -1};
            static float last[PS2_PAD_MAX_GAMEPADS][4] = {};
            if (namedPort[pad] != port)
            {
                namedPort[pad] = port;
                std::fprintf(stderr, "[pad] gamepad %d -> porta %d: %s (eixos: %d)\n", pad, port + 1, GetGamepadName(pad), GetGamepadAxisCount(pad));
            }
            const float cur[4] = {lx, ly, rx, ry};
            bool changed = false;
            for (int i = 0; i < 4; ++i)
                changed |= std::fabs(cur[i] - last[pad][i]) >= 0.05f;
            if (changed)
            {
                std::fprintf(stderr, "[pad] t=%.3f gamepad %d esq=%+.2f,%+.2f dir=%+.2f,%+.2f\n", GetTime(), pad, lx, ly, rx, ry);
                std::copy(cur, cur + 4, last[pad]);
            }
        }
        if (deadzone > 0.f)
            for (float *a : {&lx, &ly, &rx, &ry})
                if (std::fabs(*a) < deadzone)
                    *a = 0.f;
        mergeAxis(data[6], static_cast<uint8_t>(128 + lx * 127));
        mergeAxis(data[7], static_cast<uint8_t>(128 + ly * 127));
        mergeAxis(data[4], static_cast<uint8_t>(128 + rx * 127));
        mergeAxis(data[5], static_cast<uint8_t>(128 + ry * 127));
    }

    // Mapeamento do teclado (definido pelo dono):
    //   Setas = analogico esquerdo        I/J/K/L = D-pad (cima/esquerda/baixo/direita)
    //   Espaco = X   Z = quadrado   X = triangulo   S = bola
    //   Enter = Start   Backspace = Select
    //   Q = L1   W = R1   Shift = L1+R1   A = L2   C = R2
    void readKeyboard(uint16_t &btns, uint8_t *data)
    {
        if (g_ps2PadKeyboard)
        {
            g_ps2PadKeyboard(btns, data);
            return;
        }
        static const struct { int key; uint16_t mask; } kMap[] = {
            {KEY_I, PAD_UP}, {KEY_K, PAD_DOWN}, {KEY_J, PAD_LEFT}, {KEY_L, PAD_RIGHT},
            {KEY_SPACE, PAD_CROSS}, {KEY_S, PAD_CIRCLE}, {KEY_Z, PAD_SQUARE}, {KEY_X, PAD_TRIANGLE},
            {KEY_Q, PAD_L1}, {KEY_W, PAD_R1}, {KEY_LEFT_SHIFT, PAD_L1 | PAD_R1}, {KEY_RIGHT_SHIFT, PAD_L1 | PAD_R1},
            {KEY_A, PAD_L2}, {KEY_C, PAD_R2}, {KEY_ENTER, PAD_START}, {KEY_BACKSPACE, PAD_SELECT},
        };
        for (const auto &m : kMap)
            if (IsKeyDown(m.key))
                btns &= ~m.mask;

        // Analogico esquerdo pelas setas (so quando alguma seta esta pressionada; senao fica o valor do gamepad/centro)
        const bool aL = IsKeyDown(KEY_LEFT), aR = IsKeyDown(KEY_RIGHT), aU = IsKeyDown(KEY_UP), aD = IsKeyDown(KEY_DOWN);
        if (aL != aR)
            data[6] = aL ? 0x00 : 0xFF;
        if (aU != aD)
            data[7] = aU ? 0x00 : 0xFF;
    }

    // Roteiro de botoes por tempo (teste sem tela): PS2X_PAD="seg:dur:botao;seg:dur:botao;..." (botao: up,down,left,right,cross,
    // circle,square,triangle,l1,r1,l2,r2,start,select). Vale para o jogador 1 (porta 0); "botao@2" manda para o jogador 2 (porta 1),
    // "@3" e "@4" para os jogadores 3 e 4 (slot 1 das portas, g_ps2PadPlayerOfPort). `port` aqui e o jogador.
    void applyScript(int port, uint16_t &btns)
    {
        struct Step { double t0, dur; uint16_t mask; int port; };
        static std::vector<Step> steps;
        static bool parsed = false;
        if (!parsed)
        {
            parsed = true;
            if (const char *env = std::getenv("PS2X_PAD"))
            {
                std::string s(env);
                size_t pos = 0;
                while (pos < s.size())
                {
                    size_t end = s.find(';', pos);
                    if (end == std::string::npos) end = s.size();
                    std::string item = s.substr(pos, end - pos);
                    pos = end + 1;
                    size_t a = item.find(':'), b = item.find(':', a + 1);
                    if (a == std::string::npos || b == std::string::npos) continue;
                    std::string name = item.substr(b + 1);
                    int stepPort = 0;
                    const size_t at = name.find('@');
                    if (at != std::string::npos)
                    {
                        stepPort = std::max(0, std::atoi(name.c_str() + at + 1) - 1);
                        name.resize(at);
                    }
                    uint16_t m = 0;
                    if (name == "up") m = PAD_UP; else if (name == "down") m = PAD_DOWN; else if (name == "left") m = PAD_LEFT;
                    else if (name == "right") m = PAD_RIGHT; else if (name == "cross") m = PAD_CROSS; else if (name == "circle") m = PAD_CIRCLE;
                    else if (name == "square") m = PAD_SQUARE; else if (name == "triangle") m = PAD_TRIANGLE; else if (name == "l1") m = PAD_L1;
                    else if (name == "r1") m = PAD_R1; else if (name == "l2") m = PAD_L2; else if (name == "r2") m = PAD_R2;
                    else if (name == "start") m = PAD_START; else if (name == "select") m = PAD_SELECT;
                    if (m) steps.push_back({std::atof(item.substr(0, a).c_str()), std::atof(item.substr(a + 1, b - a - 1).c_str()), m, stepPort});
                }
            }
        }
        if (steps.empty() || port < 0 || port > 3)
            return;
        const double now = GetTime();
        static uint16_t lastBtns[4] = {0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu};
        static unsigned long calls[4] = {};
        ++calls[port];
        for (const Step &st : steps)
            if (st.port == port && now >= st.t0 && now < st.t0 + st.dur)
                btns &= ~st.mask;
        if (btns != lastBtns[port])
        {
            std::fprintf(stderr, "[pad] t=%.1f porta %d readState#%lu btns=%04x\n", now, port + 1, calls[port], btns);
            lastBtns[port] = btns;
        }
    }
}

#if defined(__ANDROID__)
void ps2AndroidReadTouchPad(uint16_t &btns, uint8_t *data);
#endif

bool PSPadBackend::readState(int port, int /*slot*/, uint8_t *data, size_t size)
{
    if (!data || size < 32)
        return false;

    std::memset(data, 0, 32);
    data[0] = 0x01;
    data[1] = kPadAnalogMarker;
    data[2] = 0xFF;
    data[3] = 0xFF;
    data[4] = data[5] = data[6] = data[7] = kPadStickCenter;

    uint16_t btns = 0xFFFFu;
    const uint32_t devs = g_ps2PadDeviceMap ? g_ps2PadDeviceMap(port) : defaultDeviceMap(port);
    for (int pad = 0; pad < PS2_PAD_MAX_GAMEPADS; ++pad)
        if ((devs & (1u << pad)) && IsGamepadAvailable(pad))
            readGamepad(pad, port, btns, data);
    if (devs & PS2_PAD_DEV_KEYBOARD)
        readKeyboard(btns, data);
#if defined(__ANDROID__)
    if (port == 0)
        ps2AndroidReadTouchPad(btns, data);
#endif
    applyScript(g_ps2PadPlayerOfPort ? g_ps2PadPlayerOfPort(port) : port, btns);

    data[2] = static_cast<uint8_t>(btns & 0xFF);
    data[3] = static_cast<uint8_t>(btns >> 8);
    return true;
}
