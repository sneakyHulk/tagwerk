#pragma once

#include <string>
#include <vector>

namespace tagwerk {
	// Schreibt Zeilen mit Zeitstempel in eine Datei. Vor openLog() passiert nichts, zum Beispiel in den Tests.
	// Ab 1 MB wird die Datei zu "…-alt.txt" und eine neue begonnen.
	void openLog(const std::string& path);
	void logLine(const std::string& text);  // aus jedem Thread erlaubt
	std::vector<std::string> lastLogLines(size_t count);
	// Hält auch Abstürze im Log fest, danach läuft die normale Absturzbehandlung des Systems weiter.
	void logCrashes();
}  // namespace tagwerk
