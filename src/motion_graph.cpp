#include "motion_graph.h"

#include <gtsam/base/Matrix.h>
#include <gtsam/inference/Symbol.h>
#include <gtsam/linear/NoiseModel.h>
#include <gtsam/nonlinear/GaussNewtonOptimizer.h>
#include <gtsam/nonlinear/NonlinearFactor.h>
#include <gtsam/nonlinear/NonlinearFactorGraph.h>
#include <gtsam/nonlinear/PriorFactor.h>
#include <gtsam/nonlinear/Values.h>

#include <algorithm>

#include "rules.h"

namespace tagwerk {
	namespace {
		// Eine Lage als vier Zahlen: Mitte und halbe Breite. Die Mitte wandert mit der Hand, die Breite und die Richtung
		// ändern sich nur langsam. Die Geschwindigkeit dazu sind auch vier Zahlen.
		gtsam::Vector4 numbers(const BarcodePlace& p) { return {p.x(), p.y(), (p.x2 - p.x1) / 2, (p.y2 - p.y1) / 2}; }
		BarcodePlace place(const gtsam::Vector4& n) { return {float(n[0] - n[2]), float(n[1] - n[3]), float(n[0] + n[2]), float(n[1] + n[3])}; }

		gtsam::Key placeKey(std::size_t i) { return gtsam::Symbol('p', i); }
		gtsam::Key speedKey(std::size_t i) { return gtsam::Symbol('v', i); }

		// Faktor "Bewegung": Zwischen zwei Bildern bleibt die Geschwindigkeit etwa gleich
		class Motion : public gtsam::NoiseModelFactorN<gtsam::Vector4, gtsam::Vector4, gtsam::Vector4, gtsam::Vector4> {
		   public:
			Motion(std::size_t i, double time, double length)
			    : gtsam::NoiseModelFactorN<gtsam::Vector4, gtsam::Vector4, gtsam::Vector4, gtsam::Vector4>(noise(time, length), placeKey(i), speedKey(i), placeKey(i + 1), speedKey(i + 1)), passed_time(time) {}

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
		const Node node{seen, double(seen.length()) * (exact ? rules::motion::kExact : rules::motion::kRough), timestamp};
		const double passed = nodes.empty() ? 0 : secondsBetween(nodes.back().timestamp, timestamp);
		if (passed > rules::motion::kPause) {
			nodes.clear();
			possible_jump.reset();
		}
		if (!nodes.empty() && !near(moved(timestamp), seen, passed)) {
			if (!possible_jump || !near(possible_jump->seen, seen, passed)) {
				possible_jump = node;  // ein Lesefehler oder ein anderes Produkt, das zeigt das nächste Bild
				return false;
			}
			nodes = {*possible_jump};  // bestätigt, ab dort neu
		}
		possible_jump.reset();
		append(node);
		solve();
		if (stranger_count >= rules::motion::kStrangers)  // nicht die Messungen sind falsch, sondern die Bewegung
		{
			nodes.erase(nodes.begin(), nodes.end() - rules::motion::kStrangers);
			solve();
		}
		return true;
	}

	void MotionGraph::append(Node node) {
		if (!nodes.empty())  // von hinten gelesen ist es derselbe Code
		{
			const BarcodePlace &old = nodes.back().seen, p = node.seen;
			if ((p.x2 - p.x1) * (old.x2 - old.x1) + (p.y2 - p.y1) * (old.y2 - old.y1) < 0) node.seen = {p.x2, p.y2, p.x1, p.y1};
		}
		nodes.push_back(node);
		if (nodes.size() > rules::motion::kPictures) nodes.pop_front();
	}

	void MotionGraph::solve() {
		const double length = std::max(1.f, nodes.back().seen.length());
		const double hand = rules::motion::kSpeed * length, size = rules::motion::kSpeedSize * length;
		const auto usual = gtsam::noiseModel::Diagonal::Sigmas(gtsam::Vector4(hand, hand, size, size));
		const auto outlier = gtsam::noiseModel::mEstimator::Cauchy::Create(rules::motion::kOutlier);

		gtsam::NonlinearFactorGraph graph;
		gtsam::Values start;
		for (std::size_t i = 0; i < nodes.size(); ++i) {
			const gtsam::Vector4 seen = numbers(nodes[i].seen), still = gtsam::Vector4::Zero();
			// "gemessen": Was zu den anderen Bildern nicht passt, zählt weniger
			graph.addPrior<gtsam::Vector4>(placeKey(i), seen, gtsam::noiseModel::Robust::Create(outlier, gtsam::noiseModel::Isotropic::Sigma(4, nodes[i].sigma)));
			// "Tempo"
			graph.addPrior<gtsam::Vector4>(speedKey(i), still, usual);
			if (i + 1 < nodes.size()) graph.emplace_shared<Motion>(i, std::max(1e-3, secondsBetween(nodes[i].timestamp, nodes[i + 1].timestamp)), length);
			start.insert<gtsam::Vector4>(placeKey(i), seen);
			start.insert<gtsam::Vector4>(speedKey(i), still);
		}
		gtsam::GaussNewtonParams params;
		params.setMaxIterations(rules::motion::kRounds);
		const gtsam::Values best = gtsam::GaussNewtonOptimizer(graph, start, params).optimize();
		const std::size_t last = nodes.size() - 1;
		last_place = place(best.at<gtsam::Vector4>(placeKey(last)));
		last_speed = place(best.at<gtsam::Vector4>(speedKey(last)));
		stranger_count = 0;
		for (std::size_t i = nodes.size(); i-- > 0; ++stranger_count)
			if ((best.at<gtsam::Vector4>(placeKey(i)) - numbers(nodes[i].seen)).norm() <= rules::motion::kOutlier * nodes[i].sigma) break;
	}

	BarcodePlace MotionGraph::moved(std::uint64_t timestamp) const {
		BarcodePlace out = last_speed * float(secondsBetween(nodes.back().timestamp, timestamp));
		return out += last_place;
	}

	BarcodePlace MotionGraph::at(std::uint64_t timestamp) const { return possible_jump ? possible_jump->seen : nodes.empty() ? BarcodePlace{} : moved(timestamp); }
}  // namespace tagwerk
