#pragma once

#include <chrono>
#include <cstdint>

namespace tagwerk {
	// Unix-Zeit in Mikrosekunden für die Bilder. Die Uhrzeit wird nur beim Start der Kamera gelesen, danach läuft es
	// gleichmäßig weiter: Stellt das System seine Uhr, springen die Zeiten der Bilder nicht mit.
	class Clock {
	   public:
		std::uint64_t now() const { return std::uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(start_time + (std::chrono::steady_clock::now() - start_tick)).count()); }

	   private:
		std::chrono::system_clock::duration start_time = std::chrono::system_clock::now().time_since_epoch();
		std::chrono::steady_clock::time_point start_tick = std::chrono::steady_clock::now();
	};
}  // namespace tagwerk
