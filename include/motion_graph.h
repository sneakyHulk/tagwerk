#pragma once

#include <deque>
#include <optional>

#include "barcode.h"

namespace tagwerk {
	// Schätzt aus den letzten Bildern gemeinsam, wo der Code ist und wie er sich bewegt: ein Faktorgraph,
	// gelöst mit GTSAM.
	//
	//   gemessen    gemessen    gemessen
	//      │           │           │
	//    Bild 1 ───── Bild 2 ───── Bild 3 ┄┄┄ nächstes Bild
	//          Bewegung    Bewegung
	//
	// Jedes Bild ist ein Knoten: Lage des Codes und ihre Geschwindigkeit. Drei Arten von Faktoren halten sie zusammen:
	//   gemessen   die Lage passt zu dem, was im Bild zu sehen war
	//   Bewegung   von Bild zu Bild geht es etwa gleich schnell weiter, je länger dazwischen, desto weniger sicher
	//   Tempo      schneller als üblich bewegt sich eine Packung selten
	// Gesucht sind die Werte, die allen Faktoren zusammen am besten passen. Messungen, die zu den anderen nicht passen, zählen
	// kaum. Wie sehr was zählt, steht in rules::motion.
	//
	// Neu angefangen wird, wenn die bisherige Bewegung nichts mehr aussagt:
	//   nach einer Pause ohne Code
	//   wenn der Code zweimal an derselben, ganz anderen Stelle ist, zum Beispiel bei einem anderen Produkt
	//   wenn mehrere Messungen hintereinander nicht zur Bewegung passen, zum Beispiel nach einem Ruck
	class MotionGraph {
	   public:
		// exact: Die Streifen sind ausgemessen. Sonst ist nur bekannt, wo zxing sie irgendwo gekreuzt hat.
		// false: Er ist ganz woanders als erwartet. Das zählt erst, wenn die nächste Messung es bestätigt.
		bool add(const BarcodePlace& seen, bool exact, std::uint64_t timestamp);
		BarcodePlace at(std::uint64_t timestamp) const;  // wo als Nächstes zu suchen ist

	   private:
		struct Node {
			BarcodePlace seen;
			double sigma;  // Bildpunkte, um die die Messung danebenliegen darf
			std::uint64_t timestamp;
		};
		static bool near(const BarcodePlace& expected, const BarcodePlace& seen, double passed);
		BarcodePlace moved(std::uint64_t timestamp) const;  // letzter Knoten, mit seiner Geschwindigkeit weiterbewegt
		void append(Node node);
		void solve();

		std::deque<Node> nodes;
		std::optional<Node> possible_jump;    // ganz woanders gesehen, noch nicht bestätigt
		int stranger_count = 0;               // so viele der letzten Messungen passen nicht zur Bewegung
		BarcodePlace last_place, last_speed;  // letzter Knoten, Geschwindigkeit in Bildpunkten je Sekunde
	};
}  // namespace tagwerk
