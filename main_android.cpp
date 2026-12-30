// Startet die App auf Android: Fenster, Finger, Tastatur. Die Oberfläche selbst ist dieselbe wie am Mac (src/ui.cpp).
#include "download.h"
#include "log.h"
#include "platform.h"
#include "src/platform/system/android.h"
#include "src/platform/system/android_keyboard.h"
#include "style.h"
#include "touch.h"
#include "ui.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <dlfcn.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace
{
    using namespace tagwerk;

    struct Screen
    {
        EGLDisplay display = EGL_NO_DISPLAY;
        EGLConfig config = nullptr;
        EGLContext context = EGL_NO_CONTEXT;
        EGLSurface surface = EGL_NO_SURFACE;

        bool open(ANativeWindow* window)
        {
            if (display == EGL_NO_DISPLAY)
            {
                display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
                eglInitialize(display, nullptr, nullptr);
                const EGLint want[]{EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                                    EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
                EGLint count = 0;
                if (!eglChooseConfig(display, want, &config, 1, &count) || count < 1)
                    return false;
                const EGLint version[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
                context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
            }
            surface = eglCreateWindowSurface(display, config, window, nullptr);
            return surface != EGL_NO_SURFACE && eglMakeCurrent(display, surface, surface, context);
        }
        void close() // die Texturen bleiben erhalten, nur die Fläche verschwindet
        {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (surface != EGL_NO_SURFACE)
                eglDestroySurface(display, surface);
            surface = EGL_NO_SURFACE;
        }
    };

    struct Window
    {
        android_app* app = nullptr;
        Screen screen;
        Touch touch;
        float scale = 1;   // Bildpunkte je Einheit der Oberfläche
        ImVec4 border;     // Statusleiste, Kerbe, Tastatur: links, oben, rechts, unten
        bool keyboard = false;
    ImGuiID field = 0; // dafür ist die Tastatur offen
        int fresh = 5;     // so viele Bilder auf jeden Fall zeichnen
    };

    jobject decorView()
    {
        const jobject window = android::object(android::activity->clazz, "getWindow", "()Landroid/view/Window;");
        return android::object(window, "getDecorView", "()Landroid/view/View;");
    }

    // Was vom Bildschirm verdeckt ist, in Bildpunkten
    ImVec4 readBorder()
    {
        const android::Scope scope;
        JNIEnv* e = android::env();
        const jobject insets = android::object(decorView(), "getRootWindowInsets", "()Landroid/view/WindowInsets;");
        const jclass type = e->FindClass("android/view/WindowInsets$Type");
        if (!insets || android::failed() || !type)
            return {};
        int mask = 0;
        for (const char* name : {"systemBars", "ime", "displayCutout"})
            mask |= e->CallStaticIntMethod(type, e->GetStaticMethodID(type, name, "()I"));
        const jobject r = android::object(insets, "getInsets", "(I)Landroid/graphics/Insets;", mask);
        if (android::failed() || !r)
            return {};
        const jclass cls = e->GetObjectClass(r);
        const auto side = [&](const char* name) { return float(e->GetIntField(r, e->GetFieldID(cls, name, "I"))); };
        return {side("left"), side("top"), side("right"), side("bottom")};
    }

    ImGuiKey keyOf(int code)
    {
        switch (code)
        {
        case AKEYCODE_DEL: return ImGuiKey_Backspace;
        case AKEYCODE_FORWARD_DEL: return ImGuiKey_Delete;
        case AKEYCODE_ENTER: return ImGuiKey_Enter;
        case AKEYCODE_NUMPAD_ENTER: return ImGuiKey_KeypadEnter;
        case AKEYCODE_TAB: return ImGuiKey_Tab;
        case AKEYCODE_ESCAPE: return ImGuiKey_Escape;
        case AKEYCODE_DPAD_LEFT: return ImGuiKey_LeftArrow;
        case AKEYCODE_DPAD_RIGHT: return ImGuiKey_RightArrow;
        case AKEYCODE_DPAD_UP: return ImGuiKey_UpArrow;
        case AKEYCODE_DPAD_DOWN: return ImGuiKey_DownArrow;
        case AKEYCODE_MOVE_HOME: return ImGuiKey_Home;
        case AKEYCODE_MOVE_END: return ImGuiKey_End;
        case AKEYCODE_A: return ImGuiKey_A;
        case AKEYCODE_C: return ImGuiKey_C;
        case AKEYCODE_V: return ImGuiKey_V;
        case AKEYCODE_X: return ImGuiKey_X;
        case AKEYCODE_Z: return ImGuiKey_Z;
        default: return ImGuiKey_None;
        }
    }

    // Zeichen einer echten Tastatur, zum Beispiel der des Macs im Emulator
    void addText(const AInputEvent* event)
    {
        using ToJava = jobject (*)(JNIEnv*, const AInputEvent*); // erst ab Android 12
        static const auto toJava = reinterpret_cast<ToJava>(dlsym(RTLD_DEFAULT, "AInputEvent_toJava"));
        const android::Scope scope;
        JNIEnv* e = android::env();
        ImGuiIO& io = ImGui::GetIO();
        const int action = AKeyEvent_getAction(event);
        jobject key = toJava ? toJava(e, event) : nullptr;
        if (!key && action == AKEY_EVENT_ACTION_DOWN)
        {
            const jclass cls = e->FindClass("android/view/KeyEvent");
            key = e->NewObject(cls, e->GetMethodID(cls, "<init>", "(JJIIII)V"), jlong(0), jlong(0), jint(action),
                               jint(AKeyEvent_getKeyCode(event)), jint(0), jint(AKeyEvent_getMetaState(event)));
        }
        if (android::failed() || !key)
            return;
        if (action == AKEY_EVENT_ACTION_DOWN)
        {
            if (const int c = android::number(key, "getUnicodeChar", "()I"); c >= 32)
                io.AddInputCharacter(unsigned(c));
        }
    }

    int32_t onInput(android_app* app, AInputEvent* event)
    {
        Window& w = *static_cast<Window*>(app->userData);
        w.fresh = 5;
        if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_MOTION)
        {
            const ImVec2 at{AMotionEvent_getX(event, 0) / w.scale, AMotionEvent_getY(event, 0) / w.scale};
            switch (AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK)
            {
            case AMOTION_EVENT_ACTION_DOWN: w.touch.down(at); break;
            case AMOTION_EVENT_ACTION_MOVE: w.touch.move(at); break;
            case AMOTION_EVENT_ACTION_UP: w.touch.up(); break;
            case AMOTION_EVENT_ACTION_CANCEL: w.touch.cancel(); break;
            default: return 0;
            }
            return 1;
        }
        const int code = AKeyEvent_getKeyCode(event), action = AKeyEvent_getAction(event), meta = AKeyEvent_getMetaState(event);
        if (code == AKEYCODE_BACK) // in den Hintergrund, die App bleibt, wie sie ist
        {
            const android::Scope scope;
            if (action == AKEY_EVENT_ACTION_UP)
                android::truth(app->activity->clazz, "moveTaskToBack", "(Z)Z", true);
            return 1;
        }
        if (code == AKEYCODE_VOLUME_UP || code == AKEYCODE_VOLUME_DOWN || code == AKEYCODE_VOLUME_MUTE)
            return 0; // macht Android
        ImGuiIO& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, (meta & AMETA_CTRL_ON) != 0);
        io.AddKeyEvent(ImGuiMod_Shift, (meta & AMETA_SHIFT_ON) != 0);
        if (const ImGuiKey key = keyOf(code); key != ImGuiKey_None && action != AKEY_EVENT_ACTION_MULTIPLE)
            io.AddKeyEvent(key, action == AKEY_EVENT_ACTION_DOWN);
        if (!(meta & AMETA_CTRL_ON))
            addText(event);
        return 1;
    }

    void onCommand(android_app* app, int32_t command)
    {
        Window& w = *static_cast<Window*>(app->userData);
        w.fresh = 5;
        if (command == APP_CMD_INIT_WINDOW && app->window)
        {
            if (!w.screen.open(app->window))
                logLine("Die Zeichenfläche lässt sich nicht öffnen");
        }
        else if (command == APP_CMD_TERM_WINDOW)
        {
            w.touch.cancel();
            w.screen.close();
        }
        else if (command == APP_CMD_CONFIG_CHANGED || command == APP_CMD_GAINED_FOCUS)
            w.scale = std::max(1.f, float(AConfiguration_getDensity(app->config)) / 160);
    }

    ImFont* loadFont(std::initializer_list<const char*> paths)
    {
        for (const char* path : paths)
            if (std::filesystem::exists(path))
                return ImGui::GetIO().Fonts->AddFontFromFileTTF(path, 16);
        return ImGui::GetIO().Fonts->AddFontDefault();
    }

    ImTextureID uploadFrame(const Frame& f, ImTextureID old)
    {
        GLuint texture = GLuint(old);
        if (!texture)
            glGenTextures(1, &texture);
        std::vector<std::uint8_t> rgba = f.bgra; // OpenGL ES kennt die Reihenfolge BGRA nicht
        for (size_t i = 0; i + 3 < rgba.size(); i += 4)
        {
            std::swap(rgba[i], rgba[i + 2]);
            rgba[i + 3] = 255;
        }
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, f.width, f.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        return ImTextureID(texture);
    }

    // "Android Debug" in CLion setzt diese Eigenschaft: Dann hält die App hier, bis der Debugger da ist.
    // So greifen Breakpoints schon in der ersten Zeile.
    void waitForDebugger()
    {
        char value[PROP_VALUE_MAX] = "";
        __system_property_get("debug.tagwerk.warten", value);
        if (std::string(value) != "1")
            return;
        __android_log_write(ANDROID_LOG_INFO, "tagwerk", "Warte auf den Debugger");
        for (int i = 0; i < 300; ++i) // höchstens 30 Sekunden
        {
            std::ifstream status("/proc/self/status");
            for (std::string line; std::getline(status, line);)
                if (line.starts_with("TracerPid:") && std::atoi(line.c_str() + 10) != 0)
                    return;
            usleep(100'000);
        }
    }
}

// Android ruft das im Haupt-Thread auf, bevor die App ihren eigenen Thread bekommt (native_app_glue).
extern "C" void tagwerk_glue_onCreate(ANativeActivity* activity, void* state, size_t size);
extern "C" __attribute__((visibility("default"))) void ANativeActivity_onCreate(ANativeActivity* activity, void* state, size_t size)
{
    tagwerk::android::openKeyboardField(activity);
    tagwerk_glue_onCreate(activity, state, size);
}

void android_main(android_app* app)
{
    tagwerk::android::activity = app->activity;
    waitForDebugger();
    const std::string folder = std::string(app->activity->internalDataPath) + "/data";
    openLog(folder + "/log/log.txt");
    logLine("App gestartet, gebaut " __DATE__ " " __TIME__);

    Window window;
    window.app = app;
    window.scale = std::max(1.f, float(AConfiguration_getDensity(app->config)) / 160);
    app->userData = &window;
    app->onAppCmd = onCommand;
    app->onInputEvent = onInput;

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    applyStyle();
    ImGui::GetStyle().ScrollbarSize = 8;
    ImGui::GetStyle().WindowBorderSize = 0;
    ImGui::GetStyle().TouchExtraPadding = {3, 3};
    Fonts fonts;
    fonts.regular = loadFont({"/system/fonts/RobotoStatic-Regular.ttf", "/system/fonts/Roboto-Regular.ttf", "/system/fonts/DroidSans.ttf"});
    fonts.bold = loadFont({"/system/fonts/Roboto-Bold.ttf", "/system/fonts/SourceSansPro-Bold.ttf", "/system/fonts/Roboto-Regular.ttf"});

    {
        Store store(folder, todayLocal());
        const std::string message = store.load();
        store.save(true);
        const auto platform = createPlatform();
        Ui ui(store, fonts, message, platform, uploadFrame);
        ui.useCloud(cloudHooks(platform, "Android"));
        ui.onSound([platform](Sound sound) { platform->playSound(sound); });

        bool drawing = false, awake = false;
        double borderAt = 0;
        auto last = std::chrono::steady_clock::now();
        while (!app->destroyRequested)
        {
            const bool visible = window.screen.surface != EGL_NO_SURFACE;
            int wait = !visible ? 1000 : window.fresh > 0 || window.touch.busy() || ui.animating() ? 0 : window.keyboard ? 30 : 100;
            for (;;)
            {
                int events = 0;
                android_poll_source* source = nullptr;
                const int result = ALooper_pollOnce(wait, nullptr, &events, reinterpret_cast<void**>(&source));
                if (result == ALOOPER_POLL_TIMEOUT || result == ALOOPER_POLL_ERROR)
                    break;
                if (result >= 0 && source)
                    source->process(app, source);
                if (app->destroyRequested)
                    break;
                wait = 0;
            }
            if (window.screen.surface == EGL_NO_SURFACE || app->destroyRequested)
                continue;
            if (!std::exchange(drawing, true))
                ImGui_ImplOpenGL3_Init("#version 300 es");

            EGLint w = 0, h = 0;
            eglQuerySurface(window.screen.display, window.screen.surface, EGL_WIDTH, &w);
            eglQuerySurface(window.screen.display, window.screen.surface, EGL_HEIGHT, &h);
            const auto now = std::chrono::steady_clock::now();
            io.DeltaTime = std::clamp(std::chrono::duration<float>(now - last).count(), .0001f, .25f);
            last = now;
            io.DisplaySize = {float(w) / window.scale, float(h) / window.scale};
            io.DisplayFramebufferScale = {window.scale, window.scale};
            if (const double t = std::chrono::duration<double>(now.time_since_epoch()).count(); t >= borderAt)
            {
                borderAt = t + .15;
                const ImVec4 b = readBorder();
                if (b.w > window.border.w + 100) // Tastatur ist aufgegangen
                    window.touch.keepVisible((float(h) - b.w) / window.scale);
                if (std::memcmp(&b, &window.border, sizeof b) != 0)
                    window.fresh = 10;
                if (b.w + 100 < window.border.w && io.WantTextInput) // "Fertig" gedrückt oder Tastatur weggewischt
                {
                    io.AddKeyEvent(ImGuiKey_Enter, true);
                    io.AddKeyEvent(ImGuiKey_Enter, false);
                }
                window.border = b;
            }
            if (window.keyboard)
            {
                const android::Typed typed = android::takeTyped();
                for (int i = 0; i < typed.removed; ++i)
                {
                    io.AddKeyEvent(ImGuiKey_Backspace, true);
                    io.AddKeyEvent(ImGuiKey_Backspace, false);
                }
                for (const char16_t c : typed.added)
                    io.AddInputCharacterUTF16(c);
                if (typed.removed > 0 || !typed.added.empty())
                    window.fresh = std::max(window.fresh, 5 + 2 * typed.removed);
            }
            auto* view = static_cast<ImGuiViewportP*>(ImGui::GetMainViewport());
            view->BuildWorkInsetMin = {window.border.x / window.scale, window.border.y / window.scale};
            view->BuildWorkInsetMax = {window.border.z / window.scale, window.border.w / window.scale};

            ImGui_ImplOpenGL3_NewFrame();
            ImGui::NewFrame();
            window.touch.frame();
            ui.draw();
            ImGui::Render();
            glViewport(0, 0, w, h);
            const ImVec4 back = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
            glClearColor(back.x, back.y, back.z, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            eglSwapBuffers(window.screen.display, window.screen.surface);
            if (window.fresh > 0)
                --window.fresh;

            const bool tapped = window.touch.tapped();
            const ImGuiID active = ImGui::GetActiveID();
            const bool closed = window.border.w < float(h) * .15f; // unten ist höchstens die Leiste von Android
            if (io.WantTextInput && (!window.keyboard || active != window.field || (tapped && closed)))
            {
                window.field = active;
                const ImGuiInputTextState* field = ImGui::GetInputTextState(active);
                constexpr int kNumber = ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_CharsScientific | ImGuiInputTextFlags_LocalizeDecimalPoint;
                android::showKeyboard(field && (field->Flags & kNumber) != 0);
                window.keyboard = true;
                window.fresh = 10;
            }
            else if (!io.WantTextInput && window.keyboard)
            {
                android::hideKeyboard();
                window.keyboard = false;
            }
            if (ui.animating() != awake) // im Training geht der Bildschirm nicht aus
            {
                awake = ui.animating();
                ANativeActivity_setWindowFlags(app->activity, awake ? AWINDOW_FLAG_KEEP_SCREEN_ON : 0, awake ? 0 : AWINDOW_FLAG_KEEP_SCREEN_ON);
            }
        }
        ui.finishCloud();
    }
    finishDownloads();
    logLine("App beendet");
    std::_Exit(0); // Android behält den Prozess sonst mit altem Zustand. Das Bild räumt es selbst auf.
}
