#pragma once

#include <gtsam/inference/Symbol.h>
#include <gtsam/nonlinear/IncrementalFixedLagSmoother.h>

#include <deque>
#include <optional>

#include "barcode.h"

namespace tagwerk {
	// Schätzt aus den letzten Bildern gemeinsam, wo der Code ist und wie er sich bewegt: ein Faktorgraph mit GTSAM, aufgebaut wie
	// die iSAM2FixedLag-Klassen in permatracks. Er läuft weiter: Jedes Bild kommt nur dazu, und was älter als das Zeitfenster ist,
	// fällt heraus. Sein Wissen bleibt dabei erhalten.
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
		struct Measurement {
			BarcodePlace seen;
			double sigma;  // Bildpunkte, um die sie danebenliegen darf
			std::uint64_t timestamp;
		};
		static gtsam::Key X(std::size_t i) { return gtsam::Symbol('x', i); }  // Lage in Bild i
		static gtsam::Key V(std::size_t i) { return gtsam::Symbol('v', i); }  // Geschwindigkeit

		static bool near(const BarcodePlace& expected, const BarcodePlace& seen, double passed);
		BarcodePlace moved(std::uint64_t timestamp) const;  // vom letzten Bild mit seiner Geschwindigkeit weiterbewegt

		void reset();
		void process_once(const Measurement& measurement);  // fängt neu an
		void process(Measurement measurement);              // das nächste Bild, nur nach process_once
		void add_measurement_factors(gtsam::NonlinearFactorGraph& graph, const Measurement& measurement) const;
		void update(const gtsam::NonlinearFactorGraph& graph, const gtsam::Values& initial, const Measurement& measurement);
		int strangers() const;  // so viele der letzten Messungen passen nicht zur Bewegung

		gtsam::IncrementalFixedLagSmoother smoother;
		std::uint64_t t0 = 0;
		std::size_t i = 0;                         // so viele Bilder seit dem Anfang
		std::deque<Measurement> last_seen;         // die letzten, zum Neuanfangen
		std::optional<Measurement> possible_jump;  // ganz woanders gesehen, noch nicht bestätigt
		BarcodePlace last_place, last_speed;       // letztes Bild, Geschwindigkeit in Bildpunkten je Sekunde
	};
}  // namespace tagwerk
