#include "motion_graph.h"

#include <gtsam/base/Matrix.h>
#include <gtsam/linear/NoiseModel.h>
#include <gtsam/nonlinear/ISAM2.h>
#include <gtsam/nonlinear/NonlinearFactor.h>
#include <gtsam/nonlinear/NonlinearFactorGraph.h>
#include <gtsam/nonlinear/Values.h>

#include <algorithm>

#include "rules.h"

namespace tagwerk {
	namespace {
		// Eine Lage als vier Zahlen: Mitte und halbe Breite. Die Mitte wandert mit der Hand, die Breite und die Richtung
		// ändern sich nur langsam. Die Geschwindigkeit dazu sind auch vier Zahlen.
		gtsam::Vector4 numbers(const BarcodePlace& p) { return {p.x(), p.y(), (p.x2 - p.x1) / 2, (p.y2 - p.y1) / 2}; }
		BarcodePlace place(const gtsam::Vector4& n) { return {float(n[0] - n[2]), float(n[1] - n[3]), float(n[0] + n[2]), float(n[1] + n[3])}; }

		// Faktor "Bewegung": Zwischen zwei Bildern bleibt die Geschwindigkeit etwa gleich
		class Motion : public gtsam::NoiseModelFactorN<gtsam::Vector4, gtsam::Vector4, gtsam::Vector4, gtsam::Vector4> {
		   public:
			Motion(gtsam::Key place1, gtsam::Key speed1, gtsam::Key place2, gtsam::Key speed2, double time, double length)
			    : gtsam::NoiseModelFactorN<gtsam::Vector4, gtsam::Vector4, gtsam::Vector4, gtsam::Vector4>(noise(time, length), place1, speed1, place2, speed2), passed_time(time) {}

			gtsam::Vector evaluateError(const gtsam::Vector4& place1, const gtsam::Vector4& speed1, const gtsam::Vector4& place2, const gtsam::Vector4& speed2, gtsam::OptionalMatrixType byPlace1, gtsam::OptionalMatrixType bySpeed1,
			    gtsam::OptionalMatrixType byPlace2, gtsam::OptionalMatrixType bySpeed2) const override {
				const gtsam::Matrix4 one = gtsam::Matrix4::Identity(), none = gtsam::Matrix4::Zero();
				const auto set = [](gtsam::OptionalMatrixType to, const gtsam::Matrix4& top, const gtsam::Matrix4& bottom) {
					if (to) *to = (gtsam::Matrix(8, 4) << top, bottom).finished();
				};
				set(byPlace1, -one, none);
				set(bySpeed1, -passed_time * one, -one);
				set(byPlace2, one, none);
				set(bySpeed2, none, one);
				return (gtsam::Vector(8) << place2 - place1 - passed_time * speed1, speed2 - speed1).finished();
			}

		   private:
			// Zufällige Beschleunigung verschiebt mit der Zeit Lage und Geschwindigkeit, und zwar gemeinsam
			static gtsam::SharedNoiseModel noise(double t, double length) {
				const double hand = rules::motion::kShake * length, size = rules::motion::kShakeSize * length;
				const gtsam::Matrix4 shake = gtsam::Vector4(hand * hand, hand * hand, size * size, size * size).asDiagonal();
				gtsam::Matrix covariance(8, 8);
				covariance << shake * (t * t * t / 3), shake * (t * t / 2), shake * (t * t / 2), shake * t;
				return gtsam::noiseModel::Gaussian::Covariance(covariance);
			}
			const double passed_time;
		};
	}  // namespace

	// In so kurzer Zeit kann der Code nur ein Stück wandern
	bool MotionGraph::near(const BarcodePlace& expected, const BarcodePlace& seen, double passed) { return expected.step(seen) <= rules::motion::kJump + rules::motion::kJumpPerSecond * passed; }

	bool MotionGraph::add(const BarcodePlace& seen, bool exact, std::uint64_t timestamp) {
		const Measurement measurement{seen, double(seen.length()) * (exact ? rules::motion::kExact : rules::motion::kRough), timestamp};
		const double passed = i ? secondsBetween(last_seen.back().timestamp, timestamp) : 0;
		if (!i || passed > rules::motion::kPause) {
			process_once(measurement);
			return true;
		}
		if (!near(moved(timestamp), seen, passed)) {
			if (!possible_jump || !near(possible_jump->seen, seen, passed)) {
				possible_jump = measurement;  // ein Lesefehler oder ein anderes Produkt, das zeigt das nächste Bild
				return false;
			}
			process_once(Measurement(*possible_jump));  // bestätigt, ab dort neu
		}
		possible_jump.reset();
		process(measurement);
		if (strangers() >= rules::motion::kStrangers) {  // nicht die Messungen sind falsch, sondern die Bewegung
			const auto again = last_seen;
			process_once(again.front());
			for (std::size_t k = 1; k < again.size(); ++k) process(again[k]);
		}
		return true;
	}

