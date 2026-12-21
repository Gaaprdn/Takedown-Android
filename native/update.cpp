// The options menu's update check: on Android Street2Activity asks GitHub and shows the answer in a dialog of its
// own; a PC build is built from source, so the releases page opens in the browser
#ifdef __ANDROID__
#include <jni.h>
#endif

#include <atomic>
#include <string>

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

namespace host {

#ifdef __ANDROID__
// a no-argument void method of the activity; any thread, SDL attaches it to the VM
static void CallActivity(const char* name) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, name, "()V");
    if (m) env->CallVoidMethod(activity, m);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
}

// vibrate(ms, amplitude) of the activity; ms 0 stops it
void Vibrate(int ms, int amplitude) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, "vibrate", "(II)V");
    if (m) env->CallVoidMethod(activity, m, jint(ms), jint(amplitude));
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
}

void CheckForUpdates() { CallActivity("checkForUpdates"); }
void ReportBug() { CallActivity("reportBug"); }
void PickThemeAttack() { CallActivity("pickThemeAttack"); }  // 0.2.7: THEME CUSTOM, the gallery picker
void PickThemeDefend() { CallActivity("pickThemeDefend"); }
void PickThemeDpad() { CallActivity("pickThemeDpad"); }
void DownloadThemeExample() { CallActivity("downloadThemeExample"); }  // the three example pictures into Downloads
void GameStuck(bool stuck) { CallActivity(stuck ? "gameStuck" : "gameUnstuck"); }

// 0.2.8: showNativeMessage(title, text, yes, no) of the activity, answered through nativeMessageAnswered below
static std::atomic<int> g_answer{-1};

void SetAnswer(int a) { g_answer.store(a); }

bool Message(const std::string& title, const std::string& text, const std::string& yes, const std::string& no) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return true;
    g_answer.store(-1);
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, "showNativeMessage",
                                   "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
    if (m) {
        jstring a = env->NewStringUTF(title.c_str()), b = env->NewStringUTF(text.c_str()),
                c = env->NewStringUTF(yes.c_str()), d = env->NewStringUTF(no.c_str());
        env->CallVoidMethod(activity, m, a, b, c, d);
        env->DeleteLocalRef(a);
        env->DeleteLocalRef(b);
        env->DeleteLocalRef(c);
        env->DeleteLocalRef(d);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    if (!m) return true;
    while (g_answer.load() < 0) {
        SDL_Event e;
        while (SDL_PollEvent(&e))
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_TERMINATING) std::_Exit(0);
        SDL_Delay(50);
    }
    return g_answer.load() == 1;
}
#else
void CheckForUpdates() {}  // no update page
void ReportBug() {}        // no report on a PC build
void PickThemeAttack() {}  // no gallery picker on a PC build (put cl_*.png and cld_*.png in custom_theme/ by hand)
void PickThemeDefend() {}
void PickThemeDpad() {}  // (cl_dpad.png too)
void DownloadThemeExample() {}
void GameStuck(bool) {}
bool Message(const std::string& title, const std::string& text, const std::string&, const std::string&) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), text.c_str(), nullptr);
    return true;
}
void Vibrate(int, int) {}
#endif

}  // namespace host

#ifdef __ANDROID__
// Street2Activity: the player answered the message (1 = the first button)
extern "C" JNIEXPORT void JNICALL Java_Recomp_PrdnID_FifaStreet2_Street2Activity_nativeMessageAnswered(JNIEnv*, jclass,
                                                                                                         jboolean yes) {
    host::SetAnswer(yes ? 1 : 0);
}
#endif
