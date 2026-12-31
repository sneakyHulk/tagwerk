#pragma once

#include <android/native_activity.h>
#include <jni.h>

#include <string>

// Was die Android-Dateien gemeinsam brauchen. Android bietet manches nur über seine Java-Schnittstelle an,
// deshalb wird es von hier aus C++ aufgerufen.
namespace tagwerk::android {
	extern ANativeActivity* activity;  // setzt main_android.cpp
	JNIEnv* env();                     // für den laufenden Thread

	// Ruft eine Methode auf. Bei einem Fehler in Android: 0 oder leer, der Fehler ist dann erledigt.
	jobject object(jobject on, const char* method, const char* signature, ...);
	bool truth(jobject on, const char* method, const char* signature, ...);
	int number(jobject on, const char* method, const char* signature, ...);
	jobject fromClass(const char* cls, const char* method, const char* signature, ...);  // statische Methode
	bool failed();                                                                       // gab es gerade einen Fehler?

	// Gibt alle hier geholten Java-Objekte am Ende wieder frei
	struct Scope {
		Scope() { env()->PushLocalFrame(32); }
		~Scope() { env()->PopLocalFrame(nullptr); }
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;
	};
}  // namespace tagwerk::android
