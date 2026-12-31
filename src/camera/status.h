#pragma once

#include <atomic>

#include "camera.h"

namespace tagwerk {
	// Zustand der Kamera und der wievielte Start er ist, beides in einem Atomic. Jedes start() und stop() macht Rückmeldungen
	// von vorher ungültig, auch wenn sie gerade aus einem anderen Thread kommen.
	class CameraStatus {
	   public:
		// Neuer Start oder Stopp, liefert seine Nummer
		int next(Camera::State state) {
			Value old = number_and_state.load();
			while (!number_and_state.compare_exchange_weak(old, {old.number + 1, state}));
			return old.number + 1;
		}
		// false: Inzwischen gilt etwas anderes. changed: Der Zustand war vorher ein anderer.
		bool set(int number, Camera::State state, bool* changed = nullptr) {
			Value old = number_and_state.load();
			do
				if (old.number != number) return false;
			while (!number_and_state.compare_exchange_weak(old, {number, state}));
			if (changed) *changed = old.state != state;
			return true;
		}
		bool current(int number) const { return number_and_state.load().number == number; }
		Camera::State state() const { return number_and_state.load().state; }

	   private:
		struct Value {
			int number = 0;
			Camera::State state = Camera::State::Off;
		};
		static_assert(std::atomic<Value>::is_always_lock_free);
		std::atomic<Value> number_and_state{Value{}};
	};
}  // namespace tagwerk
