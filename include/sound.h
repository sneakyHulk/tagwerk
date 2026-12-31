#pragma once

namespace tagwerk {
	enum class Sound {
		Go,      // Satz fängt an
		Switch,  // Seite wechseln
		Pause,   // Satz fertig, Pause
		Count,   // letzte drei Sekunden vor dem Satz
		Done     // Session geschafft
	};
	bool playSound(Sound sound);  // kehrt sofort zurück. false: kein Ton. Je System eine Datei in src/sound
}  // namespace tagwerk
