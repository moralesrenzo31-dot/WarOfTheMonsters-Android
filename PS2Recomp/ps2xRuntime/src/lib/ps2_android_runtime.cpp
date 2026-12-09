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
    bool g_ultiDrawerOpen = false;
    double g_ultiDrawerUntil = 0.0;

    enum TouchOwnerKind
    {
        OWN_NONE = 0,
        OWN_TOP_UI,
        OWN_STICK,
        OWN_DPAD,
        OWN_BTN,
        OWN_ULTI,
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
        float ultiScale = 1.0f;        // Unified ULTI: slide left = Special ([ ]+X), slide right = Roar (/\+O)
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
        float ultiDx = 0.0f, ultiDy = 0.0f;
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
        ELEM_ULTI,     // Unified radial ULTI selector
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
            case ELEM_ULTI: return "ULTI (< SPECIAL | ROAR >)";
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
            case ELEM_ULTI: return "ULTI (< ESPECIAL | RUGIDO >)";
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
        case ELEM_ULTI: return "ULTI (< ESPECIAL | RUGIDO >)";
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
        case ELEM_ULTI: return &g_hud.ultiScale;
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
        case ELEM_ULTI: g_hud.ultiDx += ddx; g_hud.ultiDy += ddy; break;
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
        case ELEM_ULTI: g_hud.ultiDx = g_hud.ultiDy = 0.0f; break;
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
            else if (k == "ultiScale") g_hud.ultiScale = std::clamp(v, 0.50f, 2.00f);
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
            else if (k == "ultiDx") g_hud.ultiDx = v;
            else if (k == "ultiDy") g_hud.ultiDy = v;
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
        file << "ultiScale=" << g_hud.ultiScale << "\n";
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
        file << "ultiDx=" << g_hud.ultiDx << "\n";
        file << "ultiDy=" << g_hud.ultiDy << "\n";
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

    // ================= "Atomic B-Movie" minimalist HUD kit =================
    // Every role has its own silhouette so nothing gets confused at a glance:
    //   face actions  -> charcoal discs, thin colored rim, one bold monster icon + PS shape chip
    //   ULTI          -> radioactive hexagon (trefoil); hold + slide < / > to pick Special or Roar
    //   shoulders     -> rounded "tabs" with an L1/R1 tag
    //   system        -> slim pills
    enum class Icon { Claw, Smash, Grab, Jump, Star, Roar, Shield, Target, Taunt, Pause, DodgeL, DodgeR, Atom };
    enum class PsSym { None, Square, Circle, Triangle, Cross };
    enum class BtnShape { Disc, Tab };

    const Color kHudInk{10, 12, 16, 255};      // charcoal body
    const Color kHudBone{238, 232, 218, 255};  // off-white text
    const Color kUltiAtom{178, 255, 64, 255};  // radioactive lime
    const Color kUltiSpecial{255, 204, 48, 255};
    const Color kUltiRoar{190, 108, 255, 255};

    struct HudStrings
    {
        const char *hide, *show, *edit, *save, *doneBtn, *launcher, *exitConfirm, *exitHint, *move;
        const char *attack, *grab, *heavy, *jump, *ulti, *ultiSpecial, *ultiRoar;
        const char *lock, *shield, *dodgeL, *dodgeR, *taunt, *pause;
        const char *resetElem, *sizeMinusFmt, *sizePlus, *opacFmt, *editingFmt, *editHint;
    };

    const HudStrings &hudStrings()
    {
        static const HudStrings kEs = {"OCULTAR", "MOSTRAR", "AJUSTAR", "EDITAR", "LISTO", "MENU", "SALIR?",
                                       "Toca SALIR? o Atras otra vez para volver al Launcher", "MOVER",
                                       "ATACAR",  "AGARRAR",   "FUERTE",      "SALTAR",  "ULTI", "ESPECIAL", "RUGIDO",
                                       "FIJAR",   "ESCUDO",    "ESQ I",       "ESQ D",   "BURLA",    "PAUSA",
                                       "RESET ELEM", "- TAM (%.0f%%)", "+ TAM", "OPAC: %.0f%%",
                                       "EDITANDO: %s | TAMANO: %.0f%% (Toca otro para cambiar)",
                                       "Toca cualquier boton (incluidos MENU/OCULTAR/AJUSTAR) para mover o escalar; pulsa [LISTO] al terminar."};
        static const HudStrings kEn = {"HIDE",    "SHOW",    "EDIT",    "EDIT",   "DONE",  "MENU", "EXIT?",
                                       "Tap EXIT? or Back again to return to Launcher", "MOVE",
                                       "ATTACK",  "GRAB",      "HEAVY",       "JUMP",    "ULTI", "SPECIAL", "ROAR",
                                       "LOCK",    "BLOCK",     "DODGE L",     "DODGE R", "TAUNT",    "PAUSE",
                                       "RESET BTN", "- SIZE (%.0f%%)", "+ SIZE", "OPAC: %.0f%%",
                                       "EDITING: %s | SIZE: %.0f%% (Tap another to switch)",
                                       "Tap any button (including MENU/HIDE/EDIT) to move or resize; tap [DONE] when finished."};
        static const HudStrings kPt = {"OCULTAR", "MOSTRAR", "AJUSTAR", "EDITAR", "PRONTO", "MENU", "SAIR?",
                                       "Toque SAIR? ou Voltar novamente para ir ao Launcher", "MOVER",
                                       "ATACAR",  "AGARRAR",   "FORTE",       "PULAR",   "ULTI", "ESPECIAL", "RUGIDO",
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
        uint16_t mask;        // ignored for the ULTI (side picks the combo)
        PsSym sym;            // PS face shape drawn in the corner chip
        const char *tag;      // shoulder tag ("R1", "L1+R1") when sym == None
        const char *label;    // action name
        Color accent;
        Icon icon;
        BtnShape shape;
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

    // Tapered lens stroke (claw slash / blade)
    void blade(Vector2 a, Vector2 b, float w, Color col)
    {
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float len = std::max(0.001f, std::sqrt(dx * dx + dy * dy));
        const Vector2 m{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
        const Vector2 n{-dy / len * w, dx / len * w};
        tri(a, Vector2{m.x + n.x, m.y + n.y}, b, col);
        tri(a, b, Vector2{m.x - n.x, m.y - n.y}, col);
    }

    void drawIcon(Icon ic, float x, float y, float s, Color col)
    {
        const float t = std::max(2.0f, s * 0.16f);
        switch (ic)
        {
        case Icon::Claw:   // three monster claw slashes (ATACAR)
            for (int i = -1; i <= 1; ++i)
            {
                const float o = i * s * 0.36f;
                blade(Vector2{x - s * 0.52f + o, y + s * 0.62f - std::fabs(o) * 0.25f},
                      Vector2{x + s * 0.52f + o, y - s * 0.62f + std::fabs(o) * 0.25f}, s * 0.11f, col);
            }
            break;
        case Icon::Smash:   // heavy fist slamming the ground + debris (FUERTE)
            DrawRectangleRounded(Rectangle{x - s * 0.46f, y - s * 0.66f, s * 0.92f, s * 0.70f}, 0.40f, 6, col);
            DrawLineEx(Vector2{x - s * 0.74f, y + s * 0.40f}, Vector2{x + s * 0.74f, y + s * 0.40f}, t * 1.1f, col);
            tri(Vector2{x - s * 0.20f, y + s * 0.18f}, Vector2{x + s * 0.20f, y + s * 0.18f}, Vector2{x, y + s * 0.40f}, col);
            tri(Vector2{x - s * 0.60f, y + s * 0.22f}, Vector2{x - s * 0.80f, y - s * 0.02f}, Vector2{x - s * 0.44f, y + s * 0.10f}, col);
            tri(Vector2{x + s * 0.60f, y + s * 0.22f}, Vector2{x + s * 0.44f, y + s * 0.10f}, Vector2{x + s * 0.80f, y - s * 0.02f}, col);
            DrawCircleV(Vector2{x - s * 0.56f, y + s * 0.66f}, t * 0.75f, col);
            DrawCircleV(Vector2{x + s * 0.56f, y + s * 0.66f}, t * 0.75f, col);
            break;
        case Icon::Grab:   // pincers closing around a block (AGARRAR)
            DrawRing(Vector2{x - s * 0.20f, y}, s * 0.46f, s * 0.46f + t * 1.15f, 105.0f, 255.0f, 16, col);
            DrawRing(Vector2{x + s * 0.20f, y}, s * 0.46f, s * 0.46f + t * 1.15f, -75.0f, 75.0f, 16, col);
            tri(Vector2{x - s * 0.36f, y - s * 0.48f}, Vector2{x - s * 0.12f, y - s * 0.32f}, Vector2{x - s * 0.28f, y - s * 0.18f}, col);
            tri(Vector2{x + s * 0.36f, y - s * 0.48f}, Vector2{x + s * 0.28f, y - s * 0.18f}, Vector2{x + s * 0.12f, y - s * 0.32f}, col);
            tri(Vector2{x - s * 0.36f, y + s * 0.48f}, Vector2{x - s * 0.28f, y + s * 0.18f}, Vector2{x - s * 0.12f, y + s * 0.32f}, col);
            tri(Vector2{x + s * 0.36f, y + s * 0.48f}, Vector2{x + s * 0.12f, y + s * 0.32f}, Vector2{x + s * 0.28f, y + s * 0.18f}, col);
            DrawRectangleRec(Rectangle{x - s * 0.17f, y - s * 0.17f, s * 0.34f, s * 0.34f}, col);
            break;
        case Icon::Jump:   // double skyward thruster chevron from launch bar (SALTAR)
            DrawLineEx(Vector2{x - s * 0.50f, y - s * 0.04f}, Vector2{x, y - s * 0.62f}, t * 1.15f, col);
            DrawLineEx(Vector2{x, y - s * 0.62f}, Vector2{x + s * 0.50f, y - s * 0.04f}, t * 1.15f, col);
            DrawLineEx(Vector2{x - s * 0.36f, y + s * 0.32f}, Vector2{x, y - s * 0.14f}, t * 1.0f, col);
            DrawLineEx(Vector2{x, y - s * 0.14f}, Vector2{x + s * 0.36f, y + s * 0.32f}, t * 1.0f, col);
            DrawLineEx(Vector2{x - s * 0.56f, y + s * 0.58f}, Vector2{x + s * 0.56f, y + s * 0.58f}, t * 1.05f, col);
            break;
        case Icon::Star:   // 8-point shockwave star (Special)
            for (int i = 0; i < 8; ++i)
            {
                const float a0 = i * 0.785398f - 1.5708f;
                const float r1 = (i % 2) ? s * 0.45f : s * 0.80f;
                const Vector2 tip{x + std::cos(a0) * r1, y + std::sin(a0) * r1};
                const Vector2 l{x + std::cos(a0 - 0.30f) * s * 0.22f, y + std::sin(a0 - 0.30f) * s * 0.22f};
                const Vector2 r{x + std::cos(a0 + 0.30f) * s * 0.22f, y + std::sin(a0 + 0.30f) * s * 0.22f};
                tri(tip, l, r, col);
            }
            DrawCircleV(Vector2{x, y}, s * 0.24f, col);
            break;
        case Icon::Roar:   // sonic roar waves (Roar)
            tri(Vector2{x - s * 0.70f, y - s * 0.30f}, Vector2{x - s * 0.70f, y + s * 0.30f}, Vector2{x - s * 0.18f, y}, col);
            DrawRing(Vector2{x - s * 0.55f, y}, s * 0.55f, s * 0.55f + t, -45.0f, 45.0f, 12, col);
            DrawRing(Vector2{x - s * 0.55f, y}, s * 0.90f, s * 0.90f + t, -40.0f, 40.0f, 12, col);
            DrawRing(Vector2{x - s * 0.55f, y}, s * 1.25f, s * 1.25f + t, -35.0f, 35.0f, 12, col);
            break;
        case Icon::Atom:   // radiation trefoil (ULTI)
            for (int k = 0; k < 3; ++k)
            {
                const float a0 = -120.0f + k * 120.0f;
                DrawRing(Vector2{x, y}, s * 0.30f, s * 0.86f, a0, a0 + 60.0f, 10, col);
            }
            DrawCircleV(Vector2{x, y}, s * 0.18f, col);
            break;
        case Icon::Shield: // sleek hollow beveled Aegis barrier crest (ESCUDO)
        {
            const Vector2 p0{x, y - s * 0.66f};
            const Vector2 p1{x + s * 0.56f, y - s * 0.42f};
            const Vector2 p2{x + s * 0.46f, y + s * 0.20f};
            const Vector2 p3{x, y + s * 0.68f};
            const Vector2 p4{x - s * 0.46f, y + s * 0.20f};
            const Vector2 p5{x - s * 0.56f, y - s * 0.42f};
            DrawLineEx(p0, p1, t * 1.05f, col);
            DrawLineEx(p1, p2, t * 1.05f, col);
            DrawLineEx(p2, p3, t * 1.05f, col);
            DrawLineEx(p3, p4, t * 1.05f, col);
            DrawLineEx(p4, p5, t * 1.05f, col);
            DrawLineEx(p5, p0, t * 1.05f, col);
            DrawLineEx(Vector2{x, y - s * 0.36f}, Vector2{x, y + s * 0.34f}, t * 0.85f, col);
            DrawLineEx(Vector2{x - s * 0.26f, y - s * 0.08f}, Vector2{x + s * 0.26f, y - s * 0.08f}, t * 0.85f, col);
            break;
        }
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

    // Real PlayStation face shapes (no ASCII "[ ]" / "(/\)")
    void drawPsShape(PsSym sym, float x, float y, float s, Color col, float th)
    {
        switch (sym)
        {
        case PsSym::Square:
            DrawRectangleLinesEx(Rectangle{x - s * 0.60f, y - s * 0.60f, s * 1.20f, s * 1.20f}, th, col);
            break;
        case PsSym::Circle:
            DrawRing(Vector2{x, y}, std::max(0.5f, s * 0.66f - th), s * 0.66f, 0.0f, 360.0f, 20, col);
            break;
        case PsSym::Triangle:
        {
            const Vector2 a{x, y - s * 0.70f}, b{x - s * 0.70f, y + s * 0.52f}, c{x + s * 0.70f, y + s * 0.52f};
            DrawLineEx(a, b, th, col);
            DrawLineEx(b, c, th, col);
            DrawLineEx(c, a, th, col);
            break;
        }
        case PsSym::Cross:
            DrawLineEx(Vector2{x - s * 0.58f, y - s * 0.58f}, Vector2{x + s * 0.58f, y + s * 0.58f}, th, col);
            DrawLineEx(Vector2{x + s * 0.58f, y - s * 0.58f}, Vector2{x - s * 0.58f, y + s * 0.58f}, th, col);
            break;
        default:
            break;
        }
    }

    void drawLabel(const char *txt, float cx, float y, int fs, Color col, bool shadow = true)
    {
        const int w = MeasureText(txt, fs);
        if (shadow)
            DrawText(txt, static_cast<int>(cx - w * 0.5f) + 1, static_cast<int>(y) + 1, fs, withA(Color{0, 0, 0, 200}, 200));
        DrawText(txt, static_cast<int>(cx - w * 0.5f), static_cast<int>(y), fs, withA(col, 255));
    }

    void drawActionButton(const ActionBtn &b, float scale, float pulseEdit)
    {
        const Vector2 c{b.cx, b.cy};
        const float r = b.pressed ? b.r * 0.94f : b.r;
        const float rim = std::max(1.6f, 2.6f * scale);
        const Color fg = b.pressed ? kHudInk : withA(b.accent, 250);
        const Color black{0, 0, 0, 255};

        if (b.shape == BtnShape::Tab)
        {
            const float hw = r * 0.98f, hh = r * 0.78f;
            const Rectangle rc{c.x - hw, c.y - hh, hw * 2.0f, hh * 2.0f};
            DrawRectangleRounded(Rectangle{rc.x, rc.y + 2.5f * scale, rc.width, rc.height}, 0.42f, 8, withA(black, 105));
            if (b.pressed)
                DrawRectangleRoundedLinesEx(Rectangle{rc.x - 4.0f * scale, rc.y - 4.0f * scale, rc.width + 8.0f * scale, rc.height + 8.0f * scale},
                                            0.42f, 8, 3.0f * scale, withA(b.accent, 110));
            DrawRectangleRounded(rc, 0.42f, 8, b.pressed ? withA(b.accent, 232) : withA(kHudInk, 165));
            DrawRectangleRoundedLinesEx(rc, 0.42f, 8, rim, withA(b.accent, b.pressed ? 255 : 210));

            drawIcon(b.icon, c.x, c.y - hh * 0.22f, r * 0.32f, fg);
            if (b.label && b.label[0])
            {
                const int fs = std::max(10, static_cast<int>(r * 0.22f));
                drawLabel(b.label, c.x, c.y + hh * 0.36f, fs, b.pressed ? kHudInk : kHudBone, !b.pressed);
            }
            // L1/R1 tag straddling the top-right corner
            if (b.tag && b.tag[0])
            {
                const int tfs = std::max(9, static_cast<int>(r * 0.19f));
                const float tw = static_cast<float>(MeasureText(b.tag, tfs));
                const float pad = 4.0f * scale + 2.0f;
                const Rectangle tagRc{rc.x + rc.width - tw - pad * 2.0f + 4.0f * scale, rc.y - tfs * 0.55f, tw + pad * 2.0f, tfs + 4.0f};
                DrawRectangleRounded(tagRc, 0.5f, 6, withA(b.accent, 235));
                DrawText(b.tag, static_cast<int>(tagRc.x + pad), static_cast<int>(tagRc.y + 2.0f), tfs, withA(kHudInk, 255));
            }
        }
        else
        {
            DrawCircleV(Vector2{c.x, c.y + 2.5f * scale}, r + 1.5f * scale, withA(black, 105));
            if (b.pressed)
                DrawCircleV(c, r * 1.15f, withA(b.accent, 90));
            DrawCircleV(c, r, b.pressed ? withA(b.accent, 232) : withA(kHudInk, 165));
            if (!b.pressed)
                DrawRing(c, r * 0.80f, r * 0.83f, 200.0f, 340.0f, 14, withA(Color{255, 255, 255, 255}, 38));
            DrawRing(c, r - rim, r, 0.0f, 360.0f, 32, withA(b.accent, b.pressed ? 255 : 215));

            drawIcon(b.icon, c.x, c.y - r * 0.12f, r * 0.40f, fg);
            if (b.label && b.label[0])
            {
                const int fs = std::max(10, static_cast<int>(r * 0.22f));
                drawLabel(b.label, c.x, c.y + r * 0.34f, fs, b.pressed ? kHudInk : kHudBone, !b.pressed);
            }
            // PS shape chip on the upper-right rim
            if (b.sym != PsSym::None)
            {
                const float cr = std::max(9.0f, r * 0.25f);
                const Vector2 cc{c.x + r * 0.72f, c.y - r * 0.72f};
                DrawCircleV(Vector2{cc.x, cc.y + 1.5f * scale}, cr + 1.0f, withA(black, 130));
                DrawCircleV(cc, cr, b.pressed ? withA(kHudInk, 240) : withA(b.accent, 238));
                drawPsShape(b.sym, cc.x, cc.y, cr * 0.56f, b.pressed ? withA(b.accent, 255) : withA(kHudInk, 255),
                            std::max(1.4f, cr * 0.17f));
            }
        }

        if (g_editMode && b.elemId == g_selectedElement)
            DrawRing(c, b.r + 4.0f, b.r + 8.5f + 3.0f * pulseEdit, 0.0f, 360.0f, 24, Color{80, 255, 140, 235});
    }

    // Lobe geometry of the unified ULTI selector (shared by touch logic and drawing, screen-edge safe)
    inline float ultiLobeOffset(float r) { return r * 1.92f; }
    inline float ultiLobeRadius(float r) { return r * 0.78f; }

    inline void computeUltiLobes(Vector2 c, float r, float sw, float sh, Vector2 &outL, Vector2 &outR)
    {
        const float off = ultiLobeOffset(r);
        const float lr = ultiLobeRadius(r);
        const float margin = lr + 10.0f;
        outL = Vector2{c.x - off, c.y};
        outR = Vector2{c.x + off, c.y};
        if (outR.x > sw - margin)
        {
            const float altY = (c.y - off * 0.96f >= margin) ? (c.y - off * 0.96f) : (c.y + off * 0.96f);
            outR = Vector2{std::min(sw - margin, c.x - off * 0.08f), altY};
        }
        if (outL.x < margin)
        {
            const float altY = (c.y - off * 0.96f >= margin) ? (c.y - off * 0.96f) : (c.y + off * 0.96f);
            outL = Vector2{std::max(margin, c.x + off * 0.08f), altY};
        }
        outL.x = std::clamp(outL.x, margin, std::max(margin, sw - margin));
        outL.y = std::clamp(outL.y, margin, std::max(margin, sh - margin));
        outR.x = std::clamp(outR.x, margin, std::max(margin, sw - margin));
        outR.y = std::clamp(outR.y, margin, std::max(margin, sh - margin));
    }

    // sel: -1 none, 0 left (Special [ ]+X), 1 right (Roar /\+O)
    void drawUltiButton(const ActionBtn &b, int sel, bool open, float pulse, float pulseEdit,
                        const HudStrings &hs, Vector2 leftPos, Vector2 rightPos)
    {
        const Vector2 c{b.cx, b.cy};
        const float r = b.r;
        const float sc = b.scale;
        const Color black{0, 0, 0, 255};

        if (open)
        {
            const float lr = ultiLobeRadius(r);
            const Vector2 lobes[2] = {leftPos, rightPos};
            for (int side = 0; side < 2; ++side)
            {
                const Vector2 lc = lobes[side];
                const Color col = (side == 0) ? kUltiSpecial : kUltiRoar;
                const bool on = (sel == side);
                const float dx = lc.x - c.x, dy = lc.y - c.y;
                const float dist = std::max(1.0f, std::hypot(dx, dy));
                const float ux = dx / dist, uy = dy / dist;
                const float px = -uy, py = ux;
                const Vector2 p0{c.x + ux * r * 0.92f, c.y + uy * r * 0.92f};
                const Vector2 p1{lc.x - ux * lr * 0.92f, lc.y - uy * lr * 0.92f};
                DrawLineEx(p0, p1, std::max(1.8f, 2.6f * sc), withA(col, on ? 235 : 105));
                const Vector2 mid{(p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f};
                tri(Vector2{mid.x + ux * 7.5f * sc, mid.y + uy * 7.5f * sc},
                    Vector2{mid.x - ux * 4.5f * sc + px * 6.5f * sc, mid.y - uy * 4.5f * sc + py * 6.5f * sc},
                    Vector2{mid.x - ux * 4.5f * sc - px * 6.5f * sc, mid.y - uy * 4.5f * sc - py * 6.5f * sc},
                    withA(col, on ? 255 : 170));

                DrawPoly(Vector2{lc.x, lc.y + 2.5f * sc}, 6, lr + 2.0f * sc, 30.0f, withA(black, 115));
                if (on)
                    DrawPoly(lc, 6, lr * 1.20f, 30.0f, withA(col, 90));
                DrawPoly(lc, 6, lr, 30.0f, on ? withA(col, 238) : withA(kHudInk, 195));
                DrawPolyLinesEx(lc, 6, lr, 30.0f, std::max(1.8f, 2.8f * sc), withA(col, on ? 255 : 225));
                drawIcon(side == 0 ? Icon::Star : Icon::Roar, lc.x + (side == 1 ? lr * 0.06f : 0.0f), lc.y - lr * 0.16f, lr * 0.38f,
                         on ? kHudInk : withA(col, 250));
                const int fs = std::max(10, static_cast<int>(lr * 0.25f));
                drawLabel(side == 0 ? hs.ultiSpecial : hs.ultiRoar, lc.x, lc.y + lr * 0.30f, fs, on ? kHudInk : kHudBone, !on);
            }
        }

        // Core radioactive hexagon
        const bool lit = open || b.pressed;
        DrawPoly(Vector2{c.x, c.y + 2.8f * sc}, 6, r + 2.0f * sc, 30.0f, withA(black, 110));
        DrawPolyLinesEx(c, 6, r * 1.13f, 30.0f, std::max(1.2f, 1.8f * sc), withA(kUltiAtom, lit ? 175 : int(40 + 70 * pulse)));
        DrawPoly(c, 6, r, 30.0f, lit ? withA(kUltiAtom, 55) : withA(kHudInk, 168));
        DrawPolyLinesEx(c, 6, r, 30.0f, std::max(2.0f, 2.8f * sc), withA(kUltiAtom, 238));
        drawIcon(Icon::Atom, c.x, c.y - r * 0.12f, r * 0.42f, withA(kUltiAtom, 252));
        drawLabel(hs.ulti, c.x, c.y + r * 0.36f, std::max(10, static_cast<int>(r * 0.22f)), kHudBone);
        if (!open)
        {
            // Subtle directional chevrons hinting left/right abilities
            const float h = r * 0.12f;
            tri(Vector2{c.x - r * 0.82f, c.y}, Vector2{c.x - r * 0.64f, c.y - h}, Vector2{c.x - r * 0.64f, c.y + h}, withA(kUltiSpecial, 220));
            tri(Vector2{c.x + r * 0.82f, c.y}, Vector2{c.x + r * 0.64f, c.y + h}, Vector2{c.x + r * 0.64f, c.y - h}, withA(kUltiRoar, 220));
        }

        if (g_editMode && b.elemId == g_selectedElement)
            DrawPolyLinesEx(c, 6, r + 6.0f + 3.0f * pulseEdit, 30.0f, 3.0f, Color{80, 255, 140, 235});
    }

    void drawPill(const Rectangle &rc, const char *txt, Icon ic, Color accent, bool pressed, float scale, bool selectedInEdit)
    {
        DrawRectangleRounded(Rectangle{rc.x, rc.y + 2.0f * scale, rc.width, rc.height}, 0.5f, 8, withA(Color{0, 0, 0, 255}, 105));
        DrawRectangleRounded(rc, 0.5f, 8, pressed ? withA(accent, 228) : withA(kHudInk, 165));
        DrawRectangleRoundedLinesEx(rc, 0.5f, 8, std::max(1.4f, 2.0f * scale), withA(accent, pressed ? 255 : 205));

        const float is = rc.height * 0.25f;
        const int fs = std::max(10, static_cast<int>(rc.height * 0.36f));
        const int tw = MeasureText(txt, fs);
        const float total = is * 2.1f + 6.0f * scale + tw;
        const float x0 = rc.x + (rc.width - total) * 0.5f;
        drawIcon(ic, x0 + is, rc.y + rc.height * 0.5f, is, pressed ? kHudInk : withA(accent, 245));
        const int tx = static_cast<int>(x0 + is * 2.1f + 6.0f * scale);
        const int ty = static_cast<int>(rc.y + (rc.height - fs) * 0.5f);
        if (!pressed)
            DrawText(txt, tx + 1, ty + 1, fs, withA(Color{0, 0, 0, 210}, 210));
        DrawText(txt, tx, ty, fs, pressed ? withA(kHudInk, 255) : withA(kHudBone, 255));

        if (g_editMode && selectedInEdit)
            DrawRectangleRoundedLinesEx(Rectangle{rc.x - 3.0f, rc.y - 3.0f, rc.width + 6.0f, rc.height + 6.0f}, 0.5f, 8, 3.0f, Color{80, 255, 140, 235});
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
    g_ultiDrawerOpen = false;
    g_ultiDrawerUntil = 0.0;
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
    const double nowTime = GetTime();

    // Prune released touch IDs (and finalize unified ULTI tap-vs-slide state on finger lift)
    g_touchOwners.erase(
        std::remove_if(g_touchOwners.begin(), g_touchOwners.end(),
                       [&](const TouchOwner &o) {
                           if (findTouchIndexById(o.id, touchCount) >= 0)
                               return false;
                           if (o.kind == OWN_ULTI)
                           {
                               if (o.dragEngaged || o.sub == 10)
                               {
                                   g_ultiDrawerOpen = false;
                                   g_ultiDrawerUntil = 0.0;
                               }
                               else if (o.sub == 0)
                               {
                                   g_ultiDrawerOpen = true;
                                   g_ultiDrawerUntil = nowTime + 3.5;
                               }
                           }
                           return true;
                       }),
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
        const Color gold{214, 170, 98, 255};
        auto drawTopBtn = [&](const Rectangle &rc, float sc, const char *label, Color bg, Color border, Color txtCol, bool selInEdit) {
            const int fs = std::max(9, static_cast<int>(10.5f * baseScale * sc));
            DrawRectangleRounded(Rectangle{rc.x, rc.y + 1.5f * baseScale, rc.width, rc.height}, 0.5f, 8, withA(Color{0, 0, 0, 255}, 95));
            DrawRectangleRounded(rc, 0.5f, 8, bg);
            DrawRectangleRoundedLinesEx(rc, 0.5f, 8, std::max(1.0f, 1.25f * baseScale), border);
            drawLabel(label, rc.x + rc.width * 0.5f, rc.y + (rc.height - fs) * 0.5f, fs, txtCol);
            if (g_editMode && selInEdit)
            {
                DrawRectangleRoundedLinesEx(Rectangle{rc.x - 3.0f, rc.y - 3.0f, rc.width + 6.0f, rc.height + 6.0f},
                                            0.5f, 8, 2.8f, Color{80, 255, 140, 240});
            }
        };

        const Color launchBg = launcherConfirmActive ? withA(Color{198, 46, 36, 255}, 232) : withA(kHudInk, 155);
        const Color launchBorder = launcherConfirmActive ? Color{255, 140, 100, 255} : withA(Color{230, 132, 78, 255}, 185);
        drawTopBtn(launcherRect, g_hud.menuBtnScale, launcherConfirmActive ? hs.exitConfirm : hs.launcher,
                   launchBg, launchBorder, launcherConfirmActive ? WHITE : Color{250, 218, 184, 245}, g_selectedElement == ELEM_TOP_MENU);

        drawTopBtn(toggleRect, g_hud.hideBtnScale, g_showTouchOverlay ? hs.hide : hs.show,
                   withA(kHudInk, 155), withA(gold, 175), kHudBone, g_selectedElement == ELEM_TOP_HIDE);

        const Color editBorder = g_editMode ? Color{80, 225, 130, 255} : withA(gold, 175);
        drawTopBtn(editRect, g_hud.editBtnScale, hs.edit,
                   withA(kHudInk, 155), editBorder,
                   g_editMode ? Color{110, 255, 155, 255} : kHudBone, g_selectedElement == ELEM_TOP_EDIT);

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
        g_ultiDrawerOpen = false;
        g_ultiDrawerUntil = 0.0;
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

    // Unified Super Ability selector (ULTI): press & slide left/right (or tap to expand) for Special ([ ]+X) or Roar (/\+O)
    const float ultiR = 45.0f * baseScale * g_hud.ultiScale;
    const float ultiX = actionBaseCx + g_hud.ultiDx;
    const float ultiY = (sh - 436.0f * baseScale) + g_hud.ultiDy;
    const float ultiLobeR = ultiLobeRadius(ultiR);
    Vector2 ultiLeftPos{0.0f, 0.0f}, ultiRightPos{0.0f, 0.0f};
    computeUltiLobes(Vector2{ultiX, ultiY}, ultiR, sw, sh, ultiLeftPos, ultiRightPos);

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

    // Build the list of action & shoulder buttons on stack (zero heap alloc per frame)
    ActionBtn buttons[9] = {
        // Square: Light Attack / Punch / Ranged shot
        {ELEM_ATTACK, atkX, atkY, atkR, baseScale * g_hud.attackScale, PAD_SQUARE, PsSym::Square, nullptr, hs.attack, Color{255, 152, 48, 255}, Icon::Claw, BtnShape::Disc, false},
        // Circle: Grab / Pick up / Throw / Climb
        {ELEM_GRAB, grbX, grbY, grbR, baseScale * g_hud.grabScale, PAD_CIRCLE, PsSym::Circle, nullptr, hs.grab, Color{66, 227, 134, 255}, Icon::Grab, BtnShape::Disc, false},
        // Triangle: Heavy Attack / Meteor Smash / Back in menus
        {ELEM_HEAVY, hvyX, hvyY, hvyR, baseScale * g_hud.heavyScale, PAD_TRIANGLE, PsSym::Triangle, nullptr, hs.heavy, Color{242, 73, 63, 255}, Icon::Smash, BtnShape::Disc, false},
        // Cross: Jump / Fly / Confirm in menus
        {ELEM_JUMP, jmpX, jmpY, jmpR, baseScale * g_hud.jumpScale, PAD_CROSS, PsSym::Cross, nullptr, hs.jump, Color{69, 176, 255, 255}, Icon::Jump, BtnShape::Disc, false},

        // Unified Super Ability (press & slide < / > or tap to expand Special & Roar)
        {ELEM_ULTI, ultiX, ultiY, ultiR, baseScale * g_hud.ultiScale, 0u, PsSym::None, nullptr, hs.ulti, kUltiAtom, Icon::Atom, BtnShape::Disc, true},

        // Shoulders (distinct rounded tab silhouette)
        {ELEM_LOCK, lockX, lockY, lockR, baseScale * g_hud.lockScale, lockMask, PsSym::None, lockToggle ? "R1" : "L1+R1", hs.lock, Color{255, 112, 68, 255}, Icon::Target, BtnShape::Tab, false},
        {ELEM_SHIELD, shieldX, shieldY, shieldR, baseScale * g_hud.shieldScale, blockMask, PsSym::None, lockToggle ? "L1" : "R2", hs.shield, Color{78, 218, 248, 255}, Icon::Shield, BtnShape::Tab, false},
        {ELEM_DODGEL, dodgeLX, dodgeLY, dodgeLR, baseScale * g_hud.dodgeLScale, dodgeLMask, PsSym::None, lockToggle ? "L2" : "L1", hs.dodgeL, Color{216, 212, 204, 255}, Icon::DodgeL, BtnShape::Tab, false},
        {ELEM_DODGER, dodgeRX, dodgeRY, dodgeRR, baseScale * g_hud.dodgeRScale, dodgeRMask, PsSym::None, lockToggle ? "R2" : "R1", hs.dodgeR, Color{216, 212, 204, 255}, Icon::DodgeR, BtnShape::Tab, false},
    };

    // ---------------- HUD EDIT MODE LOGIC & CONTROLS ----------------
    if (g_editMode)
    {
        g_ultiDrawerOpen = false;
        g_ultiDrawerUntil = 0.0;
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
    int ultiSel = -1;     // -1 none, 0 left (Special [ ]+X), 1 right (Roar /\+O)
    bool ultiHeld = false;

    auto evalUltiSlide = [&](Vector2 p) -> int {
        const float dL = std::hypot(p.x - ultiLeftPos.x, p.y - ultiLeftPos.y);
        const float dR = std::hypot(p.x - ultiRightPos.x, p.y - ultiRightPos.y);
        const float dC = std::hypot(p.x - ultiX, p.y - ultiY);
        if (dL <= ultiLobeR * 1.25f && dL <= dR)
            return 0;
        if (dR <= ultiLobeR * 1.25f && dR < dL)
            return 1;
        if (dC < ultiR * 0.52f)
            return -1;
        const float vx = p.x - ultiX, vy = p.y - ultiY;
        const float lx = ultiLeftPos.x - ultiX, ly = ultiLeftPos.y - ultiY;
        const float rx = ultiRightPos.x - ultiX, ry = ultiRightPos.y - ultiY;
        const float lLen2 = std::max(1.0f, lx * lx + ly * ly);
        const float rLen2 = std::max(1.0f, rx * rx + ry * ry);
        const float projL = (vx * lx + vy * ly) / lLen2;
        const float projR = (vx * rx + vy * ry) / rLen2;
        if (projL >= 0.38f && projL >= projR)
            return 0;
        if (projR >= 0.38f && projR > projL)
            return 1;
        return -1;
    };

    auto applyUltiOwner = [&](TouchOwner &ow, Vector2 p) {
        ultiHeld = true;
        g_ultiDrawerOpen = true;
        g_ultiDrawerUntil = nowTime + 3.5;
        for (ActionBtn &b : buttons)
        {
            if (b.elemId == ELEM_ULTI)
            {
                b.pressed = true;
                break;
            }
        }
        int side = -1;
        if (ow.sub == 1)
            side = 0;
        else if (ow.sub == 2)
            side = 1;
        else
            side = evalUltiSlide(p);

        if (side == 0)
        {
            ultiSel = 0;
            ow.dragEngaged = true;
            activeMask |= uint16_t(PAD_SQUARE | PAD_CROSS);
        }
        else if (side == 1)
        {
            ultiSel = 1;
            ow.dragEngaged = true;
            activeMask |= uint16_t(PAD_TRIANGLE | PAD_CIRCLE);
        }
    };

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
            else if (it->kind == OWN_ULTI)
            {
                const float maxUltiDrag = ultiLobeOffset(ultiR) + ultiLobeR * 2.4f + 40.0f * baseScale;
                if (std::hypot(p.x - ultiX, p.y - ultiY) > maxUltiDrag && jumpDist > 96.0f * baseScale)
                    eraseOwner = true;
            }
            else if (it->kind == OWN_BTN)
            {
                const ActionBtn *matched = nullptr;
                for (const ActionBtn &b : buttons)
                {
                    if (b.elemId == it->sub && !b.ulti)
                    {
                        matched = &b;
                        break;
                    }
                }
                if (!matched)
                {
                    eraseOwner = true;
                }
                else
                {
                    bool outside = false;
                    if (matched->shape == BtnShape::Tab)
                    {
                        const float m = 10.0f * matched->scale;
                        const float hw = matched->r * 0.98f + m, hh = matched->r * 0.78f + m;
                        outside = (std::fabs(p.x - matched->cx) > hw || std::fabs(p.y - matched->cy) > hh);
                    }
                    else
                    {
                        outside = (std::hypot(p.x - matched->cx, p.y - matched->cy) > matched->r + 10.0f * matched->scale);
                    }
                    if (outside)
                    {
                        if (jumpDist > 48.0f * baseScale)
                            eraseOwner = true;
                        else
                            it->kind = OWN_NONE, it->sub = -1;
                    }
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
            TouchOwner *ow = findTouchOwner(tid);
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
            case OWN_ULTI:
                applyUltiOwner(*ow, p);
                break;
            case OWN_BTN:
                for (ActionBtn &b : buttons)
                {
                    if (b.elemId == ow->sub && !b.ulti)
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

            // Unified ULTI wing lobes (when expanded) + center hexagon
            if (g_ultiDrawerOpen)
            {
                const float dL = std::hypot(p.x - ultiLeftPos.x, p.y - ultiLeftPos.y);
                if (dL <= ultiLobeR * 1.18f)
                {
                    const float score = (dL / std::max(1.0f, ultiLobeR)) * 0.5f;
                    if (score < bestScore)
                    {
                        bestScore = score;
                        bestKind = OWN_ULTI;
                        bestSub = 1; // Direct tap on Left lobe (Special)
                    }
                }
                const float dR = std::hypot(p.x - ultiRightPos.x, p.y - ultiRightPos.y);
                if (dR <= ultiLobeR * 1.18f)
                {
                    const float score = (dR / std::max(1.0f, ultiLobeR)) * 0.5f;
                    if (score < bestScore)
                    {
                        bestScore = score;
                        bestKind = OWN_ULTI;
                        bestSub = 2; // Direct tap on Right lobe (Roar)
                    }
                }
            }
            {
                const float dU = std::hypot(p.x - ultiX, p.y - ultiY);
                if (dU <= ultiR)
                {
                    const float score = (ultiR > 1.0f) ? (dU / ultiR) : dU;
                    if (score < bestScore)
                    {
                        bestScore = score;
                        bestKind = OWN_ULTI;
                        bestSub = g_ultiDrawerOpen ? 10 : 0;
                    }
                }
            }

            // Action discs & shoulder tabs (exact visual silhouette)
            for (const ActionBtn &b : buttons)
            {
                if (b.ulti)
                    continue;
                if (b.shape == BtnShape::Tab)
                {
                    const float hw = b.r * 0.98f, hh = b.r * 0.78f;
                    if (std::fabs(p.x - b.cx) <= hw && std::fabs(p.y - b.cy) <= hh)
                    {
                        const float score = std::max(std::fabs(p.x - b.cx) / std::max(1.0f, hw),
                                                     std::fabs(p.y - b.cy) / std::max(1.0f, hh));
                        if (score < bestScore)
                        {
                            bestScore = score;
                            bestKind = OWN_BTN;
                            bestSub = b.elemId;
                        }
                    }
                }
                else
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
                g_touchOwners.push_back({tid, bestKind, bestSub, p, p, (bestKind == OWN_ULTI && (bestSub == 1 || bestSub == 2))});
                TouchOwner &added = g_touchOwners.back();
                switch (bestKind)
                {
                case OWN_STICK:
                    applyStickTouch(p);
                    break;
                case OWN_DPAD:
                    applyDpadTouch(p);
                    break;
                case OWN_ULTI:
                    applyUltiOwner(added, p);
                    break;
                case OWN_BTN:
                    for (ActionBtn &b : buttons)
                    {
                        if (b.elemId == bestSub && !b.ulti)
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
                    if (g_ultiDrawerOpen &&
                        (std::hypot(p.x - ultiLeftPos.x, p.y - ultiLeftPos.y) < ultiLobeR + buf ||
                         std::hypot(p.x - ultiRightPos.x, p.y - ultiRightPos.y) < ultiLobeR + buf))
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

    if (g_ultiDrawerOpen && !ultiHeld && nowTime > g_ultiDrawerUntil)
    {
        g_ultiDrawerOpen = false;
        g_ultiDrawerUntil = 0.0;
    }

    const Color steel{212, 208, 200, 255};
    // Minimalist tactical D-Pad
    DrawCircleV(Vector2{dpadCx, dpadCy}, dpadStep * 0.38f, withA(kHudInk, 145));
    DrawRing(Vector2{dpadCx, dpadCy}, dpadStep * 0.34f, dpadStep * 0.38f, 0.0f, 360.0f, 20, withA(steel, 80));
    for (const Dir &d : dirs)
    {
        const float x = dpadCx + d.dx * dpadStep, y = dpadCy + d.dy * dpadStep;
        const Rectangle shRc{x - dpadHalf, y - dpadHalf + 1.8f * dpadScale, dpadHalf * 2, dpadHalf * 2};
        const Rectangle rc{x - dpadHalf, y - dpadHalf, dpadHalf * 2, dpadHalf * 2};
        const bool pr = (activeMask & d.mask) != 0;
        DrawRectangleRounded(shRc, 0.34f, 6, withA(Color{0, 0, 0, 255}, 90));
        DrawRectangleRounded(rc, 0.34f, 6, pr ? withA(Color{242, 73, 63, 255}, 228) : withA(kHudInk, 152));
        DrawRectangleRoundedLinesEx(rc, 0.34f, 6, std::max(1.2f, 1.5f * dpadScale), pr ? withA(Color{255, 200, 150, 255}, 245) : withA(steel, 155));
        const float a = d.rot * 0.0174533f;
        auto rotp = [&](float px, float py) { return Vector2{x + px * std::cos(a) - py * std::sin(a), y + px * std::sin(a) + py * std::cos(a)}; };
        tri(rotp(0, -dpadHalf * 0.46f), rotp(-dpadHalf * 0.44f, dpadHalf * 0.26f), rotp(dpadHalf * 0.44f, dpadHalf * 0.26f),
            pr ? kHudInk : withA(steel, 225));
    }

    // ---------------- Minimalist Kaiju Radar Movement Stick
    {
        const Color brass{218, 174, 102, 255};
        const Color crimson{238, 72, 56, 255};
        DrawCircleV(Vector2{stickCx, stickCy + 2.5f * baseScale}, stickR + 1.5f * baseScale, withA(Color{0, 0, 0, 255}, 95));
        DrawCircleV(Vector2{stickCx, stickCy}, stickR, withA(kHudInk, 136));
        // Subtle seismograph crosshair ticks
        DrawLineEx(Vector2{stickCx - stickR * 0.22f, stickCy}, Vector2{stickCx + stickR * 0.22f, stickCy}, std::max(1.0f, 1.2f * baseScale), withA(brass, 55));
        DrawLineEx(Vector2{stickCx, stickCy - stickR * 0.22f}, Vector2{stickCx, stickCy + stickR * 0.22f}, std::max(1.0f, 1.2f * baseScale), withA(brass, 55));
        DrawRing(Vector2{stickCx, stickCy}, stickR - std::max(1.8f, 2.4f * baseScale), stickR, 0, 360, 32, withA(brass, stickActive ? 235 : 175));
        for (int k = 0; k < 4; ++k)
        {
            const float a = k * 1.5708f;
            const Vector2 tip{stickCx + std::cos(a) * stickR * 0.90f, stickCy + std::sin(a) * stickR * 0.90f};
            const Vector2 l{stickCx + std::cos(a - 0.08f) * stickR * 0.80f, stickCy + std::sin(a - 0.08f) * stickR * 0.80f};
            const Vector2 r{stickCx + std::cos(a + 0.08f) * stickR * 0.80f, stickCy + std::sin(a + 0.08f) * stickR * 0.80f};
            tri(tip, l, r, withA(brass, stickActive ? 235 : 165));
        }
        if (stickActive)
            DrawLineEx(Vector2{stickCx, stickCy}, Vector2{knobX, knobY}, std::max(2.0f, 3.0f * baseScale), withA(crimson, 155));
        // Clean flat-rimmed thumb puck (no plastic glare)
        const float kr = stickR * 0.40f;
        DrawCircleV(Vector2{knobX, knobY + 2.0f * baseScale}, kr + 1.0f * baseScale, withA(Color{0, 0, 0, 255}, 115));
        DrawCircleV(Vector2{knobX, knobY}, kr, stickActive ? withA(crimson, 232) : withA(Color{26, 20, 22, 255}, 200));
        DrawRing(Vector2{knobX, knobY}, kr - std::max(2.0f, 2.8f * baseScale), kr, 0, 360, 24, stickActive ? withA(Color{255, 212, 160, 255}, 245) : withA(crimson, 225));
        DrawCircleV(Vector2{knobX, knobY}, kr * 0.22f, stickActive ? withA(kHudInk, 220) : withA(crimson, 190));
        const int fs = std::max(10, static_cast<int>(11.5f * baseScale));
        drawLabel(hs.move, stickCx, stickCy + stickR + 5.0f * baseScale, fs, withA(brass, 220));
    }

    // Draw action & shoulder buttons first, then unified ULTI on top so expanded wings never hide under neighbors
    const float hudTime = static_cast<float>(nowTime);
    const float pulseUlti = 0.5f + 0.5f * std::sin(hudTime * 3.6f);
    const float pulseEdit = g_editMode ? (0.5f + 0.5f * std::sin(hudTime * 6.0f)) : 0.0f;
    const ActionBtn *ultiBtn = nullptr;
    for (const ActionBtn &b : buttons)
    {
        if (b.ulti)
            ultiBtn = &b;
        else
            drawActionButton(b, b.scale, pulseEdit);
    }
    if (ultiBtn)
    {
        const bool ultiVisOpen = g_ultiDrawerOpen || (g_editMode && g_selectedElement == ELEM_ULTI);
        drawUltiButton(*ultiBtn, ultiSel, ultiVisOpen, pulseUlti, pulseEdit, hs, ultiLeftPos, ultiRightPos);
    }

    // ---------------- Taunt + Pause
    drawPill(tauntRc, hs.taunt, Icon::Taunt, Color{240, 118, 198, 255}, tauntPr,
             baseScale * g_hud.tauntScale, g_selectedElement == ELEM_TAUNT);
    drawPill(pauseRc, hs.pause, Icon::Pause, Color{238, 68, 56, 255}, pausePr,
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
