#include "android.h"

#include "../providers.h"
#include "log.h"

#include <cstdarg>

namespace fett::android
{
    ANativeActivity* activity = nullptr;

    JNIEnv* env()
    {
        struct Attached
        {
            JNIEnv* env = nullptr;
            bool own = false;
            Attached()
            {
                if (activity->vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK)
                    own = activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK;
            }
            ~Attached()
            {
                if (own)
                    activity->vm->DetachCurrentThread();
            }
        };
        thread_local Attached attached;
        return attached.env;
    }

    bool failed()
    {
        if (!env()->ExceptionCheck())
            return false;
        env()->ExceptionDescribe();
        env()->ExceptionClear();
        return true;
    }

    namespace
    {
        jmethodID methodOf(jobject on, const char* method, const char* signature)
        {
            if (!on)
                return nullptr;
            const jclass cls = env()->GetObjectClass(on);
            const jmethodID id = env()->GetMethodID(cls, method, signature);
            env()->DeleteLocalRef(cls);
            return failed() ? nullptr : id;
        }
    }

    jobject object(jobject on, const char* method, const char* signature, ...)
    {
        const jmethodID id = methodOf(on, method, signature);
        if (!id)
            return nullptr;
        va_list args;
        va_start(args, signature);
        const jobject result = env()->CallObjectMethodV(on, id, args);
        va_end(args);
        return failed() ? nullptr : result;
    }

    bool truth(jobject on, const char* method, const char* signature, ...)
    {
        const jmethodID id = methodOf(on, method, signature);
        if (!id)
            return false;
        va_list args;
        va_start(args, signature);
        const bool result = env()->CallBooleanMethodV(on, id, args);
        va_end(args);
        return !failed() && result;
    }

    int number(jobject on, const char* method, const char* signature, ...)
    {
        const jmethodID id = methodOf(on, method, signature);
        if (!id)
            return 0;
        va_list args;
        va_start(args, signature);
        const int result = env()->CallIntMethodV(on, id, args);
        va_end(args);
        return failed() ? 0 : result;
    }

    jobject fromClass(const char* cls, const char* method, const char* signature, ...)
    {
        const jclass c = env()->FindClass(cls);
        const jmethodID id = c ? env()->GetStaticMethodID(c, method, signature) : nullptr;
        if (failed() || !id)
            return nullptr;
        va_list args;
        va_start(args, signature);
        const jobject result = env()->CallStaticObjectMethodV(c, id, args);
        va_end(args);
        return failed() ? nullptr : result;
    }
}

namespace fett::provider
{
    std::string device() { return "Fett auf dem Handy"; }

    void openBrowser(const std::string& url)
    {
        using namespace android;
        const Scope scope;
        JNIEnv* e = env();
        const jobject address = fromClass("android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;", e->NewStringUTF(url.c_str()));
        const jclass intent = e->FindClass("android/content/Intent");
        const jobject view = e->NewObject(intent, e->GetMethodID(intent, "<init>", "(Ljava/lang/String;Landroid/net/Uri;)V"),
                                          e->NewStringUTF("android.intent.action.VIEW"), address);
        if (failed())
            return;
        const jclass cls = e->GetObjectClass(activity->clazz);
        e->CallVoidMethod(activity->clazz, e->GetMethodID(cls, "startActivity", "(Landroid/content/Intent;)V"), view);
        if (failed())
            logLine("Der Browser lässt sich nicht öffnen");
    }
}
