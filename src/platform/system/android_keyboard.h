#pragma once

#include <android/native_activity.h>

#include <functional>
#include <string>

// Die Bildschirmtastatur. Umlaute, Emojis und den Ziffernblock gibt Android nur einem eigenen Textfeld,
// deshalb liegt ein unsichtbares hinter der App. Was dort eingetippt wird, bekommt ImGui.
namespace tagwerk::android
{
    void openKeyboardField(ANativeActivity* activity); // im Haupt-Thread, bevor die App startet
    void runOnMain(std::function<void()> work);        // Android erlaubt das Textfeld nur im Haupt-Thread

    void showKeyboard(bool numbers);
    void hideKeyboard();

    struct Typed
    {
        int removed = 0;       // so viele Zeichen vom Ende sind weg
        std::u16string added;  // das kam danach dazu
    };
    Typed takeTyped(); // in jedem Bild
}
