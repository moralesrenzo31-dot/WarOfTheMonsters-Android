#if defined(__ANDROID__)
#include "raylib.h"
#include "runtime/ps2_pad.h"
#include <GLES2/gl2.h>
#include <jni.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>

// ---------------------------------------------------------------------------------------------------------------------------
// Desktop GLAD / GLFW extension pointers declared as extern "C" in wotm_msaa.hpp and wotm_fx.hpp.
// On Android, Raylib uses EGL + OpenGL ES 2.0. The VtxStream (wotm_fx.hpp: one VBO upload per flush + GPU resident arena) only
// needs core GLES2 buffer / attribute / draw calls, so we wire those to libGLESv2 directly. Vertex Array Objects are emulated
// (GLES2 has no core VAO): the "VAO" records its VBO and attribute layout and re-applies it when bound, which is safe whether or
// not rlgl itself uses OES VAOs. MSAA / PBO / fence / query pointers stay null so those desktop-only paths keep their fallbacks.
// ---------------------------------------------------------------------------------------------------------------------------
namespace
{
    struct FakeAttrib
    {
        int size = 0;
        unsigned type = 0;
        unsigned char norm = 0;
        int stride = 0;
        const void *ptr = nullptr;
        bool enabled = false;
    };
    struct FakeVao
    {
        unsigned vbo = 0;
        FakeAttrib attr[8];
    };
    constexpr int kMaxFakeVao = 16;
    FakeVao g_vaos[kMaxFakeVao + 1];
    int g_vaoCount = 0;
    unsigned g_curVao = 0;          // VAO being "recorded"/bound (0 = none)
    unsigned g_enabledMask = 0;     // attributes enabled by an applied fake VAO

    void GL_APIENTRY fakeGenVertexArrays(int n, unsigned *out)
    {
        for (int i = 0; i < n; ++i)
            out[i] = (g_vaoCount < kMaxFakeVao) ? unsigned(++g_vaoCount) : 0u;
    }
    void GL_APIENTRY fakeBindVertexArray(unsigned id)
    {
        if (id == 0 || id > unsigned(g_vaoCount))
        {
            for (unsigned a = 0; a < 8; ++a)
                if (g_enabledMask & (1u << a))
                    glDisableVertexAttribArray(a);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            g_enabledMask = 0;
            g_curVao = 0;
            return;
        }
        g_curVao = id;
        const FakeVao &v = g_vaos[id];
        if (!v.vbo)
            return;   // still being recorded (makeVao)
        glBindBuffer(GL_ARRAY_BUFFER, v.vbo);
        for (unsigned a = 0; a < 8; ++a)
        {
            const FakeAttrib &at = v.attr[a];
            if (!at.enabled)
                continue;
            glVertexAttribPointer(a, at.size, at.type, at.norm, at.stride, at.ptr);
            glEnableVertexAttribArray(a);
            g_enabledMask |= (1u << a);
        }
    }
    void GL_APIENTRY fakeBindBuffer(unsigned target, unsigned buf)
    {
        if (g_curVao && target == GL_ARRAY_BUFFER && buf)
            g_vaos[g_curVao].vbo = buf;
        glBindBuffer(target, buf);
    }
    void GL_APIENTRY fakeVertexAttribPointer(unsigned idx, int size, unsigned type, unsigned char norm, int stride, const void *ptr)
    {
        if (g_curVao && idx < 8)
        {
            FakeAttrib &at = g_vaos[g_curVao].attr[idx];
            at.size = size; at.type = type; at.norm = norm; at.stride = stride; at.ptr = ptr;
        }
        glVertexAttribPointer(idx, size, type, norm, stride, ptr);
    }
    void GL_APIENTRY fakeEnableVertexAttribArray(unsigned idx)
    {
        if (g_curVao && idx < 8)
        {
            g_vaos[g_curVao].attr[idx].enabled = true;
            g_enabledMask |= (1u << idx);
        }
        glEnableVertexAttribArray(idx);
    }
    void GL_APIENTRY wrapBufferData(unsigned t, ptrdiff_t s, const void *d, unsigned u) { glBufferData(t, GLsizeiptr(s), d, u); }
    void GL_APIENTRY wrapBufferSubData(unsigned t, ptrdiff_t o, ptrdiff_t s, const void *d) { glBufferSubData(t, GLintptr(o), GLsizeiptr(s), d); }
}

extern "C" {
void (*glad_glGenFramebuffers)(int, unsigned *) = nullptr;
void (*glad_glDeleteFramebuffers)(int, const unsigned *) = nullptr;
void (*glad_glBindFramebuffer)(unsigned, unsigned) = nullptr;
unsigned (*glad_glCheckFramebufferStatus)(unsigned) = nullptr;
void (*glad_glGenRenderbuffers)(int, unsigned *) = nullptr;
void (*glad_glDeleteRenderbuffers)(int, const unsigned *) = nullptr;
void (*glad_glBindRenderbuffer)(unsigned, unsigned) = nullptr;
void (*glad_glRenderbufferStorage)(unsigned, unsigned, int, int) = nullptr;
void (*glad_glRenderbufferStorageMultisample)(unsigned, int, unsigned, int, int) = nullptr;
void (*glad_glFramebufferRenderbuffer)(unsigned, unsigned, unsigned, unsigned) = nullptr;
void (*glad_glBlitFramebuffer)(int, int, int, int, int, int, int, int, unsigned, unsigned) = nullptr;
void (*glad_glGetIntegerv)(unsigned, int *) = nullptr;
void (*glad_glDrawBuffer)(unsigned) = nullptr;
void (*glad_glReadBuffer)(unsigned) = nullptr;

void *(*glad_glFenceSync)(unsigned, unsigned) = nullptr;
unsigned (*glad_glClientWaitSync)(void *, unsigned, unsigned long long) = nullptr;
void (*glad_glWaitSync)(void *, unsigned, unsigned long long) = nullptr;
void (*glad_glDeleteSync)(void *) = nullptr;
void (*glad_glFlush)(void) = nullptr;
void *(*glad_glMapBuffer)(unsigned, unsigned) = nullptr;   // no PBO readback on GLES2
}

// Real definitions (separate block so the types match the extern declarations in wotm_fx.hpp exactly)
extern "C" {
void (*glad_glGenBuffers)(int, unsigned *) = reinterpret_cast<void (*)(int, unsigned *)>(&glGenBuffers);
void (*glad_glBindBuffer)(unsigned, unsigned) = &fakeBindBuffer;
void (*glad_glBufferData)(unsigned, ptrdiff_t, const void *, unsigned) = &wrapBufferData;
unsigned char (*glad_glUnmapBuffer)(unsigned) = nullptr;

void (*glad_glGenVertexArrays)(int, unsigned *) = &fakeGenVertexArrays;
void (*glad_glBindVertexArray)(unsigned) = &fakeBindVertexArray;
void (*glad_glVertexAttribPointer)(unsigned, int, unsigned, unsigned char, int, const void *) = &fakeVertexAttribPointer;
void (*glad_glEnableVertexAttribArray)(unsigned) = &fakeEnableVertexAttribArray;
void (*glad_glUseProgram)(unsigned) = reinterpret_cast<void (*)(unsigned)>(&glUseProgram);
void (*glad_glUniformMatrix4fv)(int, int, unsigned char, const float *) =
    reinterpret_cast<void (*)(int, int, unsigned char, const float *)>(&glUniformMatrix4fv);
void (*glad_glUniform4f)(int, float, float, float, float) = reinterpret_cast<void (*)(int, float, float, float, float)>(&glUniform4f);
void (*glad_glUniform1i)(int, int) = reinterpret_cast<void (*)(int, int)>(&glUniform1i);
void (*glad_glActiveTexture)(unsigned) = reinterpret_cast<void (*)(unsigned)>(&glActiveTexture);
void (*glad_glBindTexture)(unsigned, unsigned) = reinterpret_cast<void (*)(unsigned, unsigned)>(&glBindTexture);
void (*glad_glDrawArrays)(unsigned, int, int) = reinterpret_cast<void (*)(unsigned, int, int)>(&glDrawArrays);
void (*glad_glBufferSubData)(unsigned, ptrdiff_t, ptrdiff_t, const void *) = &wrapBufferSubData;

void (*glad_glGenQueries)(int, unsigned *) = nullptr;
void (*glad_glBeginQuery)(unsigned, unsigned) = nullptr;
void (*glad_glEndQuery)(unsigned) = nullptr;
void (*glad_glGetQueryObjectui64v)(unsigned, unsigned, unsigned long long *) = nullptr;

void *glfwGetCurrentContext(void) { return nullptr; }
void glfwWindowHint(int, int) {}
void *glfwCreateWindow(int, int, const char *, void *, void *) { return nullptr; }
void glfwMakeContextCurrent(void *) {}
}

// ---------------------------------------------------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------------------------------------------------
// Customizable Touch HUD: Individual scaling & repositioning, distinct PS2 button mappings, and persistent layout saving
// ---------------------------------------------------------------------------------------------------------------------------
namespace
{
    constexpr uint16_t PAD_LEFT = 0x0080u;
    constexpr uint16_t PAD_DOWN = 0x0040u;
    constexpr uint16_t PAD_RIGHT = 0x0020u;
    constexpr uint16_t PAD_UP = 0x0010u;
    constexpr uint16_t PAD_START = 0x0008u;
    constexpr uint16_t PAD_SELECT = 0x0001u;
    constexpr uint16_t PAD_SQUARE = 0x8000u;
    constexpr uint16_t PAD_CROSS = 0x4000u;
    constexpr uint16_t PAD_CIRCLE = 0x2000u;
    constexpr uint16_t PAD_TRIANGLE = 0x1000u;
    constexpr uint16_t PAD_R1 = 0x0800u;
    constexpr uint16_t PAD_L1 = 0x0400u;
    constexpr uint16_t PAD_R2 = 0x0200u;
    constexpr uint16_t PAD_L2 = 0x0100u;

    // JNI bridge to GameActivity.returnToLauncher() so players can always return to Launcher/Settings (even with Skip Launcher enabled)
    std::mutex g_jniMutex;
    JavaVM *g_androidJvm = nullptr;
    jobject g_gameActivityRef = nullptr;

    // Pause & live-settings reload state shared across Android UI, EE, audio & render threads
    std::atomic<bool> g_androidGamePaused{false};
    std::atomic<uint32_t> g_liveSettingsSeq{1u};
    std::atomic<void (*)(bool)> g_pauseCallback{nullptr};

