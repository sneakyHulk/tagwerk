#pragma once

#include <imgui.h>

#include <memory>
#include <string>

// Es gibt zwei Apps für Android, Tagwerk und Scan-Test. Fenster, Finger und Tastatur macht für beide main_android.cpp,
// was darin zu sehen ist, liefert die App.
namespace tagwerk::android {
	class App {
	   public:
		virtual ~App() = default;
		virtual void draw() = 0;
		virtual bool animating() const = 0;  // ständig neu zeichnen, der Bildschirm bleibt an
		virtual void pause() = 0;            // nicht mehr zu sehen, kommt immer wieder, solange das so ist
		virtual void finish() {}             // letzte Gelegenheit vor dem Ende
	};
	struct Start {
		ImFont *regular = nullptr, *bold = nullptr;
		std::string folder;  // eigene Daten, da kommt sonst keiner dran
		std::string shared;  // auch vom Mac aus zu erreichen
	};
	std::unique_ptr<App> openApp(Start start);  // steht in jeder der beiden Apps
}  // namespace tagwerk::android
