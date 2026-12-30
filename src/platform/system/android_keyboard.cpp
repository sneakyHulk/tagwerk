#include "android_keyboard.h"

#include "android.h"

#include <android/looper.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

namespace tagwerk::android
{
    namespace
    {
        std::mutex g_mutex;
        std::vector<std::function<void()>> g_work;
        int g_wake = -1;
        jobject g_field = nullptr;  // android.widget.EditText
        std::u16string g_now;       // steht im Textfeld
        std::u16string g_seen;      // davon weiß ImGui schon
        std::atomic<bool> g_reading = false;

        int onWake(int file, int, void*)
        {
            std::uint64_t count = 0;
            [[maybe_unused]] const auto got = read(file, &count, sizeof count);
            std::vector<std::function<void()>> work;
            {
                std::lock_guard lock(g_mutex);
                work.swap(g_work);
            }
            for (const auto& w : work)
            {
                const Scope scope;
                w();
                failed();
            }
            return 1;
        }

        void nothing(jobject on, const char* method, const char* signature, jvalue a = {}, jvalue b = {})
        {
            JNIEnv* e = env();
            const jvalue args[]{a, b};
            const jmethodID id = e->GetMethodID(e->GetObjectClass(on), method, signature);
            if (!failed())
                e->CallVoidMethodA(on, id, args);
            failed();
        }
        jvalue value(int i)
        {
            jvalue v{};
            v.i = i;
            return v;
        }
        jvalue value(jobject o)
        {
            jvalue v{};
            v.l = o;
            return v;
        }

        jobject inputMethod()
        {
            return object(activity->clazz, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;", env()->NewStringUTF("input_method"));
        }
    }

    void openKeyboardField(ANativeActivity* a)
    {
        activity = a;
        const Scope scope;
        JNIEnv* e = env();
        if (g_wake < 0)
        {
            g_wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
            ALooper_addFd(ALooper_forThread(), g_wake, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, onWake, nullptr);
        }
        const jclass cls = e->FindClass("android/widget/EditText");
        const jobject field = e->NewObject(cls, e->GetMethodID(cls, "<init>", "(Landroid/content/Context;)V"), a->clazz);
        const jclass sizeClass = e->FindClass("android/view/ViewGroup$LayoutParams");
        const jobject size = e->NewObject(sizeClass, e->GetMethodID(sizeClass, "<init>", "(II)V"), 1, 1);
        if (failed() || !field)
            return;
        // Fertig-Taste (6), im Querformat kein Vollbild-Textfeld (0x02000000), nichts daraus lernen (0x01000000)
        nothing(field, "setImeOptions", "(I)V", value(6 | 0x02000000 | 0x01000000));
        nothing(a->clazz, "addContentView", "(Landroid/view/View;Landroid/view/ViewGroup$LayoutParams;)V", value(field), value(size));
        g_field = e->NewGlobalRef(field);
    }

    void runOnMain(std::function<void()> work)
    {
        {
            std::lock_guard lock(g_mutex);
            g_work.push_back(std::move(work));
        }
        const std::uint64_t one = 1;
        [[maybe_unused]] const auto sent = write(g_wake, &one, sizeof one);
    }

    void showKeyboard(bool numbers)
    {
        runOnMain([numbers]
        {
            if (!g_field)
                return;
            // Zahl mit Komma (0x2002) oder Text ohne Vorschläge (0x80091): Jeder Buchstabe kommt sofort an.
            nothing(g_field, "setInputType", "(I)V", value(numbers ? 0x2002 : 0x80091));
            nothing(g_field, "setText", "(Ljava/lang/CharSequence;)V", value(env()->NewStringUTF("")));
            {
                std::lock_guard lock(g_mutex);
                g_now.clear();
                g_seen.clear();
            }
            nothing(g_field, "setFocusableInTouchMode", "(Z)V", value(1));
            truth(g_field, "requestFocus", "()Z");
            const jobject input = inputMethod();
            nothing(input, "restartInput", "(Landroid/view/View;)V", value(g_field));
            truth(input, "showSoftInput", "(Landroid/view/View;I)Z", g_field, 0);
        });
    }

    void hideKeyboard()
    {
        runOnMain([]
        {
            if (!g_field)
                return;
            truth(inputMethod(), "hideSoftInputFromWindow", "(Landroid/os/IBinder;I)Z",
                  object(g_field, "getWindowToken", "()Landroid/os/IBinder;"), 0);
            nothing(g_field, "setFocusable", "(Z)V", value(0)); // sonst öffnet Android sie beim Zurückkommen wieder
        });
    }

    Typed takeTyped()
    {
        if (!g_reading.exchange(true))
            runOnMain([]
            {
                const jobject text = object(g_field, "getText", "()Landroid/text/Editable;");
                if (const auto s = static_cast<jstring>(object(text, "toString", "()Ljava/lang/String;")))
                {
                    const jsize length = env()->GetStringLength(s);
                    std::u16string now(size_t(length), u'\0');
                    env()->GetStringRegion(s, 0, length, reinterpret_cast<jchar*>(now.data()));
                    std::lock_guard lock(g_mutex);
                    g_now = std::move(now);
                }
                g_reading = false;
            });
        std::lock_guard lock(g_mutex);
        const size_t same = size_t(std::mismatch(g_seen.begin(), g_seen.end(), g_now.begin(), g_now.end()).first - g_seen.begin());
        Typed typed;
        for (size_t i = same; i < g_seen.size(); ++i)
            typed.removed += (g_seen[i] & 0xFC00) != 0xDC00; // ein Emoji besteht aus zwei Teilen
        typed.added = g_now.substr(same);
        g_seen = g_now;
        return typed;
    }
}