    void requestReturnToLauncher()
    {
        JavaVM *jvm = nullptr;
        jobject act = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_jniMutex);
            jvm = g_androidJvm;
            act = g_gameActivityRef;
        }
        if (!jvm || !act)
            return;
        JNIEnv *env = nullptr;
        bool attached = false;
        if (jvm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK)
        {
            if (jvm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
                return;
            attached = true;
        }
        jclass cls = env->GetObjectClass(act);
        if (cls)
        {
            jmethodID mid = env->GetMethodID(cls, "returnToLauncher", "()V");
            if (mid)
                env->CallVoidMethod(act, mid);
            env->DeleteLocalRef(cls);
        }
        if (env->ExceptionCheck())
            env->ExceptionClear();
        if (attached)
            jvm->DetachCurrentThread();
    }

    // Touch state & per-button 35 ms tap latch protected by g_touchLatchMutex so render thread
    // writes and EE / host menu reads are completely race-free.
    // g_touchStatePacked: bits [0..15] = active-low held buttons, [16..23] = lx, [24..31] = ly
    // g_touchRightStickPacked: bits [0..7] = rx, [8..15] = ry (0x80 = center)
    std::mutex g_touchLatchMutex;
    uint32_t g_touchStatePacked = 0x8080FFFFu;
    uint16_t g_touchRightStickPacked = 0x8080u;
    uint16_t g_touchPendingTapMask = 0u;
    std::chrono::steady_clock::time_point g_touchTapUntil[16] = {};
    uint16_t g_prevTouchActiveMask = 0u;
    bool g_showTouchOverlay = true;
    bool g_prevToggleDown = false;
    bool g_editMode = false;
    bool g_prevEditToggleDown = false;
    bool g_prevLauncherDown = false;
    double g_launcherConfirmUntil = 0.0;
    float g_launcherBaseScale = 1.0f;

    enum TouchOwnerKind
    {
        OWN_NONE = 0,
        OWN_TOP_UI,
        OWN_STICK,
        OWN_DPAD,
        OWN_BTN,
        OWN_TAUNT,
        OWN_PAUSE,
        OWN_CAMERA,
    };
    struct TouchOwner
    {
        int id = -1;
        TouchOwnerKind kind = OWN_NONE;
        int sub = -1; // elemId for OWN_BTN
        Vector2 lastPos{0.0f, 0.0f};
        Vector2 startPos{0.0f, 0.0f};
        bool dragEngaged = false;
    };
    std::vector<TouchOwner> g_touchOwners;
    int g_dragTouchId = -1;

    inline bool touchCamEnabled()
    {
        static uint32_t s_seq = 0;
        static bool s_val = true;
        const uint32_t seq = g_liveSettingsSeq.load(std::memory_order_acquire);
        if (seq != s_seq)
        {
            s_seq = seq;
            const char *e = std::getenv("WOTM_TOUCH_CAM");
            s_val = !(e && (e[0] == '0' || e[0] == 'f' || e[0] == 'F'));
        }
        return s_val;
    }

    inline float touchCamSens()
    {
        static uint32_t s_seq = 0;
        static float s_val = 1.5f;
        const uint32_t seq = g_liveSettingsSeq.load(std::memory_order_acquire);
        if (seq != s_seq)
        {
            s_seq = seq;
            const char *e = std::getenv("WOTM_TOUCH_CAM_SENS");
            const float v = (e && *e) ? static_cast<float>(std::atof(e)) : 1.5f;
            s_val = (v >= 0.3f && v <= 5.0f) ? v : 1.5f;
        }
        return s_val;
    }

    inline TouchOwner *findTouchOwner(int id)
    {
        for (auto &o : g_touchOwners)
            if (o.id == id)
                return &o;
        return nullptr;
    }

    inline int findTouchIndexById(int id, int touchCount)
    {
        for (int i = 0; i < touchCount; ++i)
            if (GetTouchPointId(i) == id)
                return i;
        return -1;
    }

    // Configurable HUD parameters: Each button and control element has its own independent scale and position!
    struct HudLayout
    {
        float opacity = 0.85f;         // 0.30f .. 1.00f

        // Individual element scales (0.50f .. 2.00f)
        float stickScale = 1.0f;
        float dpadScale = 1.0f;
        float attackScale = 1.0f;      // Square (Light attack / Ranged punch)
        float grabScale = 1.0f;        // Circle (Grab / Climb / Throw)
        float heavyScale = 1.0f;       // Triangle (Heavy smash)
        float jumpScale = 1.0f;        // Cross (Jump / Menu confirm)
        float ulti1Scale = 1.0f;       // Square + Cross (Special 1)
        float ulti2Scale = 1.0f;       // Triangle + Circle (Special 2 / Roar)
        float lockScale = 1.0f;        // R1 (Lock-on target)
        float shieldScale = 1.0f;      // L1 (Shield / Guard)
        float dodgeLScale = 1.0f;      // L2 (Dodge Left)
        float dodgeRScale = 1.0f;      // R2 (Dodge Right)
        float tauntScale = 1.0f;       // Select (Taunt)
        float pauseScale = 1.0f;       // Start (Pause)
        float menuBtnScale = 1.0f;     // Top Dock: MENU
        float hideBtnScale = 1.0f;     // Top Dock: OCULTAR/MOSTRAR
        float editBtnScale = 1.0f;     // Top Dock: AJUSTAR

        // Individual element pixel offsets
        float stickDx = 0.0f, stickDy = 0.0f;
        float dpadDx = 0.0f, dpadDy = 0.0f;
        float attackDx = 0.0f, attackDy = 0.0f;
        float grabDx = 0.0f, grabDy = 0.0f;
        float heavyDx = 0.0f, heavyDy = 0.0f;
        float jumpDx = 0.0f, jumpDy = 0.0f;
        float ulti1Dx = 0.0f, ulti1Dy = 0.0f;
        float ulti2Dx = 0.0f, ulti2Dy = 0.0f;
        float lockDx = 0.0f, lockDy = 0.0f;
        float shieldDx = 0.0f, shieldDy = 0.0f;
        float dodgeLDx = 0.0f, dodgeLDy = 0.0f;
        float dodgeRDx = 0.0f, dodgeRDy = 0.0f;
        float tauntDx = 0.0f, tauntDy = 0.0f;
        float pauseDx = 0.0f, pauseDy = 0.0f;
        float menuBtnDx = 0.0f, menuBtnDy = 0.0f;
        float hideBtnDx = 0.0f, hideBtnDy = 0.0f;
        float editBtnDx = 0.0f, editBtnDy = 0.0f;
    } g_hud;

    enum HudElemId
    {
        ELEM_STICK = 0,
        ELEM_DPAD,
        ELEM_ATTACK,   // Square [ ]
        ELEM_GRAB,     // Circle (O)
        ELEM_HEAVY,    // Triangle (/\)
        ELEM_JUMP,     // Cross (X)
        ELEM_ULTI1,
        ELEM_ULTI2,
        ELEM_LOCK,
        ELEM_SHIELD,
        ELEM_DODGEL,
        ELEM_DODGER,
        ELEM_TAUNT,
        ELEM_PAUSE,
        ELEM_TOP_MENU,
        ELEM_TOP_HIDE,
        ELEM_TOP_EDIT,
        ELEM_COUNT
    };

    static int g_selectedElement = ELEM_ATTACK; // Currently selected element in Edit Mode
    static int g_draggedElement = -1;
    static Vector2 g_dragStartTouch{0.0f, 0.0f};
    static bool g_hudLoaded = false;

    inline int hudLangCode()
    {
        static uint32_t s_seq = 0;
        static int s_lang = 0;
        const uint32_t seq = g_liveSettingsSeq.load(std::memory_order_acquire);
        if (seq != s_seq)
        {
            s_seq = seq;
            const char *e = std::getenv("WOTM_LANG");
            if (e && (e[0] == 'e' || e[0] == 'E') && (e[1] == 'n' || e[1] == 'N'))
                s_lang = 1;
            else if (e && (e[0] == 'p' || e[0] == 'P'))
                s_lang = 2;
            else
                s_lang = 0;
        }
        return s_lang;
    }

    inline const char *elemName(int id)
    {
        const int lang = hudLangCode();
        if (lang == 1)
        {
            switch (id)
            {
            case ELEM_STICK: return "ANALOG STICK";
            case ELEM_DPAD: return "D-PAD";
            case ELEM_ATTACK: return "ATTACK [ ] (SQUARE)";
            case ELEM_GRAB: return "GRAB (O) (CIRCLE)";
            case ELEM_HEAVY: return "HEAVY (/\\) (TRIANGLE)";
            case ELEM_JUMP: return "JUMP (X) (CROSS)";
            case ELEM_ULTI1: return "ULTI 1: SPECIAL ([ ]+X)";
            case ELEM_ULTI2: return "ULTI 2: ROAR (/\\+O)";
            case ELEM_LOCK: return "LOCK-ON (R1)";
            case ELEM_SHIELD: return "BLOCK (L1)";
            case ELEM_DODGEL: return "DODGE LEFT (L2)";
            case ELEM_DODGER: return "DODGE RIGHT (R2)";
            case ELEM_TAUNT: return "TAUNT (SELECT)";
            case ELEM_PAUSE: return "PAUSE (START)";
            case ELEM_TOP_MENU: return "TOP MENU BUTTON";
            case ELEM_TOP_HIDE: return "TOP HIDE/SHOW BUTTON";
            case ELEM_TOP_EDIT: return "TOP EDIT BUTTON";
            default: return "CONTROL";
            }
        }
        if (lang == 2)
        {
            switch (id)
            {
            case ELEM_STICK: return "ANALOGICO";
            case ELEM_DPAD: return "DIRECIONAL D-PAD";
            case ELEM_ATTACK: return "ATACAR [ ] (QUADRADO)";
            case ELEM_GRAB: return "AGARRAR (O) (CIRCULO)";
            case ELEM_HEAVY: return "FORTE (/\\) (TRIANGULO)";
            case ELEM_JUMP: return "PULAR (X) (CRUZ)";
            case ELEM_ULTI1: return "ULTI 1: ESPECIAL ([ ]+X)";
            case ELEM_ULTI2: return "ULTI 2: RUGIDO (/\\+O)";
            case ELEM_LOCK: return "TRAVAR ALVO (R1)";
            case ELEM_SHIELD: return "DEFESA (L1)";
            case ELEM_DODGEL: return "ESQUIVA ESQ (L2)";
            case ELEM_DODGER: return "ESQUIVA DIR (R2)";
            case ELEM_TAUNT: return "PROVOCAR (SELECT)";
            case ELEM_PAUSE: return "PAUSA (START)";
            case ELEM_TOP_MENU: return "BOTAO MENU";
            case ELEM_TOP_HIDE: return "BOTAO OCULTAR/MOSTRAR";
            case ELEM_TOP_EDIT: return "BOTAO AJUSTAR";
            default: return "ELEMENTO";
            }
        }
        switch (id)
        {
        case ELEM_STICK: return "STICK ANALOGICO";
        case ELEM_DPAD: return "CRUCETA D-PAD";
        case ELEM_ATTACK: return "ATACAR [ ] (CUADRADO)";
        case ELEM_GRAB: return "AGARRAR (O) (CIRCULO)";
        case ELEM_HEAVY: return "FUERTE (/\\) (TRIANGULO)";
        case ELEM_JUMP: return "SALTAR (X) (CRUZ)";
        case ELEM_ULTI1: return "ULTI 1: ESPECIAL ([ ]+X)";
        case ELEM_ULTI2: return "ULTI 2: RUGIDO (/\\+O)";
        case ELEM_LOCK: return "FIJAR (R1)";
        case ELEM_SHIELD: return "ESCUDO (L1)";
        case ELEM_DODGEL: return "ESQUIVA IZQ (L2)";
        case ELEM_DODGER: return "ESQUIVA DER (R2)";
        case ELEM_TAUNT: return "BURLA (SELECT)";
        case ELEM_PAUSE: return "PAUSA (START)";
        case ELEM_TOP_MENU: return "BOTON SUPERIOR MENU";
        case ELEM_TOP_HIDE: return "BOTON SUPERIOR OCULTAR";
        case ELEM_TOP_EDIT: return "BOTON SUPERIOR AJUSTAR";
        default: return "ELEMENTO";
        }
    }

    inline float *elemScalePtr(int id)
    {
        switch (id)
        {
        case ELEM_STICK: return &g_hud.stickScale;
        case ELEM_DPAD: return &g_hud.dpadScale;
        case ELEM_ATTACK: return &g_hud.attackScale;
        case ELEM_GRAB: return &g_hud.grabScale;
        case ELEM_HEAVY: return &g_hud.heavyScale;
        case ELEM_JUMP: return &g_hud.jumpScale;
        case ELEM_ULTI1: return &g_hud.ulti1Scale;
        case ELEM_ULTI2: return &g_hud.ulti2Scale;
        case ELEM_LOCK: return &g_hud.lockScale;
        case ELEM_SHIELD: return &g_hud.shieldScale;
        case ELEM_DODGEL: return &g_hud.dodgeLScale;
        case ELEM_DODGER: return &g_hud.dodgeRScale;
        case ELEM_TAUNT: return &g_hud.tauntScale;
        case ELEM_PAUSE: return &g_hud.pauseScale;
        case ELEM_TOP_MENU: return &g_hud.menuBtnScale;
        case ELEM_TOP_HIDE: return &g_hud.hideBtnScale;
        case ELEM_TOP_EDIT: return &g_hud.editBtnScale;
        default: return &g_hud.attackScale;
        }
    }

    inline void elemAddDelta(int id, float ddx, float ddy)
    {
        switch (id)
        {
        case ELEM_STICK: g_hud.stickDx += ddx; g_hud.stickDy += ddy; break;
        case ELEM_DPAD: g_hud.dpadDx += ddx; g_hud.dpadDy += ddy; break;
        case ELEM_ATTACK: g_hud.attackDx += ddx; g_hud.attackDy += ddy; break;
        case ELEM_GRAB: g_hud.grabDx += ddx; g_hud.grabDy += ddy; break;
        case ELEM_HEAVY: g_hud.heavyDx += ddx; g_hud.heavyDy += ddy; break;
        case ELEM_JUMP: g_hud.jumpDx += ddx; g_hud.jumpDy += ddy; break;
        case ELEM_ULTI1: g_hud.ulti1Dx += ddx; g_hud.ulti1Dy += ddy; break;
        case ELEM_ULTI2: g_hud.ulti2Dx += ddx; g_hud.ulti2Dy += ddy; break;
        case ELEM_LOCK: g_hud.lockDx += ddx; g_hud.lockDy += ddy; break;
        case ELEM_SHIELD: g_hud.shieldDx += ddx; g_hud.shieldDy += ddy; break;
        case ELEM_DODGEL: g_hud.dodgeLDx += ddx; g_hud.dodgeLDy += ddy; break;
        case ELEM_DODGER: g_hud.dodgeRDx += ddx; g_hud.dodgeRDy += ddy; break;
        case ELEM_TAUNT: g_hud.tauntDx += ddx; g_hud.tauntDy += ddy; break;
        case ELEM_PAUSE: g_hud.pauseDx += ddx; g_hud.pauseDy += ddy; break;
        case ELEM_TOP_MENU: g_hud.menuBtnDx += ddx; g_hud.menuBtnDy += ddy; break;
        case ELEM_TOP_HIDE: g_hud.hideBtnDx += ddx; g_hud.hideBtnDy += ddy; break;
        case ELEM_TOP_EDIT: g_hud.editBtnDx += ddx; g_hud.editBtnDy += ddy; break;
        }
    }

    inline void setAllElementScales(float s)
    {
        for (int id = 0; id < ELEM_COUNT; ++id)
            *elemScalePtr(id) = s;
    }

    inline void elemReset(int id)
    {
        *elemScalePtr(id) = (id >= ELEM_TOP_MENU) ? 1.0f : g_launcherBaseScale;
        switch (id)
        {
        case ELEM_STICK: g_hud.stickDx = g_hud.stickDy = 0.0f; break;
        case ELEM_DPAD: g_hud.dpadDx = g_hud.dpadDy = 0.0f; break;
        case ELEM_ATTACK: g_hud.attackDx = g_hud.attackDy = 0.0f; break;
        case ELEM_GRAB: g_hud.grabDx = g_hud.grabDy = 0.0f; break;
        case ELEM_HEAVY: g_hud.heavyDx = g_hud.heavyDy = 0.0f; break;
        case ELEM_JUMP: g_hud.jumpDx = g_hud.jumpDy = 0.0f; break;
        case ELEM_ULTI1: g_hud.ulti1Dx = g_hud.ulti1Dy = 0.0f; break;
        case ELEM_ULTI2: g_hud.ulti2Dx = g_hud.ulti2Dy = 0.0f; break;
        case ELEM_LOCK: g_hud.lockDx = g_hud.lockDy = 0.0f; break;
        case ELEM_SHIELD: g_hud.shieldDx = g_hud.shieldDy = 0.0f; break;
        case ELEM_DODGEL: g_hud.dodgeLDx = g_hud.dodgeLDy = 0.0f; break;
        case ELEM_DODGER: g_hud.dodgeRDx = g_hud.dodgeRDy = 0.0f; break;
        case ELEM_TAUNT: g_hud.tauntDx = g_hud.tauntDy = 0.0f; break;
        case ELEM_PAUSE: g_hud.pauseDx = g_hud.pauseDy = 0.0f; break;
        case ELEM_TOP_MENU: g_hud.menuBtnDx = g_hud.menuBtnDy = 0.0f; break;
        case ELEM_TOP_HIDE: g_hud.hideBtnDx = g_hud.hideBtnDy = 0.0f; break;
        case ELEM_TOP_EDIT: g_hud.editBtnDx = g_hud.editBtnDy = 0.0f; break;
        }
    }

    std::string getHudConfigPath()
    {
        const char *home = std::getenv("HOME");
        if (home && home[0])
            return std::string(home) + "/hud_layout.ini";
        const char *assets = std::getenv("WOTM_ASSET_DIR");
        if (assets && assets[0])
            return std::string(assets) + "/../hud_layout.ini";
        return "hud_layout.ini";
    }

    void saveHudLayout();

    void loadHudLayout()
    {
        if (g_hudLoaded) return;
        g_hudLoaded = true;

        if (const char *envShow = std::getenv("WOTM_HUD_SHOW"))
        {
            g_showTouchOverlay = (envShow[0] != '0');
        }

        if (const char *envScale = std::getenv("WOTM_HUD_SCALE"))
        {
            const float s = static_cast<float>(std::atof(envScale));
            if (s >= 0.50f && s <= 2.00f)
            {
                g_launcherBaseScale = s;
                setAllElementScales(s);
            }
        }

        if (const char *envOp = std::getenv("WOTM_HUD_OPACITY"))
        {
            float o = std::atof(envOp);
            if (o >= 0.2f && o <= 1.0f) g_hud.opacity = o;
        }

        std::ifstream file(getHudConfigPath());
        if (!file.is_open()) return;

        bool hasFileLauncherScale = false;
        float fileLauncherScale = g_launcherBaseScale;
        std::string line;
        while (std::getline(file, line))
        {
            if (line.empty() || line[0] == '#' || line[0] == ';') continue;
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            float v = std::atof(line.substr(eq + 1).c_str());

            if (k == "launcherScale") { hasFileLauncherScale = true; fileLauncherScale = std::clamp(v, 0.50f, 2.00f); }
            else if (k == "opacity") g_hud.opacity = std::clamp(v, 0.20f, 1.00f);
            // Scales
            else if (k == "stickScale") g_hud.stickScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "dpadScale") g_hud.dpadScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "attackScale") g_hud.attackScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "grabScale") g_hud.grabScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "heavyScale") g_hud.heavyScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "jumpScale") g_hud.jumpScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "ulti1Scale") g_hud.ulti1Scale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "ulti2Scale") g_hud.ulti2Scale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "lockScale") g_hud.lockScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "shieldScale") g_hud.shieldScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "dodgeLScale") g_hud.dodgeLScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "dodgeRScale") g_hud.dodgeRScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "tauntScale") g_hud.tauntScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "pauseScale") g_hud.pauseScale = std::clamp(v, 0.50f, 2.00f);
            else if (k == "menuBtnScale") g_hud.menuBtnScale = std::clamp(v, 0.65f, 1.80f);
            else if (k == "hideBtnScale") g_hud.hideBtnScale = std::clamp(v, 0.65f, 1.80f);
            else if (k == "editBtnScale") g_hud.editBtnScale = std::clamp(v, 0.65f, 1.80f);
            // Offsets
            else if (k == "stickDx") g_hud.stickDx = v;
            else if (k == "stickDy") g_hud.stickDy = v;
            else if (k == "dpadDx") g_hud.dpadDx = v;
            else if (k == "dpadDy") g_hud.dpadDy = v;
            else if (k == "attackDx") g_hud.attackDx = v;
            else if (k == "attackDy") g_hud.attackDy = v;
            else if (k == "grabDx") g_hud.grabDx = v;
            else if (k == "grabDy") g_hud.grabDy = v;
            else if (k == "heavyDx") g_hud.heavyDx = v;
            else if (k == "heavyDy") g_hud.heavyDy = v;
            else if (k == "jumpDx") g_hud.jumpDx = v;
            else if (k == "jumpDy") g_hud.jumpDy = v;
            else if (k == "ulti1Dx") g_hud.ulti1Dx = v;
            else if (k == "ulti1Dy") g_hud.ulti1Dy = v;
            else if (k == "ulti2Dx") g_hud.ulti2Dx = v;
            else if (k == "ulti2Dy") g_hud.ulti2Dy = v;
            else if (k == "lockDx") g_hud.lockDx = v;
            else if (k == "lockDy") g_hud.lockDy = v;
            else if (k == "shieldDx") g_hud.shieldDx = v;
            else if (k == "shieldDy") g_hud.shieldDy = v;
            else if (k == "dodgeLDx") g_hud.dodgeLDx = v;
            else if (k == "dodgeLDy") g_hud.dodgeLDy = v;
            else if (k == "dodgeRDx") g_hud.dodgeRDx = v;
            else if (k == "dodgeRDy") g_hud.dodgeRDy = v;
            else if (k == "tauntDx") g_hud.tauntDx = v;
            else if (k == "tauntDy") g_hud.tauntDy = v;
            else if (k == "pauseDx") g_hud.pauseDx = v;
            else if (k == "pauseDy") g_hud.pauseDy = v;
            else if (k == "menuBtnDx") g_hud.menuBtnDx = v;
            else if (k == "menuBtnDy") g_hud.menuBtnDy = v;
            else if (k == "hideBtnDx") g_hud.hideBtnDx = v;
            else if (k == "hideBtnDy") g_hud.hideBtnDy = v;
            else if (k == "editBtnDx") g_hud.editBtnDx = v;
            else if (k == "editBtnDy") g_hud.editBtnDy = v;
            // Legacy fallbacks
            else if (k == "actionDx") { g_hud.attackDx = v; g_hud.grabDx = v; g_hud.heavyDx = v; g_hud.jumpDx = v; }
            else if (k == "actionDy") { g_hud.attackDy = v; g_hud.grabDy = v; g_hud.heavyDy = v; g_hud.jumpDy = v; }
        }

        // Only scale proportionally if the Launcher HUD scale setting explicitly changed since the layout was last saved.
        if (hasFileLauncherScale && std::fabs(g_launcherBaseScale - fileLauncherScale) > 0.01f && fileLauncherScale > 0.1f)
        {
            const float ratio = g_launcherBaseScale / fileLauncherScale;
            for (int id = 0; id < ELEM_TOP_MENU; ++id)
            {
                float *p = elemScalePtr(id);
                *p = std::clamp(*p * ratio, 0.50f, 2.00f);
            }
            saveHudLayout();
        }
    }

    void saveHudLayout()
    {
        std::ofstream file(getHudConfigPath());
        if (!file.is_open()) return;

        file << "# War of the Monsters - Custom Touch HUD Configuration\n";
        file << "launcherScale=" << g_launcherBaseScale << "\n";
        file << "opacity=" << g_hud.opacity << "\n";
        // Scales
        file << "stickScale=" << g_hud.stickScale << "\n";
        file << "dpadScale=" << g_hud.dpadScale << "\n";
        file << "attackScale=" << g_hud.attackScale << "\n";
        file << "grabScale=" << g_hud.grabScale << "\n";
        file << "heavyScale=" << g_hud.heavyScale << "\n";
        file << "jumpScale=" << g_hud.jumpScale << "\n";
        file << "ulti1Scale=" << g_hud.ulti1Scale << "\n";
        file << "ulti2Scale=" << g_hud.ulti2Scale << "\n";
        file << "lockScale=" << g_hud.lockScale << "\n";
        file << "shieldScale=" << g_hud.shieldScale << "\n";
        file << "dodgeLScale=" << g_hud.dodgeLScale << "\n";
        file << "dodgeRScale=" << g_hud.dodgeRScale << "\n";
        file << "tauntScale=" << g_hud.tauntScale << "\n";
        file << "pauseScale=" << g_hud.pauseScale << "\n";
        file << "menuBtnScale=" << g_hud.menuBtnScale << "\n";
        file << "hideBtnScale=" << g_hud.hideBtnScale << "\n";
        file << "editBtnScale=" << g_hud.editBtnScale << "\n";
        // Offsets
        file << "stickDx=" << g_hud.stickDx << "\n";
        file << "stickDy=" << g_hud.stickDy << "\n";
        file << "dpadDx=" << g_hud.dpadDx << "\n";
        file << "dpadDy=" << g_hud.dpadDy << "\n";
        file << "attackDx=" << g_hud.attackDx << "\n";
        file << "attackDy=" << g_hud.attackDy << "\n";
        file << "grabDx=" << g_hud.grabDx << "\n";
        file << "grabDy=" << g_hud.grabDy << "\n";
        file << "heavyDx=" << g_hud.heavyDx << "\n";
        file << "heavyDy=" << g_hud.heavyDy << "\n";
        file << "jumpDx=" << g_hud.jumpDx << "\n";
        file << "jumpDy=" << g_hud.jumpDy << "\n";
        file << "ulti1Dx=" << g_hud.ulti1Dx << "\n";
        file << "ulti1Dy=" << g_hud.ulti1Dy << "\n";
        file << "ulti2Dx=" << g_hud.ulti2Dx << "\n";
        file << "ulti2Dy=" << g_hud.ulti2Dy << "\n";
        file << "lockDx=" << g_hud.lockDx << "\n";
        file << "lockDy=" << g_hud.lockDy << "\n";
        file << "shieldDx=" << g_hud.shieldDx << "\n";
        file << "shieldDy=" << g_hud.shieldDy << "\n";
        file << "dodgeLDx=" << g_hud.dodgeLDx << "\n";
        file << "dodgeLDy=" << g_hud.dodgeLDy << "\n";
        file << "dodgeRDx=" << g_hud.dodgeRDx << "\n";
        file << "dodgeRDy=" << g_hud.dodgeRDy << "\n";
        file << "tauntDx=" << g_hud.tauntDx << "\n";
        file << "tauntDy=" << g_hud.tauntDy << "\n";
        file << "pauseDx=" << g_hud.pauseDx << "\n";
        file << "pauseDy=" << g_hud.pauseDy << "\n";
        file << "menuBtnDx=" << g_hud.menuBtnDx << "\n";
        file << "menuBtnDy=" << g_hud.menuBtnDy << "\n";
        file << "hideBtnDx=" << g_hud.hideBtnDx << "\n";
        file << "hideBtnDy=" << g_hud.hideBtnDy << "\n";
        file << "editBtnDx=" << g_hud.editBtnDx << "\n";
        file << "editBtnDy=" << g_hud.editBtnDy << "\n";
    }

    void resetHudLayout()
    {
        g_hud = HudLayout{};
    }

    enum class Icon { Claw, Smash, Grab, Jump, Star, Roar, Shield, Target, Taunt, Pause, DodgeL, DodgeR };

    struct HudStrings
    {
        const char *hide, *show, *edit, *save, *doneBtn, *launcher, *exitConfirm, *exitHint, *move;
        const char *attack, *grab, *heavy, *jump, *ulti1, *ulti2;
        const char *lock, *shield, *dodgeL, *dodgeR, *taunt, *pause;
        const char *resetElem, *sizeMinusFmt, *sizePlus, *opacFmt, *editingFmt, *editHint;
    };

    const HudStrings &hudStrings()
    {
        static const HudStrings kEs = {"OCULTAR", "MOSTRAR", "AJUSTAR", "EDITAR", "LISTO", "MENU", "SALIR?",
                                       "Toca SALIR? o Atras otra vez para volver al Launcher", "MOVER",
                                       "ATACAR",  "AGARRAR",   "FUERTE",      "SALTAR",  "ULTI 1",   "ULTI 2",
                                       "FIJAR",   "ESCUDO",    "ESQ I",       "ESQ D",   "BURLA",    "PAUSA",
                                       "RESET ELEM", "- TAM (%.0f%%)", "+ TAM", "OPAC: %.0f%%",
                                       "EDITANDO: %s | TAMANO: %.0f%% (Toca otro para cambiar)",
                                       "Toca cualquier boton (incluidos MENU/OCULTAR/AJUSTAR) para mover o escalar; pulsa [LISTO] al terminar."};
        static const HudStrings kEn = {"HIDE",    "SHOW",    "EDIT",    "EDIT",   "DONE",  "MENU", "EXIT?",
                                       "Tap EXIT? or Back again to return to Launcher", "MOVE",
                                       "ATTACK",  "GRAB",      "HEAVY",       "JUMP",    "ULTI 1",   "ULTI 2",
                                       "LOCK",    "BLOCK",     "DODGE L",     "DODGE R", "TAUNT",    "PAUSE",
                                       "RESET BTN", "- SIZE (%.0f%%)", "+ SIZE", "OPAC: %.0f%%",
                                       "EDITING: %s | SIZE: %.0f%% (Tap another to switch)",
                                       "Tap any button (including MENU/HIDE/EDIT) to move or resize; tap [DONE] when finished."};
        static const HudStrings kPt = {"OCULTAR", "MOSTRAR", "AJUSTAR", "EDITAR", "PRONTO", "MENU", "SAIR?",
                                       "Toque SAIR? ou Voltar novamente para ir ao Launcher", "MOVER",
                                       "ATACAR",  "AGARRAR",   "FORTE",       "PULAR",   "ULTI 1",   "ULTI 2",
                                       "TRAVAR",  "DEFESA",    "ESQ E",       "ESQ D",   "PROVOC",   "PAUSA",
                                       "RESETAR", "- TAM (%.0f%%)", "+ TAM", "OPAC: %.0f%%",
                                       "EDITANDO: %s | TAMANHO: %.0f%% (Toque outro para trocar)",
                                       "Toque qualquer botao (incluindo MENU/OCULTAR/AJUSTAR) para mover ou escalar; toque [PRONTO]."};
        const int lang = hudLangCode();
        return lang == 1 ? kEn : (lang == 2 ? kPt : kEs);
    }

    struct ActionBtn
    {
        int elemId;
        float cx, cy, r, scale;
        uint16_t mask;
        const char *psSymbol; // e.g. "[ ]", "O", "/\\", "X"
        const char *label;    // Primary action name
        const char *sub;      // Secondary explanation
        Color accent;
        Icon icon;
        bool ulti;
        bool pressed = false;
    };

    inline Color withA(Color c, int a)
    {
        int finalA = static_cast<int>(a * g_hud.opacity);
        return Color{c.r, c.g, c.b, static_cast<unsigned char>(std::clamp(finalA, 0, 255))};
    }

    // DrawTriangle wants counter-clockwise order on screen; accept any order
    void tri(Vector2 a, Vector2 b, Vector2 c, Color col)
    {
        const float cross = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (cross > 0.0f)
            std::swap(b, c);
        DrawTriangle(a, b, c, col);
    }

    void drawIcon(Icon ic, float x, float y, float s, Color col)
    {
        const float t = std::max(2.0f, s * 0.16f);
        switch (ic)
        {
        case Icon::Claw:   // Bold gauntlet punch burst + impact rays (ATACAR - unmistakable strike icon)
            DrawRectangleRounded(Rectangle{x - s * 0.56f, y - s * 0.24f, s * 0.52f, s * 0.48f}, 0.35f, 4, col);
            DrawCircleV(Vector2{x + s * 0.14f, y}, s * 0.34f, col);
            tri(Vector2{x + s * 0.34f, y - s * 0.44f}, Vector2{x + s * 0.78f, y - s * 0.24f}, Vector2{x + s * 0.36f, y - s * 0.12f}, col);
            tri(Vector2{x + s * 0.44f, y - s * 0.12f}, Vector2{x + s * 0.88f, y}, Vector2{x + s * 0.44f, y + s * 0.12f}, col);
            tri(Vector2{x + s * 0.34f, y + s * 0.44f}, Vector2{x + s * 0.36f, y + s * 0.12f}, Vector2{x + s * 0.78f, y + s * 0.24f}, col);
            break;
        case Icon::Smash:   // Heavy twin-hammer downward slam + ground shockwaves (FUERTE - unmistakable heavy smash)
            DrawRectangleRounded(Rectangle{x - s * 0.58f, y - s * 0.58f, s * 1.16f, s * 0.44f}, 0.28f, 4, col);
            DrawRectangleRec(Rectangle{x - s * 0.14f, y - s * 0.18f, s * 0.28f, s * 0.56f}, col);
            DrawLineEx(Vector2{x - s * 0.74f, y + s * 0.52f}, Vector2{x + s * 0.74f, y + s * 0.52f}, t * 1.1f, col);
            tri(Vector2{x - s * 0.55f, y + s * 0.52f}, Vector2{x - s * 0.72f, y + s * 0.22f}, Vector2{x - s * 0.34f, y + s * 0.38f}, col);
            tri(Vector2{x + s * 0.55f, y + s * 0.52f}, Vector2{x + s * 0.34f, y + s * 0.38f}, Vector2{x + s * 0.72f, y + s * 0.22f}, col);
            break;
        case Icon::Grab:   // Twin monster grasping jaws/pincers closing around a lifted block (AGARRAR)
            DrawRing(Vector2{x - s * 0.20f, y}, s * 0.46f, s * 0.46f + t * 1.15f, 105.0f, 255.0f, 16, col);
            DrawRing(Vector2{x + s * 0.20f, y}, s * 0.46f, s * 0.46f + t * 1.15f, -75.0f, 75.0f, 16, col);
            tri(Vector2{x - s * 0.36f, y - s * 0.48f}, Vector2{x - s * 0.12f, y - s * 0.32f}, Vector2{x - s * 0.28f, y - s * 0.18f}, col);
            tri(Vector2{x + s * 0.36f, y - s * 0.48f}, Vector2{x + s * 0.28f, y - s * 0.18f}, Vector2{x + s * 0.12f, y - s * 0.32f}, col);
            tri(Vector2{x - s * 0.36f, y + s * 0.48f}, Vector2{x - s * 0.28f, y + s * 0.18f}, Vector2{x - s * 0.12f, y + s * 0.32f}, col);
            tri(Vector2{x + s * 0.36f, y + s * 0.48f}, Vector2{x + s * 0.12f, y + s * 0.32f}, Vector2{x + s * 0.28f, y + s * 0.18f}, col);
            DrawCircleV(Vector2{x, y}, s * 0.18f, col);
            break;
        case Icon::Jump:   // Soaring upward leap arrow from ground launch bar (SALTAR - unmistakable jump)
            tri(Vector2{x, y - s * 0.66f}, Vector2{x - s * 0.56f, y - s * 0.04f}, Vector2{x + s * 0.56f, y - s * 0.04f}, col);
            DrawRectangleRec(Rectangle{x - s * 0.18f, y - s * 0.06f, s * 0.36f, s * 0.44f}, col);
            DrawLineEx(Vector2{x - s * 0.62f, y + s * 0.56f}, Vector2{x + s * 0.62f, y + s * 0.56f}, t * 1.05f, col);
            break;
        case Icon::Star:   // 8-point shockwave star (Special Attack 1)
            for (int i = 0; i < 8; ++i)
            {
                const float a0 = i * 0.785398f - 1.5708f;
                const float r1 = (i % 2) ? s * 0.45f : s * 0.75f;
                const Vector2 tip{x + std::cos(a0) * r1, y + std::sin(a0) * r1};
                const Vector2 l{x + std::cos(a0 - 0.30f) * s * 0.22f, y + std::sin(a0 - 0.30f) * s * 0.22f};
                const Vector2 r{x + std::cos(a0 + 0.30f) * s * 0.22f, y + std::sin(a0 + 0.30f) * s * 0.22f};
                tri(tip, l, r, col);
            }
            DrawCircleV(Vector2{x, y}, s * 0.24f, col);
            break;
        case Icon::Roar:   // sonic scream / beam waves (Special Attack 2 / Roar)
            tri(Vector2{x - s * 0.70f, y - s * 0.30f}, Vector2{x - s * 0.70f, y + s * 0.30f}, Vector2{x - s * 0.15f, y}, col);
            DrawRing(Vector2{x - s * 0.55f, y}, s * 0.55f, s * 0.55f + t, -45.0f, 45.0f, 12, col);
            DrawRing(Vector2{x - s * 0.55f, y}, s * 0.90f, s * 0.90f + t, -40.0f, 40.0f, 12, col);
            DrawRing(Vector2{x - s * 0.55f, y}, s * 1.25f, s * 1.25f + t, -35.0f, 35.0f, 12, col);
            break;
        case Icon::Shield: // defensive shield barrier
            DrawRectangleRec(Rectangle{x - s * 0.50f, y - s * 0.55f, s * 1.0f, s * 0.55f}, col);
            tri(Vector2{x - s * 0.50f, y - s * 0.01f}, Vector2{x + s * 0.50f, y - s * 0.01f}, Vector2{x, y + s * 0.70f}, col);
            break;
        case Icon::Target: // lock-on reticle
            DrawRing(Vector2{x, y}, s * 0.42f, s * 0.42f + t, 0.0f, 360.0f, 24, col);
            DrawLineEx(Vector2{x - s * 0.75f, y}, Vector2{x - s * 0.18f, y}, t, col);
            DrawLineEx(Vector2{x + s * 0.18f, y}, Vector2{x + s * 0.75f, y}, t, col);
            DrawLineEx(Vector2{x, y - s * 0.75f}, Vector2{x, y - s * 0.18f}, t, col);
            DrawLineEx(Vector2{x, y + s * 0.18f}, Vector2{x, y + s * 0.75f}, t, col);
            DrawCircleV(Vector2{x, y}, t * 0.8f, col);
            break;
        case Icon::Taunt:   // speech bubble with exclamation
            DrawRing(Vector2{x, y - s * 0.08f}, s * 0.48f, s * 0.48f + t * 0.8f, 0.0f, 360.0f, 20, col);
            tri(Vector2{x - s * 0.30f, y + s * 0.30f}, Vector2{x - s * 0.02f, y + s * 0.38f}, Vector2{x - s * 0.45f, y + s * 0.70f}, col);
            DrawRectangleRec(Rectangle{x - t * 0.5f, y - s * 0.36f, t, s * 0.34f}, col);
            DrawCircleV(Vector2{x, y + s * 0.14f}, t * 0.6f, col);
            break;
        case Icon::Pause:
            DrawRectangleRec(Rectangle{x - s * 0.36f, y - s * 0.42f, s * 0.24f, s * 0.84f}, col);
            DrawRectangleRec(Rectangle{x + s * 0.12f, y - s * 0.42f, s * 0.24f, s * 0.84f}, col);
            break;
        case Icon::DodgeL:
        case Icon::DodgeR:
        {
            const float d = (ic == Icon::DodgeL) ? -1.0f : 1.0f;
            for (int i = 0; i < 2; ++i)
            {
                const float xx = x + d * (s * 0.35f - i * s * 0.45f);
                DrawLineEx(Vector2{xx - d * s * 0.30f, y - s * 0.42f}, Vector2{xx, y}, t, col);
                DrawLineEx(Vector2{xx, y}, Vector2{xx - d * s * 0.30f, y + s * 0.42f}, t, col);
            }
            break;
        }
        }
    }

    void drawLabel(const char *txt, float cx, float y, int fs, Color col)
    {
        const int w = MeasureText(txt, fs);
        DrawText(txt, static_cast<int>(cx - w * 0.5f) + 1, static_cast<int>(y) + 1, fs, withA(Color{0, 0, 0, 200}, 200));
        DrawText(txt, static_cast<int>(cx - w * 0.5f), static_cast<int>(y), fs, withA(col, 255));
    }

    void drawActionButton(const ActionBtn &b, float scale, float pulseUlti, float pulseEdit)
    {
        const Vector2 c{b.cx, b.cy};
        const float r = b.pressed ? b.r * 0.94f : b.r;

        if (b.ulti)
        {
            // Tactile dual-bevel hexagonal super badge with calm outer aura
            DrawPoly(c, 6, r + 4.5f * scale, 30.0f, withA(Color{0, 0, 0, 128}, 128));
            DrawPolyLinesEx(c, 6, r * 1.11f, 30.0f, std::max(1.5f, 2.2f * scale),
                            withA(b.accent, b.pressed ? 175 : int(45 + 45 * pulseUlti)));
            DrawPoly(c, 6, r, 30.0f, b.pressed ? withA(b.accent, 232) : withA(Color{13, 15, 22, 208}, 208));
            DrawPoly(c, 6, r * 0.88f, 30.0f, b.pressed ? withA(b.accent, 240) : withA(b.accent, 26));
            DrawPolyLinesEx(c, 6, r, 30.0f, std::max(2.2f, 3.6f * scale), withA(b.accent, b.pressed ? 255 : 238));
            DrawPolyLinesEx(c, 6, r * 0.83f, 30.0f, std::max(1.0f, 1.4f * scale),
                            withA(Color{255, 255, 255, 65}, b.pressed ? 125 : 52));
        }
        else
        {
            // Drop shadow + ambient press halo + brushed dark obsidian dome with subtle accent glow
            DrawCircleV(Vector2{c.x, c.y + 3.0f * scale}, r + 2.5f * scale, withA(Color{0, 0, 0, 125}, 125));
            DrawCircleV(c, b.pressed ? r * 1.16f : r * 1.07f, withA(b.accent, b.pressed ? 120 : 32));
            DrawCircleV(c, r, b.pressed ? withA(b.accent, 222) : withA(Color{13, 15, 22, 206}, 206));
            if (!b.pressed)
                DrawCircleV(c, r * 0.84f, withA(b.accent, 20));
            DrawCircleSector(Vector2{c.x, c.y - r * 0.06f}, r * 0.86f, 208.0f, 332.0f, 12,
                             withA(Color{255, 255, 255, 42}, b.pressed ? 68 : 34));
            // Recessed inner bezel ring + outer chamfered colored metal rim
            DrawRing(c, r * 0.84f, r * 0.865f, 0.0f, 360.0f, 20, withA(Color{255, 255, 255, 55}, b.pressed ? 120 : 48));
            DrawRing(c, r - std::max(2.4f, 3.8f * scale), r, 0.0f, 360.0f, 24, withA(b.accent, b.pressed ? 255 : 236));
        }

        // 1. Crisp PS2 Symbol at top of button (>= 10px native bitmap legibility)
        if (b.psSymbol && b.psSymbol[0])
        {
            const int symFs = std::max(10, static_cast<int>(r * 0.24f));
            drawLabel(b.psSymbol, b.cx, b.cy - r * 0.69f, symFs, b.pressed ? WHITE : withA(b.accent, 252));
        }

        // 2. Centered Custom Monster Icon
        const bool hasSub = (b.sub && b.sub[0] && r >= 46.0f);
        const float iconY = b.cy - (hasSub ? 0.11f : 0.07f) * r;
        drawIcon(b.icon, b.cx, iconY, r * 0.39f, b.pressed ? WHITE : withA(b.accent, 252));

        // 3. Crisp Primary Action Label below icon (>= 10px guaranteed)
        if (b.label && b.label[0])
        {
            const int fs = std::max(10, static_cast<int>(r * (hasSub ? 0.25f : 0.27f)));
            drawLabel(b.label, b.cx, b.cy + r * (hasSub ? 0.29f : 0.33f), fs, Color{252, 248, 240, 255});
        }

        // 4. Optional Sub-label only when button is spacious enough for >= 10px
        if (hasSub)
        {
            drawLabel(b.sub, b.cx, b.cy + r * 0.58f, 10, b.pressed ? Color{255, 240, 210, 245} : withA(b.accent, 225));
        }

        // 5. If in edit mode and selected, draw a glowing neon selector
        if (g_editMode && b.elemId == g_selectedElement)
        {
            DrawRing(c, r + 4.0f, r + 8.5f + 3.0f * pulseEdit, 0.0f, 360.0f, 24, Color{80, 255, 140, 235});
        }
    }

    void drawPill(const Rectangle &rc, const char *txt, const char *sym, Icon ic, Color accent, bool pressed, float scale, bool selectedInEdit)
    {
        (void)sym;
        const Rectangle shRc{rc.x, rc.y + 2.5f * scale, rc.width, rc.height};
        DrawRectangleRounded(shRc, 0.5f, 8, withA(Color{0, 0, 0, 120}, 120));
        DrawRectangleRounded(rc, 0.5f, 8, pressed ? withA(accent, 224) : withA(Color{13, 15, 22, 206}, 206));
        if (!pressed)
            DrawRectangleRounded(rc, 0.5f, 8, withA(accent, 18));
        const Rectangle inRc{rc.x + 2.0f * scale, rc.y + 2.0f * scale, std::max(4.0f, rc.width - 4.0f * scale), std::max(4.0f, rc.height - 4.0f * scale)};
        DrawRectangleRoundedLinesEx(inRc, 0.5f, 8, 1.0f, withA(Color{255, 255, 255, 45}, pressed ? 105 : 38));
        DrawRectangleRoundedLinesEx(rc, 0.5f, 8, std::max(1.6f, 2.4f * scale), withA(accent, pressed ? 255 : 235));

        const float is = rc.height * 0.25f;
        const int fs = std::max(10, static_cast<int>(rc.height * 0.38f));
        const int tw = MeasureText(txt, fs);
        const float total = is * 2.1f + 6.0f * scale + tw;
        const float x0 = rc.x + (rc.width - total) * 0.5f;
        drawIcon(ic, x0 + is, rc.y + rc.height * 0.5f, is, pressed ? WHITE : accent);
        DrawText(txt, static_cast<int>(x0 + is * 2.1f + 6.0f * scale) + 1, static_cast<int>(rc.y + (rc.height - fs) * 0.5f) + 1, fs,
                 withA(Color{0, 0, 0, 210}, 210));
        DrawText(txt, static_cast<int>(x0 + is * 2.1f + 6.0f * scale), static_cast<int>(rc.y + (rc.height - fs) * 0.5f), fs,
                 withA(Color{252, 248, 240, 255}, 255));

        if (g_editMode && selectedInEdit)
        {
            DrawRectangleRoundedLinesEx(Rectangle{rc.x - 3.0f, rc.y - 3.0f, rc.width + 6.0f, rc.height + 6.0f}, 0.5f, 8, 3.0f, Color{80, 255, 140, 235});
        }
    }
}