	void MotionGraph::reset() {
		// Bei jedem Bild alles neu linearisieren, damit Ausreißer sofort weniger zählen
		// QR statt Cholesky: Bei zwei Bildern mit fast gleicher Zeit reicht dessen Genauigkeit nicht
		smoother = gtsam::IncrementalFixedLagSmoother(rules::motion::kSeconds, gtsam::ISAM2Params(gtsam::ISAM2GaussNewtonParams(), 0., 1, true, false, gtsam::ISAM2Params::QR));
		i = 0;
		last_seen.clear();
		possible_jump.reset();
	}

	void MotionGraph::process_once(const Measurement& measurement) {
		reset();
		t0 = measurement.timestamp;
		gtsam::NonlinearFactorGraph graph;
		gtsam::Values initial;
		initial.insert<gtsam::Vector4>(X(0), numbers(measurement.seen));
		initial.insert<gtsam::Vector4>(V(0), gtsam::Vector4::Zero());
		add_measurement_factors(graph, measurement);
		update(graph, initial, measurement);
	}

	void MotionGraph::process(Measurement measurement) {
		// Von hinten gelesen ist es derselbe Code
		const BarcodePlace &old = last_seen.back().seen, p = measurement.seen;
		if ((p.x2 - p.x1) * (old.x2 - old.x1) + (p.y2 - p.y1) * (old.y2 - old.y1) < 0) measurement.seen = {p.x2, p.y2, p.x1, p.y1};

		gtsam::NonlinearFactorGraph graph;
		gtsam::Values initial;
		initial.insert<gtsam::Vector4>(X(i), numbers(moved(measurement.timestamp)));
		initial.insert<gtsam::Vector4>(V(i), numbers(last_speed));
		graph.emplace_shared<Motion>(X(i - 1), V(i - 1), X(i), V(i), std::max(1e-3, secondsBetween(last_seen.back().timestamp, measurement.timestamp)), std::max(1.f, measurement.seen.length()));
		add_measurement_factors(graph, measurement);
		update(graph, initial, measurement);
	}

	void MotionGraph::add_measurement_factors(gtsam::NonlinearFactorGraph& graph, const Measurement& measurement) const {
		const double length = std::max(1.f, measurement.seen.length()), hand = rules::motion::kSpeed * length, size = rules::motion::kSpeedSize * length;
		// "gemessen": Was zu den anderen Bildern nicht passt, zählt weniger
		graph.addPrior<gtsam::Vector4>(X(i), numbers(measurement.seen), gtsam::noiseModel::Robust::Create(gtsam::noiseModel::mEstimator::Cauchy::Create(rules::motion::kOutlier), gtsam::noiseModel::Isotropic::Sigma(4, measurement.sigma)));
		// "Tempo"
		graph.addPrior<gtsam::Vector4>(V(i), gtsam::Vector4::Zero(), gtsam::noiseModel::Diagonal::Sigmas(gtsam::Vector4(hand, hand, size, size)));
	}

	void MotionGraph::update(const gtsam::NonlinearFactorGraph& graph, const gtsam::Values& initial, const Measurement& measurement) {
		const double t = secondsBetween(t0, measurement.timestamp);
		smoother.update(graph, initial, {{X(i), t}, {V(i), t}});
		for (int round = 1; round < rules::motion::kRounds; ++round) smoother.update();
		last_place = place(smoother.calculateEstimate<gtsam::Vector4>(X(i)));
		last_speed = place(smoother.calculateEstimate<gtsam::Vector4>(V(i)));
		++i;
		last_seen.push_back(measurement);
		if (last_seen.size() > std::size_t(rules::motion::kStrangers)) last_seen.pop_front();
	}

	int MotionGraph::strangers() const {
		int count = 0;
		for (std::size_t back = 1; back <= last_seen.size(); ++back, ++count) {
			const Measurement& m = last_seen[last_seen.size() - back];
			if (!smoother.timestamps().contains(X(i - back))) break;  // schon herausgefallen
			if ((smoother.calculateEstimate<gtsam::Vector4>(X(i - back)) - numbers(m.seen)).norm() <= rules::motion::kOutlier * m.sigma) break;
		}
		return count;
	}

	BarcodePlace MotionGraph::moved(std::uint64_t timestamp) const {
		BarcodePlace out = last_speed * float(secondsBetween(last_seen.back().timestamp, timestamp));
		return out += last_place;
	}

	BarcodePlace MotionGraph::at(std::uint64_t timestamp) const { return possible_jump ? possible_jump->seen : i ? moved(timestamp) : BarcodePlace{}; }
}  // namespace tagwerk