// Non-destructive poll of the current touch state (bits [0..15] = active-low buttons, [16..23] = lx, [24..31] = ly).
// Any newly pressed tap bits in g_touchPendingTapMask are latched per-button for 35 ms (~2 frames at 60 Hz) so that
// guest scePadRead (including dual-poll screens) and native menu polling (wotm_pad.inc, wotm_mainmenu.inc,
// wotm_padsel.inc) all see the tap race-free without stealing it from one another.
uint32_t ps2AndroidPeekTouchState()
{
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(g_touchLatchMutex);
    if (g_touchPendingTapMask != 0u)
    {
        const auto until = now + std::chrono::milliseconds(35);
        for (int bit = 0; bit < 16; ++bit)
        {
            if (g_touchPendingTapMask & (1u << bit))
                g_touchTapUntil[bit] = until;
        }
        g_touchPendingTapMask = 0u;
    }
    uint16_t latched = 0u;
    for (int bit = 0; bit < 16; ++bit)
    {
        if (now < g_touchTapUntil[bit])
            latched |= static_cast<uint16_t>(1u << bit);
    }
    const uint16_t touchLow = static_cast<uint16_t>((g_touchStatePacked & 0xFFFFu) & ~latched);
    return (g_touchStatePacked & 0xFFFF0000u) | touchLow;
}

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *)
{
    if (vm)
    {
        std::lock_guard<std::mutex> lk(g_jniMutex);
        g_androidJvm = vm;
    }
    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT void JNICALL
Java_com_ps2x_runner_GameActivity_nativeRegisterActivity(JNIEnv *env, jobject thiz)
{
    if (!env || !thiz)
        return;
    JavaVM *jvm = nullptr;
    if (env->GetJavaVM(&jvm) != JNI_OK || !jvm)
        return;
    jobject globalRef = env->NewGlobalRef(thiz);
    std::lock_guard<std::mutex> lk(g_jniMutex);
    if (g_gameActivityRef)
        env->DeleteGlobalRef(g_gameActivityRef);
    g_androidJvm = jvm;
    g_gameActivityRef = globalRef;
}

bool ps2AndroidIsPaused()
{
    return g_androidGamePaused.load(std::memory_order_acquire);
}

uint32_t ps2AndroidLiveSettingsSeq()
{
    return g_liveSettingsSeq.load(std::memory_order_acquire);
}

void ps2AndroidSetPauseCallback(void (*cb)(bool))
{
    g_pauseCallback.store(cb, std::memory_order_release);
}

void ps2AndroidClearTouchPad();

extern "C" JNIEXPORT void JNICALL
Java_com_ps2x_runner_GameActivity_nativeSetPaused(JNIEnv *, jobject, jboolean paused)
{
    const bool p = (paused != JNI_FALSE);
    g_androidGamePaused.store(p, std::memory_order_release);
    if (p)
        ps2AndroidClearTouchPad();
    if (auto cb = g_pauseCallback.load(std::memory_order_acquire))
        cb(p);
}

extern "C" JNIEXPORT void JNICALL
Java_com_ps2x_runner_GameActivity_nativeApplyLiveSettings(JNIEnv *, jobject)
{
    if (const char *envShow = std::getenv("WOTM_HUD_SHOW"))
        g_showTouchOverlay = (envShow[0] != '0');
    if (const char *envOp = std::getenv("WOTM_HUD_OPACITY"))
    {
        const float o = static_cast<float>(std::atof(envOp));
        if (o >= 0.2f && o <= 1.0f)
            g_hud.opacity = o;
    }
    if (const char *envScale = std::getenv("WOTM_HUD_SCALE"))
    {
        const float s = static_cast<float>(std::atof(envScale));
        if (s >= 0.50f && s <= 2.00f && std::fabs(s - g_launcherBaseScale) > 0.01f && g_launcherBaseScale > 0.1f)
        {
            const float ratio = s / g_launcherBaseScale;
            g_launcherBaseScale = s;
            for (int id = 0; id < ELEM_TOP_MENU; ++id)
            {
                float *p = elemScalePtr(id);
                *p = std::clamp(*p * ratio, 0.50f, 2.00f);
            }
            saveHudLayout();
        }
    }
    g_liveSettingsSeq.fetch_add(1u, std::memory_order_release);
}

void ps2AndroidApplyTouchPad(uint16_t &btns, uint8_t *data)
{
    const uint32_t packed = ps2AndroidPeekTouchState();
    const uint16_t touch = static_cast<uint16_t>(packed & 0xFFFFu);
    btns &= touch;

    // Matches War_of_the_Monsters_recomp/src/common/input.cpp (bytes 8..19):
    // Right, Left, Up, Down, Triangle, Circle, Cross, Square, L1, R1, L2, R2
    static const uint16_t kPressMask[12] = {PAD_RIGHT, PAD_LEFT, PAD_UP,     PAD_DOWN, PAD_TRIANGLE, PAD_CIRCLE,
                                            PAD_CROSS, PAD_SQUARE, PAD_L1,   PAD_R1,   PAD_L2,       PAD_R2};
    for (int i = 0; i < 12; ++i)
        if (!(touch & kPressMask[i]))
            data[8 + i] = 0xFF;

    const uint8_t lx = static_cast<uint8_t>((packed >> 16) & 0xFFu);
    const uint8_t ly = static_cast<uint8_t>((packed >> 24) & 0xFFu);
    if (std::abs(int(lx) - 0x80) > std::abs(int(data[6]) - 0x80))
        data[6] = lx;
    if (std::abs(int(ly) - 0x80) > std::abs(int(data[7]) - 0x80))
        data[7] = ly;

    uint16_t rstick = 0x8080u;
    {
        std::lock_guard<std::mutex> lock(g_touchLatchMutex);
        rstick = g_touchRightStickPacked;
    }
    const uint8_t rx = static_cast<uint8_t>(rstick & 0xFFu);
    const uint8_t ry = static_cast<uint8_t>((rstick >> 8) & 0xFFu);
    if (std::abs(int(rx) - 0x80) > std::abs(int(data[4]) - 0x80))
        data[4] = rx;
    if (std::abs(int(ry) - 0x80) > std::abs(int(data[5]) - 0x80))
        data[5] = ry;
}

// Merge touch state into the PS2 pad report for port 0 (when port 0 owns the touch/keyboard device).
void ps2AndroidReadTouchPad(uint16_t &btns, uint8_t *data)
{
    if (g_ps2PadPlayerOfPort && g_ps2PadPlayerOfPort(0) != 0)
        return;
    if (g_ps2PadDeviceMap && !(g_ps2PadDeviceMap(0) & PS2_PAD_DEV_KEYBOARD))
        return;
    ps2AndroidApplyTouchPad(btns, data);
}

void ps2AndroidClearTouchPad()
{
    g_touchOwners.clear();
    g_prevTouchActiveMask = 0u;
    std::lock_guard<std::mutex> lock(g_touchLatchMutex);
    g_touchPendingTapMask = 0u;
    for (auto &t : g_touchTapUntil)
        t = std::chrono::steady_clock::time_point{};
    g_touchStatePacked = 0x8080FFFFu;
    g_touchRightStickPacked = 0x8080u;
}

// Main touch overlay function with INDIVIDUAL control scaling, distinct PS2 symbol mapping, and persistent saving
void ps2AndroidDrawTouchOverlay(bool lockToggle)
{
    loadHudLayout();

    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    if (sw <= 0.0f || sh <= 0.0f)
        return;

    const float baseScale = std::min(sw / 1280.0f, sh / 720.0f);
    const int touchCount = GetTouchPointCount();

    // Prune released touch IDs
    g_touchOwners.erase(
        std::remove_if(g_touchOwners.begin(), g_touchOwners.end(),
                       [&](const TouchOwner &o) { return findTouchIndexById(o.id, touchCount) < 0; }),
        g_touchOwners.end());
    if (g_dragTouchId >= 0 && findTouchIndexById(g_dragTouchId, touchCount) < 0)
    {
        g_dragTouchId = -1;
        g_draggedElement = -1;
    }

    // Independently movable & scalable Top Buttons: [MENU] | [OCULTAR/MOSTRAR] | [AJUSTAR]
    const float topBaseW = 92.0f * baseScale;
    const float topBaseH = 30.0f * baseScale;
    const float topGap = 8.0f * baseScale;
    const float topTotalW = topBaseW * 3.0f + topGap * 2.0f;
    const float topStartX = sw * 0.5f - topTotalW * 0.5f;
    const float topY = 8.0f * baseScale;

    auto makeTopRect = [&](int idx, float elemScale, float dx, float dy) -> Rectangle {
        const float cx = topStartX + idx * (topBaseW + topGap) + topBaseW * 0.5f + dx;
        const float cy = topY + topBaseH * 0.5f + dy;
        const float w = topBaseW * elemScale;
        const float h = topBaseH * elemScale;
        return Rectangle{cx - w * 0.5f, cy - h * 0.5f, w, h};
    };
    const Rectangle launcherRect = makeTopRect(0, g_hud.menuBtnScale, g_hud.menuBtnDx, g_hud.menuBtnDy);
    const Rectangle toggleRect = makeTopRect(1, g_hud.hideBtnScale, g_hud.hideBtnDx, g_hud.hideBtnDy);
    const Rectangle editRect = makeTopRect(2, g_hud.editBtnScale, g_hud.editBtnDx, g_hud.editBtnDy);

    bool launcherHit = false;
    bool toggleHit = false;
    bool editHit = false;
    if (!g_editMode)
    {
        for (int t = 0; t < touchCount; ++t)
        {
            const int tid = GetTouchPointId(t);
            const Vector2 p = GetTouchPosition(t);
            TouchOwner *ow = findTouchOwner(tid);
            if (CheckCollisionPointRec(p, launcherRect))
            {
                if (!ow)
                {
                    g_touchOwners.push_back({tid, OWN_TOP_UI, -7, p});
                    launcherHit = true;
                }
                else if (ow->kind == OWN_TOP_UI && ow->sub == -7)
                {
                    ow->lastPos = p;
                    launcherHit = true;
                }
            }
            else if (CheckCollisionPointRec(p, toggleRect))
            {
                if (!ow)
                {
                    g_touchOwners.push_back({tid, OWN_TOP_UI, -1, p});
                    toggleHit = true;
                }
                else if (ow->kind == OWN_TOP_UI && ow->sub == -1)
                {
                    ow->lastPos = p;
                    toggleHit = true;
                }
            }
            else if (CheckCollisionPointRec(p, editRect))
            {
                if (!ow)
                {
                    g_touchOwners.push_back({tid, OWN_TOP_UI, -2, p});
                    editHit = true;
                }
                else if (ow->kind == OWN_TOP_UI && ow->sub == -2)
                {
                    ow->lastPos = p;
                    editHit = true;
                }
            }
        }
    }
    const double nowTime = GetTime();
    const bool backPressed = IsKeyPressed(KEY_BACK);
    if (!g_editMode && ((launcherHit && !g_prevLauncherDown) || backPressed))
    {
        if (nowTime <= g_launcherConfirmUntil)
        {
            g_launcherConfirmUntil = 0.0;
            requestReturnToLauncher();
        }
        else
        {
            g_launcherConfirmUntil = nowTime + 2.8;
        }
    }
    else if (g_editMode && backPressed)
    {
        g_editMode = false;
        g_dragTouchId = -1;
        g_draggedElement = -1;
        saveHudLayout();
    }
    g_prevLauncherDown = launcherHit;
    const bool launcherConfirmActive = (!g_editMode && nowTime <= g_launcherConfirmUntil);

    if (!g_editMode && toggleHit && !g_prevToggleDown)
    {
        g_showTouchOverlay = !g_showTouchOverlay;
    }
    g_prevToggleDown = toggleHit;

    if (!g_editMode && editHit && !g_prevEditToggleDown)
    {
        g_editMode = true;
        g_showTouchOverlay = true;
        g_dragTouchId = -1;
        g_draggedElement = -1;
    }
    g_prevEditToggleDown = editHit;

    // Draw independent top buttons (always visible even when touch controls are hidden so player can always return to Launcher/Settings)
    const HudStrings &hs = hudStrings();
    {
        const Color gold{212, 163, 89, 255};
        auto drawTopBtn = [&](const Rectangle &rc, float sc, const char *label, Color bg, Color border, Color txtCol, bool selInEdit) {
            const int fs = std::max(9, static_cast<int>(11.0f * baseScale * sc));
            DrawRectangleRounded(Rectangle{rc.x, rc.y + 2.0f * baseScale, rc.width, rc.height}, 0.5f, 8, withA(Color{0, 0, 0, 125}, 125));
            DrawRectangleRounded(rc, 0.5f, 8, bg);
            DrawRectangleRoundedLinesEx(rc, 0.5f, 8, std::max(1.1f, 1.4f * baseScale), border);
            drawLabel(label, rc.x + rc.width * 0.5f, rc.y + (rc.height - fs) * 0.5f, fs, txtCol);
            if (g_editMode && selInEdit)
            {
                DrawRectangleRoundedLinesEx(Rectangle{rc.x - 3.0f, rc.y - 3.0f, rc.width + 6.0f, rc.height + 6.0f},
                                            0.5f, 8, 2.8f, Color{80, 255, 140, 240});
            }
        };

        const Color launchBg = launcherConfirmActive ? withA(Color{198, 46, 36, 235}, 235) : withA(Color{14, 17, 25, 212}, 212);
        const Color launchBorder = launcherConfirmActive ? Color{255, 135, 95, 255} : withA(Color{225, 130, 75, 225}, 225);
        drawTopBtn(launcherRect, g_hud.menuBtnScale, launcherConfirmActive ? hs.exitConfirm : hs.launcher,
                   launchBg, launchBorder, launcherConfirmActive ? WHITE : Color{255, 215, 175, 245}, g_selectedElement == ELEM_TOP_MENU);

        drawTopBtn(toggleRect, g_hud.hideBtnScale, g_showTouchOverlay ? hs.hide : hs.show,
                   withA(Color{14, 17, 25, 212}, 212), withA(gold, 210), Color{245, 232, 205, 245}, g_selectedElement == ELEM_TOP_HIDE);

        const Color editBorder = g_editMode ? Color{80, 220, 120, 255} : withA(gold, 215);
        drawTopBtn(editRect, g_hud.editBtnScale, hs.edit,
                   withA(Color{14, 17, 25, 212}, 212), editBorder,
                   g_editMode ? Color{100, 255, 150, 255} : Color{245, 232, 205, 245}, g_selectedElement == ELEM_TOP_EDIT);

        if (launcherConfirmActive)
        {
            const int hfs = std::max(10, static_cast<int>(11.5f * baseScale));
            const int htw = MeasureText(hs.exitHint, hfs);
            const Rectangle hintRc{sw * 0.5f - (htw + 24.0f * baseScale) * 0.5f,
                                   launcherRect.y + launcherRect.height + 6.0f * baseScale,
                                   htw + 24.0f * baseScale, static_cast<float>(hfs + 10)};
            DrawRectangleRounded(hintRc, 0.45f, 8, Color{150, 28, 22, 225});
            DrawRectangleRoundedLinesEx(hintRc, 0.45f, 8, 1.2f, Color{255, 165, 120, 230});
            drawLabel(hs.exitHint, sw * 0.5f, hintRc.y + 5.0f, hfs, WHITE);
        }
    }

    if (!g_showTouchOverlay)
    {
        g_touchOwners.erase(
            std::remove_if(g_touchOwners.begin(), g_touchOwners.end(),
                           [](const TouchOwner &o) { return o.kind != OWN_TOP_UI; }),
            g_touchOwners.end());
        g_prevTouchActiveMask = 0u;
        {
            std::lock_guard<std::mutex> lock(g_touchLatchMutex);
            g_touchPendingTapMask = 0u;
            for (auto &t : g_touchTapUntil)
                t = std::chrono::steady_clock::time_point{};
            g_touchStatePacked = 0x8080FFFFu;
            g_touchRightStickPacked = 0x8080u;
        }
        return;
    }

    // ---------------- Calculate control positions taking user INDIVIDUAL custom offsets and scales into account
    // 1. D-Pad (clear above MOVER with wide vertical clearance)
    const float dpadScale = baseScale * g_hud.dpadScale;
    const float dpadCx = 158.0f * baseScale + g_hud.dpadDx;
    const float dpadCy = (sh - 442.0f * baseScale) + g_hud.dpadDy;
    const float dpadStep = 50.0f * dpadScale;
    const float dpadHalf = 24.0f * dpadScale;

    // 2. Analog Movement Stick
    const float stickR = 96.0f * baseScale * g_hud.stickScale;
    const float stickCx = 180.0f * baseScale + g_hud.stickDx;
    const float stickCy = (sh - 178.0f * baseScale) + g_hud.stickDy;

    // 3. Action Cluster Center (generous inter-button clearance at all scales)
    const float actionBaseCx = sw - 216.0f * baseScale;
    const float actionBaseCy = sh - 208.0f * baseScale;
    const float faceDist = 112.0f * baseScale;

    // Individual Face Buttons
    const float atkR = 50.0f * baseScale * g_hud.attackScale;
    const float atkX = actionBaseCx - faceDist + g_hud.attackDx;
    const float atkY = actionBaseCy + g_hud.attackDy;

    const float grbR = 50.0f * baseScale * g_hud.grabScale;
    const float grbX = actionBaseCx + faceDist + g_hud.grabDx;
    const float grbY = actionBaseCy + g_hud.grabDy;

    const float hvyR = 50.0f * baseScale * g_hud.heavyScale;
    const float hvyX = actionBaseCx + g_hud.heavyDx;
    const float hvyY = actionBaseCy - faceDist + g_hud.heavyDy;

    const float jmpR = 50.0f * baseScale * g_hud.jumpScale;
    const float jmpX = actionBaseCx + g_hud.jumpDx;
    const float jmpY = actionBaseCy + faceDist + g_hud.jumpDy;

    // Super Abilities (Ultis): twin crown badges above Heavy/Grab, clear of center dialogs
    const float ulti1R = 44.0f * baseScale * g_hud.ulti1Scale;
    const float ulti1X = (sw - 256.0f * baseScale) + g_hud.ulti1Dx;
    const float ulti1Y = (sh - 438.0f * baseScale) + g_hud.ulti1Dy;

    const float ulti2R = 44.0f * baseScale * g_hud.ulti2Scale;
    const float ulti2X = (sw - 144.0f * baseScale) + g_hud.ulti2Dx;
    const float ulti2Y = (sh - 434.0f * baseScale) + g_hud.ulti2Dy;

    // Shoulders
    const uint16_t lockMask = lockToggle ? PAD_R1 : uint16_t(PAD_L1 | PAD_R1);
    const uint16_t blockMask = lockToggle ? PAD_L1 : PAD_R2;
    const uint16_t dodgeLMask = lockToggle ? PAD_L2 : PAD_L1;
    const uint16_t dodgeRMask = lockToggle ? PAD_R2 : PAD_R1;

    const float lockR = 44.0f * baseScale * g_hud.lockScale;
    const float lockX = 86.0f * baseScale + g_hud.lockDx;
    const float lockY = 98.0f * baseScale + g_hud.lockDy;

    const float shieldR = 44.0f * baseScale * g_hud.shieldScale;
    const float shieldX = (sw - 86.0f * baseScale) + g_hud.shieldDx;
    const float shieldY = 98.0f * baseScale + g_hud.shieldDy;

    const float dodgeLR = 36.0f * baseScale * g_hud.dodgeLScale;
    const float dodgeLX = 192.0f * baseScale + g_hud.dodgeLDx;
    const float dodgeLY = 98.0f * baseScale + g_hud.dodgeLDy;

    const float dodgeRR = 36.0f * baseScale * g_hud.dodgeRScale;
    const float dodgeRX = (sw - 192.0f * baseScale) + g_hud.dodgeRDx;
    const float dodgeRY = 98.0f * baseScale + g_hud.dodgeRDy;

    // System Buttons (flanking top dock at default, independently movable in Edit Mode)
    const float tauntW = 114.0f * baseScale * g_hud.tauntScale;
    const float tauntH = 34.0f * baseScale * g_hud.tauntScale;
    const float tauntX = (topStartX - 10.0f * baseScale - tauntW) + g_hud.tauntDx;
    const float tauntY = 8.0f * baseScale + g_hud.tauntDy;
    const Rectangle tauntRc{tauntX, tauntY, tauntW, tauntH};

    const float pauseW = 114.0f * baseScale * g_hud.pauseScale;
    const float pauseH = 34.0f * baseScale * g_hud.pauseScale;
    const float pauseX = (topStartX + topTotalW + 10.0f * baseScale) + g_hud.pauseDx;
    const float pauseY = 8.0f * baseScale + g_hud.pauseDy;
    const Rectangle pauseRc{pauseX, pauseY, pauseW, pauseH};

    // Build the list of circular action buttons on stack (zero heap alloc per frame)
    ActionBtn buttons[10] = {
        // Square: Light Attack / Punch / Ranged shot
        {ELEM_ATTACK, atkX, atkY, atkR, baseScale * g_hud.attackScale, PAD_SQUARE, "[ ]", hs.attack, nullptr, Color{255, 146, 48, 255}, Icon::Claw, false},
        // Circle: Grab / Pick up / Throw / Climb
        {ELEM_GRAB, grbX, grbY, grbR, baseScale * g_hud.grabScale, PAD_CIRCLE, "(O)", hs.grab, nullptr, Color{65, 222, 118, 255}, Icon::Grab, false},
        // Triangle: Heavy Attack / Meteor Smash / Back in menus
        {ELEM_HEAVY, hvyX, hvyY, hvyR, baseScale * g_hud.heavyScale, PAD_TRIANGLE, "(/\\)", hs.heavy, nullptr, Color{245, 68, 56, 255}, Icon::Smash, false},
        // Cross: Jump / Fly / Confirm in menus
        {ELEM_JUMP, jmpX, jmpY, jmpR, baseScale * g_hud.jumpScale, PAD_CROSS, "(X)", hs.jump, nullptr, Color{72, 168, 255, 255}, Icon::Jump, false},

        // Super Abilities
        {ELEM_ULTI1, ulti1X, ulti1Y, ulti1R, baseScale * g_hud.ulti1Scale, uint16_t(PAD_SQUARE | PAD_CROSS), "[ ]+X", hs.ulti1, nullptr, Color{255, 212, 58, 255}, Icon::Star, true},
        {ELEM_ULTI2, ulti2X, ulti2Y, ulti2R, baseScale * g_hud.ulti2Scale, uint16_t(PAD_TRIANGLE | PAD_CIRCLE), "/\\+O", hs.ulti2, nullptr, Color{202, 102, 255, 255}, Icon::Roar, true},

        // Shoulders
        {ELEM_LOCK, lockX, lockY, lockR, baseScale * g_hud.lockScale, lockMask, lockToggle ? "R1" : "L1+R1", hs.lock, nullptr, Color{255, 108, 68, 255}, Icon::Target, false},
        {ELEM_SHIELD, shieldX, shieldY, shieldR, baseScale * g_hud.shieldScale, blockMask, lockToggle ? "L1" : "R2", hs.shield, nullptr, Color{84, 218, 248, 255}, Icon::Shield, false},
        {ELEM_DODGEL, dodgeLX, dodgeLY, dodgeLR, baseScale * g_hud.dodgeLScale, dodgeLMask, lockToggle ? "L2" : "L1", hs.dodgeL, nullptr, Color{218, 214, 208, 255}, Icon::DodgeL, false},
        {ELEM_DODGER, dodgeRX, dodgeRY, dodgeRR, baseScale * g_hud.dodgeRScale, dodgeRMask, lockToggle ? "R2" : "R1", hs.dodgeR, nullptr, Color{218, 214, 208, 255}, Icon::DodgeR, false},
    };

    // ---------------- HUD EDIT MODE LOGIC & CONTROLS ----------------
    if (g_editMode)
    {
        // Dark translucent edit curtain
        DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), Color{0, 0, 0, 130});

        g_touchOwners.erase(
            std::remove_if(g_touchOwners.begin(), g_touchOwners.end(),
                           [](const TouchOwner &o) { return o.kind != OWN_TOP_UI; }),
            g_touchOwners.end());

        // Top edit toolbar (5 pills: RESET ELEM | -TAM | +TAM | OPAC | [✓ LISTO])
        const float tbY = 48.0f * baseScale;
        const float bw = 104.0f * baseScale;
        const float bh = 38.0f * baseScale;
        const float gap = 8.0f * baseScale;
        const float totalW = bw * 5.0f + gap * 4.0f;
        const float startX = sw * 0.5f - totalW * 0.5f;

        const Rectangle resetRc{startX, tbY, bw, bh};
        const Rectangle scaleMinusRc{startX + (bw + gap), tbY, bw, bh};
        const Rectangle scalePlusRc{startX + (bw + gap) * 2.0f, tbY, bw, bh};
        const Rectangle opacRc{startX + (bw + gap) * 3.0f, tbY, bw, bh};
        const Rectangle doneRc{startX + (bw + gap) * 4.0f, tbY, bw, bh};

        bool hitReset = false;
        bool hitScaleM = false;
        bool hitScaleP = false;
        bool hitOpac = false;
        bool hitDone = false;
        for (int t = 0; t < touchCount; ++t)
        {
            const int tid = GetTouchPointId(t);
            if (tid == g_dragTouchId)
                continue;
            const Vector2 p = GetTouchPosition(t);
            TouchOwner *ow = findTouchOwner(tid);
            if (ow && ow->kind == OWN_TOP_UI)
            {
                if (ow->sub == -3 && CheckCollisionPointRec(p, resetRc)) hitReset = true;
                else if (ow->sub == -4 && CheckCollisionPointRec(p, scaleMinusRc)) hitScaleM = true;
                else if (ow->sub == -5 && CheckCollisionPointRec(p, scalePlusRc)) hitScaleP = true;
                else if (ow->sub == -6 && CheckCollisionPointRec(p, opacRc)) hitOpac = true;
                else if (ow->sub == -8 && CheckCollisionPointRec(p, doneRc)) hitDone = true;
                continue;
            }
            if (!ow)
            {
                if (CheckCollisionPointRec(p, resetRc))
                {
                    g_touchOwners.push_back({tid, OWN_TOP_UI, -3, p});
                    hitReset = true;
                }
                else if (CheckCollisionPointRec(p, scaleMinusRc))
                {
                    g_touchOwners.push_back({tid, OWN_TOP_UI, -4, p});
                    hitScaleM = true;
                }
                else if (CheckCollisionPointRec(p, scalePlusRc))
                {
                    g_touchOwners.push_back({tid, OWN_TOP_UI, -5, p});
                    hitScaleP = true;
                }
                else if (CheckCollisionPointRec(p, opacRc))
                {
                    g_touchOwners.push_back({tid, OWN_TOP_UI, -6, p});
                    hitOpac = true;
                }
                else if (CheckCollisionPointRec(p, doneRc))
                {
                    g_touchOwners.push_back({tid, OWN_TOP_UI, -8, p});
                    hitDone = true;
                }
            }
        }

        static bool prevHitM = false, prevHitP = false, prevHitO = false, prevReset = false, prevDone = false;
        static double holdStartM = 0.0, lastRepM = 0.0;
        static double holdStartP = 0.0, lastRepP = 0.0;
        const double nowSec = GetTime();

        if (hitReset && !prevReset) elemReset(g_selectedElement);
        if (hitScaleM)
        {
            bool doStep = false;
            if (!prevHitM)
            {
                doStep = true;
                holdStartM = nowSec;
                lastRepM = nowSec;
            }
            else if ((nowSec - holdStartM) >= 0.32 && (nowSec - lastRepM) >= 0.07)
            {
                doStep = true;
                lastRepM = nowSec;
            }
            if (doStep)
            {
                float *s = elemScalePtr(g_selectedElement);
                const float minS = (g_selectedElement >= ELEM_TOP_MENU) ? 0.65f : 0.50f;
                *s = std::max(minS, *s - 0.05f);
            }
        }
        if (hitScaleP)
        {
            bool doStep = false;
            if (!prevHitP)
            {
                doStep = true;
                holdStartP = nowSec;
                lastRepP = nowSec;
            }
            else if ((nowSec - holdStartP) >= 0.32 && (nowSec - lastRepP) >= 0.07)
            {
                doStep = true;
                lastRepP = nowSec;
            }
            if (doStep)
            {
                float *s = elemScalePtr(g_selectedElement);
                const float maxS = (g_selectedElement >= ELEM_TOP_MENU) ? 1.80f : 2.00f;
                *s = std::min(maxS, *s + 0.05f);
            }
        }
        if (hitOpac && !prevHitO)
        {
            g_hud.opacity += 0.15f;
            if (g_hud.opacity > 1.01f) g_hud.opacity = 0.40f;
        }
        if (hitDone && !prevDone)
        {
            g_editMode = false;
            g_dragTouchId = -1;
            g_draggedElement = -1;
            saveHudLayout();
        }
        prevReset = hitReset; prevHitM = hitScaleM; prevHitP = hitScaleP; prevHitO = hitOpac; prevDone = hitDone;

        const int efs = std::max(9, static_cast<int>(12 * baseScale));
        auto drawToolBtn = [&](Rectangle rc, const char *txt, Color fill, Color col, bool pr) {
            DrawRectangleRounded(rc, 0.4f, 6, pr ? Color{230, 80, 60, 230} : fill);
            DrawRectangleRoundedLinesEx(rc, 0.4f, 6, std::max(1.0f, 1.5f * baseScale), col);
            drawLabel(txt, rc.x + rc.width * 0.5f, rc.y + (rc.height - efs) * 0.5f, efs, WHITE);
        };

        drawToolBtn(resetRc, hs.resetElem, Color{42, 24, 24, 215}, Color{235, 80, 70, 255}, hitReset);
        char szBuf[32];
        std::snprintf(szBuf, sizeof(szBuf), hs.sizeMinusFmt, *elemScalePtr(g_selectedElement) * 100.0f);
        drawToolBtn(scaleMinusRc, szBuf, Color{32, 26, 22, 215}, Color{212, 163, 89, 255}, hitScaleM);
        drawToolBtn(scalePlusRc, hs.sizePlus, Color{32, 26, 22, 215}, Color{212, 163, 89, 255}, hitScaleP);
        char opBuf[32];
        std::snprintf(opBuf, sizeof(opBuf), hs.opacFmt, g_hud.opacity * 100.0f);
        drawToolBtn(opacRc, opBuf, Color{24, 30, 38, 215}, Color{100, 200, 255, 255}, hitOpac);
        drawToolBtn(doneRc, hs.doneBtn, Color{22, 92, 46, 235}, Color{90, 255, 145, 255}, hitDone);

        // Selected element banner below toolbar
        char selBanner[144];
        std::snprintf(selBanner, sizeof(selBanner), hs.editingFmt,
                      elemName(g_selectedElement), *elemScalePtr(g_selectedElement) * 100.0f);
        const int sfs = std::max(10, static_cast<int>(14 * baseScale));
        drawLabel(selBanner, sw * 0.5f, tbY + bh + 10.0f * baseScale, sfs, Color{100, 255, 160, 255});

        // Instructions
        const int ifs = std::max(9, static_cast<int>(12 * baseScale));
        drawLabel(hs.editHint, sw * 0.5f, sh - 28.0f * baseScale, ifs, Color{255, 225, 120, 250});

        // Bounding targets for selection & dragging (including independent Top Buttons)
        const float pad = 6.0f * baseScale;
        const Rectangle tauntHitRc{tauntRc.x - pad, tauntRc.y - pad, tauntRc.width + 2.0f * pad, tauntRc.height + 2.0f * pad};
        const Rectangle pauseHitRc{pauseRc.x - pad, pauseRc.y - pad, pauseRc.width + 2.0f * pad, pauseRc.height + 2.0f * pad};
        const Rectangle menuHitRc{launcherRect.x - pad, launcherRect.y - pad, launcherRect.width + 2.0f * pad, launcherRect.height + 2.0f * pad};
        const Rectangle hideHitRc{toggleRect.x - pad, toggleRect.y - pad, toggleRect.width + 2.0f * pad, toggleRect.height + 2.0f * pad};
        const Rectangle editHitRc{editRect.x - pad, editRect.y - pad, editRect.width + 2.0f * pad, editRect.height + 2.0f * pad};
        struct HitTarget
        {
            int id;
            float x, y, r;
            bool isRect = false;
            Rectangle rc{};
        };
        std::vector<HitTarget> targets = {
            {ELEM_STICK, stickCx, stickCy, stickR * 1.05f, false, {}},
            {ELEM_DPAD, dpadCx, dpadCy, dpadStep * 1.5f, false, {}},
            {ELEM_TAUNT, tauntRc.x + tauntRc.width * 0.5f, tauntRc.y + tauntRc.height * 0.5f, 0.0f, true, tauntHitRc},
            {ELEM_PAUSE, pauseRc.x + pauseRc.width * 0.5f, pauseRc.y + pauseRc.height * 0.5f, 0.0f, true, pauseHitRc},
            {ELEM_TOP_MENU, launcherRect.x + launcherRect.width * 0.5f, launcherRect.y + launcherRect.height * 0.5f, 0.0f, true, menuHitRc},
            {ELEM_TOP_HIDE, toggleRect.x + toggleRect.width * 0.5f, toggleRect.y + toggleRect.height * 0.5f, 0.0f, true, hideHitRc},
            {ELEM_TOP_EDIT, editRect.x + editRect.width * 0.5f, editRect.y + editRect.height * 0.5f, 0.0f, true, editHitRc},
        };
        for (const auto &b : buttons)
            targets.push_back({b.elemId, b.cx, b.cy, b.r * 1.10f, false, {}});

        if (g_dragTouchId >= 0)
        {
            const int idx = findTouchIndexById(g_dragTouchId, touchCount);
            if (idx >= 0 && g_draggedElement >= 0)
            {
                const Vector2 p = GetTouchPosition(idx);
                const float ddx = p.x - g_dragStartTouch.x;
                const float ddy = p.y - g_dragStartTouch.y;
                g_dragStartTouch = p;
                elemAddDelta(g_draggedElement, ddx, ddy);
            }
            else
            {
                g_dragTouchId = -1;
                g_draggedElement = -1;
            }
        }
        else if (touchCount > 0)
        {
            for (int t = 0; t < touchCount; ++t)
            {
                const int tid = GetTouchPointId(t);
                if (findTouchOwner(tid) != nullptr)
                    continue;
                const Vector2 p = GetTouchPosition(t);
                if (CheckCollisionPointRec(p, resetRc) || CheckCollisionPointRec(p, scaleMinusRc) ||
                    CheckCollisionPointRec(p, scalePlusRc) || CheckCollisionPointRec(p, opacRc) || CheckCollisionPointRec(p, doneRc))
                {
                    continue;
                }
                int bestTgt = -1;
                float bestScore = 1e30f;
                for (const auto &tgt : targets)
                {
                    if (tgt.isRect)
                    {
                        if (CheckCollisionPointRec(p, tgt.rc))
                        {
                            const float norm = std::max(
                                std::abs(p.x - tgt.x) / std::max(1.0f, tgt.rc.width * 0.5f),
                                std::abs(p.y - tgt.y) / std::max(1.0f, tgt.rc.height * 0.5f));
                            if (norm < bestScore)
                            {
                                bestScore = norm;
                                bestTgt = tgt.id;
                            }
                        }
                    }
                    else
                    {
                        const float dx = p.x - tgt.x, dy = p.y - tgt.y;
                        const float dist = std::sqrt(dx * dx + dy * dy);
                        const float norm = (tgt.r > 1.0f) ? (dist / tgt.r) : dist;
                        if (dist <= tgt.r && norm < bestScore)
                        {
                            bestScore = norm;
                            bestTgt = tgt.id;
                        }
                    }
                }
                if (bestTgt >= 0)
                {
                    g_dragTouchId = tid;
                    g_selectedElement = bestTgt;
                    g_draggedElement = bestTgt;
                    g_dragStartTouch = p;
                    break;
                }
            }
        }

        // Draw bounding outlines around targets in edit mode
        for (const auto &tgt : targets)
        {
            const bool active = (tgt.id == g_selectedElement);
            const Color ringCol = active ? Color{80, 255, 140, 240} : Color{255, 200, 80, 100};
            if (tgt.isRect)
                DrawRectangleRoundedLinesEx(tgt.rc, 0.45f, 8, active ? 2.5f : 1.5f, ringCol);
            else
                DrawCircleLinesV(Vector2{tgt.x, tgt.y}, tgt.r, ringCol);
        }
    }

    // ---------------- D-Pad (exact non-inflated arms)
    struct Dir { float dx, dy; uint16_t mask; float rot; Rectangle hit; };
    const Dir dirs[4] = {
        {0, -1, PAD_UP, 0.0f, Rectangle{dpadCx - dpadHalf, dpadCy - dpadStep - dpadHalf, dpadHalf * 2, dpadHalf * 2}},
        {0, 1, PAD_DOWN, 180.0f, Rectangle{dpadCx - dpadHalf, dpadCy + dpadStep - dpadHalf, dpadHalf * 2, dpadHalf * 2}},
        {-1, 0, PAD_LEFT, 270.0f, Rectangle{dpadCx - dpadStep - dpadHalf, dpadCy - dpadHalf, dpadHalf * 2, dpadHalf * 2}},
        {1, 0, PAD_RIGHT, 90.0f, Rectangle{dpadCx + dpadStep - dpadHalf, dpadCy - dpadHalf, dpadHalf * 2, dpadHalf * 2}}
    };

    uint16_t activeMask = 0u;
    float knobX = stickCx, knobY = stickCy;
    uint8_t lxByte = 0x80u, lyByte = 0x80u;
    uint8_t rxByte = 0x80u, ryByte = 0x80u;
    bool stickActive = false;
    bool cameraDragActive = false;
    float camDragDx = 0.0f, camDragDy = 0.0f;
    bool tauntPr = false;
    bool pausePr = false;

    auto applyDpadTouch = [&](Vector2 p) {
        bool anyDir = false;
        for (const Dir &d : dirs)
        {
            if (CheckCollisionPointRec(p, d.hit))
            {
                activeMask |= d.mask;
                anyDir = true;
            }
        }
        if (!anyDir)
        {
            const float dx = p.x - dpadCx;
            const float dy = p.y - dpadCy;
            const float dist = std::hypot(dx, dy);
            if (dist > dpadHalf * 0.45f && dist <= dpadStep + dpadHalf * 1.15f)
            {
                if (std::fabs(dx) >= std::fabs(dy))
                    activeMask |= (dx < 0.0f ? PAD_LEFT : PAD_RIGHT);
                else
                    activeMask |= (dy < 0.0f ? PAD_UP : PAD_DOWN);
            }
        }
    };

    auto applyStickTouch = [&](Vector2 p) {
        const float dx = p.x - stickCx, dy = p.y - stickCy;
        const float dist = std::sqrt(dx * dx + dy * dy);
        const float clamped = std::min(dist, stickR);
        const float nx = (dist > 1.0f) ? (dx / dist) * (clamped / stickR) : 0.0f;
        const float ny = (dist > 1.0f) ? (dy / dist) * (clamped / stickR) : 0.0f;
        knobX = stickCx + nx * stickR;
        knobY = stickCy + ny * stickR;
        lxByte = static_cast<uint8_t>(std::clamp(int(128.0f + nx * 127.0f), 0, 255));
        lyByte = static_cast<uint8_t>(std::clamp(int(128.0f + ny * 127.0f), 0, 255));
        stickActive = true;
    };

    if (!g_editMode && touchCount > 0)
    {
        // Integrity check for already-owned touches:
        // - If Android reuses a pointerId within the same frame (UP+DOWN jump), erase stale owner so Pass 2 binds the new tap.
        // - If a finger smoothly slides off a discrete button edge, release its action without misfiring into another control.
        const float dpadOuterBound = dpadStep + dpadHalf + 26.0f * dpadScale;
        for (auto it = g_touchOwners.begin(); it != g_touchOwners.end();)
        {
            const int idx = findTouchIndexById(it->id, touchCount);
            if (idx < 0)
            {
                it = g_touchOwners.erase(it);
                continue;
            }
            const Vector2 p = GetTouchPosition(idx);
            const float deltaX = p.x - it->lastPos.x;
            const float deltaY = p.y - it->lastPos.y;
            const float jumpDist = std::hypot(deltaX, deltaY);
            it->lastPos = p;
            bool eraseOwner = false;

            if (it->kind == OWN_TOP_UI)
            {
                const Rectangle &topRc = (it->sub == -7) ? launcherRect : ((it->sub == -1) ? toggleRect : editRect);
                const Rectangle padRc{topRc.x - 6.0f * baseScale, topRc.y - 6.0f * baseScale,
                                      topRc.width + 12.0f * baseScale, topRc.height + 12.0f * baseScale};
                if (!CheckCollisionPointRec(p, padRc))
                {
                    if (jumpDist > 52.0f * baseScale)
                        eraseOwner = true;
                    else
                        it->kind = OWN_NONE, it->sub = -1;
                }
            }
            else if (it->kind == OWN_CAMERA)
            {
                if (!touchCamEnabled())
                {
                    eraseOwner = true;
                }
                else
                {
                    if (!it->dragEngaged && std::hypot(p.x - it->startPos.x, p.y - it->startPos.y) >= 5.0f * baseScale)
                        it->dragEngaged = true;
                    cameraDragActive = true;
                    if (it->dragEngaged && jumpDist < 240.0f * baseScale)
                    {
                        camDragDx += deltaX;
                        camDragDy += deltaY;
                    }
                }
            }
            else if (it->kind == OWN_STICK)
            {
                const float sd = std::hypot(p.x - stickCx, p.y - stickCy);
                if (jumpDist > std::max(stickR * 1.35f, 88.0f * baseScale) && sd > stickR * 1.08f)
                    eraseOwner = true;
            }
            else if (it->kind == OWN_DPAD)
            {
                const float dd = std::hypot(p.x - dpadCx, p.y - dpadCy);
                if (dd > dpadOuterBound)
                {
                    if (jumpDist > std::max(55.0f * baseScale, dpadOuterBound * 0.85f))
                        eraseOwner = true;
                    else
                        it->kind = OWN_NONE, it->sub = -1;
                }
            }
            else if (it->kind == OWN_BTN)
            {
                const ActionBtn *matched = nullptr;
                for (const ActionBtn &b : buttons)
                {
                    if (b.elemId == it->sub)
                    {
                        matched = &b;
                        break;
                    }
                }
                if (!matched)
                {
                    eraseOwner = true;
                }
                else if (std::hypot(p.x - matched->cx, p.y - matched->cy) > matched->r + 10.0f * matched->scale)
                {
                    if (jumpDist > 48.0f * baseScale)
                        eraseOwner = true;
                    else
                        it->kind = OWN_NONE, it->sub = -1;
                }
            }
            else if (it->kind == OWN_TAUNT || it->kind == OWN_PAUSE)
            {
                const Rectangle &rc = (it->kind == OWN_TAUNT) ? tauntRc : pauseRc;
                const float m = 8.0f * baseScale;
                const Rectangle tol{rc.x - m, rc.y - m, rc.width + 2.0f * m, rc.height + 2.0f * m};
                if (!CheckCollisionPointRec(p, tol))
                {
                    if (jumpDist > 48.0f * baseScale)
                        eraseOwner = true;
                    else
                        it->kind = OWN_NONE, it->sub = -1;
                }
            }
            it = eraseOwner ? g_touchOwners.erase(it) : std::next(it);
        }

        // Pass 1: apply verified owned touches strictly to their single bound control
        for (int t = 0; t < touchCount; ++t)
        {
            const int tid = GetTouchPointId(t);
            const TouchOwner *ow = findTouchOwner(tid);
            if (!ow)
                continue;
            const Vector2 p = GetTouchPosition(t);
            switch (ow->kind)
            {
            case OWN_STICK:
                applyStickTouch(p);
                break;
            case OWN_DPAD:
                applyDpadTouch(p);
                break;
            case OWN_BTN:
                for (ActionBtn &b : buttons)
                {
                    if (b.elemId == ow->sub)
                    {
                        b.pressed = true;
                        activeMask |= b.mask;
                        break;
                    }
                }
                break;
            case OWN_TAUNT:
                tauntPr = true;
                activeMask |= PAD_SELECT;
                break;
            case OWN_PAUSE:
                pausePr = true;
                activeMask |= PAD_START;
                break;
            default:
                break;
            }
        }

        // Pass 2: assign each free touch to the single exact visual control under the finger
        for (int t = 0; t < touchCount; ++t)
        {
            const int tid = GetTouchPointId(t);
            if (findTouchOwner(tid) != nullptr)
                continue;
            const Vector2 p = GetTouchPosition(t);
            if (CheckCollisionPointRec(p, launcherRect) || CheckCollisionPointRec(p, toggleRect) || CheckCollisionPointRec(p, editRect))
                continue;

            TouchOwnerKind bestKind = OWN_NONE;
            int bestSub = -1;
            float bestScore = 1e30f;

            // Analog stick candidate (exact visual socket radius)
            if (!stickActive)
            {
                const float dx = p.x - stickCx, dy = p.y - stickCy;
                const float dist = std::sqrt(dx * dx + dy * dy);
                if (dist <= stickR)
                {
                    const float score = (stickR > 1.0f) ? (dist / stickR) : dist;
                    if (score < bestScore)
                    {
                        bestScore = score;
                        bestKind = OWN_STICK;
                        bestSub = ELEM_STICK;
                    }
                }
            }

            // D-pad candidate (exact arm rects)
            {
                float minD = 1e30f;
                bool hitD = false;
                for (const Dir &d : dirs)
                {
                    if (CheckCollisionPointRec(p, d.hit))
                        hitD = true;
                    const float cx = dpadCx + d.dx * dpadStep;
                    const float cy = dpadCy + d.dy * dpadStep;
                    const float dd = std::hypot(p.x - cx, p.y - cy);
                    if (dd < minD)
                        minD = dd;
                }
                if (hitD)
                {
                    const float ref = std::max(1.0f, dpadHalf);
                    const float score = minD / ref;
                    if (score < bestScore)
                    {
                        bestScore = score;
                        bestKind = OWN_DPAD;
                        bestSub = ELEM_DPAD;
                    }
                }
            }

            // Circular action & shoulder buttons (exact visual circle)
            for (const ActionBtn &b : buttons)
            {
                const float dist = std::hypot(p.x - b.cx, p.y - b.cy);
                if (dist <= b.r)
                {
                    const float score = (b.r > 1.0f) ? (dist / b.r) : dist;
                    if (score < bestScore)
                    {
                        bestScore = score;
                        bestKind = OWN_BTN;
                        bestSub = b.elemId;
                    }
                }
            }

            // Taunt & Pause pills (exact pill rect)
            auto testPill = [&](const Rectangle &rc, TouchOwnerKind kind, int elemId) {
                if (CheckCollisionPointRec(p, rc))
                {
                    const float cx = rc.x + rc.width * 0.5f;
                    const float cy = rc.y + rc.height * 0.5f;
                    const float ref = std::max(1.0f, std::min(rc.width, rc.height) * 0.5f);
                    const float score = std::hypot(p.x - cx, p.y - cy) / ref;
                    if (score < bestScore)
                    {
                        bestScore = score;
                        bestKind = kind;
                        bestSub = elemId;
                    }
                }
            };
            testPill(tauntRc, OWN_TAUNT, ELEM_TAUNT);
            testPill(pauseRc, OWN_PAUSE, ELEM_PAUSE);

            if (bestKind != OWN_NONE)
            {
                g_touchOwners.push_back({tid, bestKind, bestSub, p});
                switch (bestKind)
                {
                case OWN_STICK:
                    applyStickTouch(p);
                    break;
                case OWN_DPAD:
                    applyDpadTouch(p);
                    break;
                case OWN_BTN:
                    for (ActionBtn &b : buttons)
                    {
                        if (b.elemId == bestSub)
                        {
                            b.pressed = true;
                            activeMask |= b.mask;
                            break;
                        }
                    }
                    break;
                case OWN_TAUNT:
                    tauntPr = true;
                    activeMask |= PAD_SELECT;
                    break;
                case OWN_PAUSE:
                    pausePr = true;
                    activeMask |= PAD_START;
                    break;
                default:
                    break;
                }
            }
            else if (!cameraDragActive && touchCamEnabled())
            {
                // Generous center-screen camera swipe zone (excludes controls & top buttons with safe buffer)
                const float minCamX = sw * 0.16f;
                const float maxCamX = sw * 0.84f;
                const float minCamY = 52.0f * baseScale;
                const float maxCamY = sh - 28.0f * baseScale;
                bool inSafeZone = (p.x >= minCamX && p.x <= maxCamX && p.y >= minCamY && p.y <= maxCamY);
                if (inSafeZone)
                {
                    const float buf = 18.0f * baseScale;
                    if (std::hypot(p.x - stickCx, p.y - stickCy) < stickR + buf ||
                        std::hypot(p.x - dpadCx, p.y - dpadCy) < dpadStep + dpadHalf + buf ||
                        CheckCollisionPointRec(p, launcherRect) || CheckCollisionPointRec(p, toggleRect) ||
                        CheckCollisionPointRec(p, editRect) || CheckCollisionPointRec(p, tauntRc) ||
                        CheckCollisionPointRec(p, pauseRc))
                        inSafeZone = false;
                    for (const ActionBtn &b : buttons)
                    {
                        if (std::hypot(p.x - b.cx, p.y - b.cy) < b.r + buf)
                        {
                            inSafeZone = false;
                            break;
                        }
                    }
                }
                if (inSafeZone)
                {
                    g_touchOwners.push_back({tid, OWN_CAMERA, -1, p, p, false});
                    cameraDragActive = true;
                }
            }
        }

        // Feed 1:1 resolution-independent touch deltas directly to Orbital Camera (no right-stick rate cap!)
        extern void wotmAndroidAddCameraDelta(float dx, float dy);
        if (cameraDragActive && (camDragDx != 0.0f || camDragDy != 0.0f))
        {
            const float invScale = 1.0f / std::max(0.45f, baseScale);
            const float sens = touchCamSens();
            wotmAndroidAddCameraDelta(camDragDx * invScale * sens, camDragDy * invScale * sens);
        }
    }

    const Color steel{210, 206, 200, 255};
    // Contoured D-Pad center housing hub + shadow
    DrawCircleV(Vector2{dpadCx, dpadCy + 2.0f * dpadScale}, dpadStep * 0.52f, withA(Color{0, 0, 0, 110}, 110));
    DrawCircleV(Vector2{dpadCx, dpadCy}, dpadStep * 0.48f, withA(Color{16, 18, 25, 185}, 185));
    DrawRing(Vector2{dpadCx, dpadCy}, dpadStep * 0.44f, dpadStep * 0.48f, 0.0f, 360.0f, 24, withA(steel, 95));
    for (const Dir &d : dirs)
    {
        const float x = dpadCx + d.dx * dpadStep, y = dpadCy + d.dy * dpadStep;
        const Rectangle shRc{x - dpadHalf, y - dpadHalf + 2.0f * dpadScale, dpadHalf * 2, dpadHalf * 2};
        const Rectangle rc{x - dpadHalf, y - dpadHalf, dpadHalf * 2, dpadHalf * 2};
        const bool pr = (activeMask & d.mask) != 0;
        DrawRectangleRounded(shRc, 0.36f, 6, withA(Color{0, 0, 0, 115}, 115));
        DrawRectangleRounded(rc, 0.36f, 6, pr ? withA(Color{235, 62, 48, 225}, 225) : withA(Color{16, 18, 25, 185}, 185));
        DrawRectangleRoundedLinesEx(rc, 0.36f, 6, std::max(1.5f, 2.0f * dpadScale), pr ? withA(Color{255, 195, 140, 240}, 240) : withA(steel, 175));
        const float a = d.rot * 0.0174533f;
        auto rotp = [&](float px, float py) { return Vector2{x + px * std::cos(a) - py * std::sin(a), y + px * std::sin(a) + py * std::cos(a)}; };
        tri(rotp(0, -dpadHalf * 0.52f), rotp(-dpadHalf * 0.50f, dpadHalf * 0.28f), rotp(dpadHalf * 0.50f, dpadHalf * 0.28f),
            pr ? WHITE : withA(steel, 235));
    }

    // ---------------- Monster Movement Stick (drawn after unified touch dispatch)
    {
        const Color gold{218, 168, 92, 255};
        // Socket shadow & deep concave chassis
        DrawCircleV(Vector2{stickCx, stickCy + 3.0f * baseScale}, stickR + 2.0f * baseScale, withA(Color{0, 0, 0, 115}, 115));
        DrawCircleV(Vector2{stickCx, stickCy}, stickR, withA(Color{14, 16, 22, 165}, 165));
        DrawRing(Vector2{stickCx, stickCy}, stickR * 0.58f, stickR * 0.60f, 0, 360, 24, withA(gold, 65));
        DrawRing(Vector2{stickCx, stickCy}, stickR * 0.90f, stickR * 0.92f, 0, 360, 24, withA(Color{255, 255, 255, 28}, 28));
        DrawRing(Vector2{stickCx, stickCy}, stickR - 3.2f * baseScale, stickR, 0, 360, 28, withA(gold, stickActive ? 230 : 185));
        for (int k = 0; k < 4; ++k)
        {
            const float a = k * 1.5708f;
            const Vector2 tip{stickCx + std::cos(a) * stickR * 0.92f, stickCy + std::sin(a) * stickR * 0.92f};
            const Vector2 l{stickCx + std::cos(a - 0.09f) * stickR * 0.80f, stickCy + std::sin(a - 0.09f) * stickR * 0.80f};
            const Vector2 r{stickCx + std::cos(a + 0.09f) * stickR * 0.80f, stickCy + std::sin(a + 0.09f) * stickR * 0.80f};
            tri(tip, l, r, withA(gold, stickActive ? 235 : 185));
        }
        if (stickActive)
        {
            DrawLineEx(Vector2{stickCx, stickCy}, Vector2{knobX, knobY}, 8.0f * baseScale, withA(Color{235, 64, 48, 85}, 85));
            DrawLineEx(Vector2{stickCx, stickCy}, Vector2{knobX, knobY}, 3.5f * baseScale, withA(Color{255, 160, 95, 185}, 185));
        }
        // Sculpted domed thumb cap
        const float kr = stickR * 0.42f;
        DrawCircleV(Vector2{knobX, knobY + 2.5f * baseScale}, kr + 1.5f * baseScale, withA(Color{0, 0, 0, 125}, 125));
        DrawCircleV(Vector2{knobX, knobY}, kr, stickActive ? withA(Color{232, 66, 50, 235}, 235) : withA(Color{185, 45, 38, 195}, 195));
        DrawCircleSector(Vector2{knobX, knobY - kr * 0.08f}, kr * 0.82f, 205.0f, 335.0f, 12, withA(Color{255, 255, 255, 65}, 65));
        DrawRing(Vector2{knobX, knobY}, kr * 0.52f, kr * 0.56f, 0, 360, 18, withA(Color{255, 210, 165, 95}, 95));
        DrawRing(Vector2{knobX, knobY}, kr - 3.0f * baseScale, kr, 0, 360, 24, withA(Color{255, 198, 130, 225}, 225));
        const int fs = std::max(10, static_cast<int>(12 * baseScale));
        drawLabel(hs.move, stickCx, stickCy + stickR + 5.0f * baseScale, fs, withA(gold, 235));
    }

    // Draw all circular action buttons with their individual scales (single GetTime() call per frame)
    const float hudTime = static_cast<float>(GetTime());
    const float pulseUlti = 0.5f + 0.5f * std::sin(hudTime * 3.6f);
    const float pulseEdit = g_editMode ? (0.5f + 0.5f * std::sin(hudTime * 6.0f)) : 0.0f;
    for (const ActionBtn &b : buttons)
    {
        drawActionButton(b, b.scale, pulseUlti, pulseEdit);
    }

    // ---------------- Taunt + Pause
    drawPill(tauntRc, hs.taunt, "SELECT", Icon::Taunt, Color{255, 120, 200, 255}, tauntPr,
             baseScale * g_hud.tauntScale, g_selectedElement == ELEM_TAUNT);
    drawPill(pauseRc, hs.pause, "START", Icon::Pause, Color{230, 57, 46, 255}, pausePr,
             baseScale * g_hud.pauseScale, g_selectedElement == ELEM_PAUSE);

    if (g_editMode)
    {
        g_prevTouchActiveMask = 0u;
        std::lock_guard<std::mutex> lock(g_touchLatchMutex);
        g_touchPendingTapMask = 0u;
        for (auto &t : g_touchTapUntil)
            t = std::chrono::steady_clock::time_point{};
        g_touchStatePacked = 0x8080FFFFu;
        g_touchRightStickPacked = 0x8080u;
        return;
    }

    const uint16_t newlyPressed = static_cast<uint16_t>(activeMask & ~g_prevTouchActiveMask);
    g_prevTouchActiveMask = activeMask;
    const uint32_t packedState =
        static_cast<uint32_t>(static_cast<uint16_t>(~activeMask)) |
        (static_cast<uint32_t>(lxByte) << 16) |
        (static_cast<uint32_t>(lyByte) << 24);
    const uint16_t packedRightStick =
        static_cast<uint16_t>(rxByte) | (static_cast<uint16_t>(ryByte) << 8);
    {
        std::lock_guard<std::mutex> lock(g_touchLatchMutex);
        if (newlyPressed != 0u)
            g_touchPendingTapMask |= newlyPressed;
        g_touchStatePacked = packedState;
        g_touchRightStickPacked = packedRightStick;
    }
}
#endif // __ANDROID__
