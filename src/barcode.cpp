#include "barcode.h"

#include <ZXing/ReadBarcode.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <map>
#include <numeric>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "motion_graph.h"
#include "rules.h"

// Zuerst liest zxing-cpp, das ist schnell und kommt mit allen klaren Codes zurecht. Findet es nichts, folgt der eigene
// Weg für unscharfe und kleine Codes: Von 215 Fotos ohne Autofokus (Artelab) las zxing 34, beide zusammen 157.
//
// Gelesen wird an gestreiften Stellen auf vielen Linien. Auf jeder wird aus den Kanten zwischen hell und dunkel der Code gelesen. Ist er dafür zu
// unscharf, wird für jede Stelle festgehalten, wie gut jede Ziffer passt. Diese Werte zählt BarcodeReader über mehrere
// Bilder zusammen und sucht die Nummer mit passender Prüfziffer, die alle Bilder am besten erklärt.
//
// Alle Grenzwerte und die Entscheidung, wann eine Nummer sicher ist, stehen in rules.h.
namespace tagwerk {
	namespace {
		// Breiten der vier Streifen einer Ziffer, zusammen 7 Einheiten. Links beginnt sie hell.
		// G ist R rückwärts, R hat dieselben Breiten wie L.
		constexpr int kDigits[10][4]{{3, 2, 1, 1}, {2, 2, 2, 1}, {2, 1, 2, 2}, {1, 4, 1, 1}, {1, 1, 3, 2}, {1, 2, 3, 1}, {1, 1, 1, 4}, {1, 3, 1, 2}, {1, 2, 1, 3}, {3, 1, 1, 2}};
		// Welche der sechs linken Ziffern nach G geschrieben sind, ergibt die erste Ziffer
		constexpr int kFirst[10]{0b000000, 0b001011, 0b001101, 0b001110, 0b010011, 0b011001, 0b011100, 0b010101, 0b010110, 0b011010};

		struct Digit {
			int value = -1;
			bool g = false;
		};

		Digit digitAt(const float* w, bool leftSide) {
			const float sum = w[0] + w[1] + w[2] + w[3];
			if (sum <= 0) return {};
			float best = 99, second = 99;
			Digit out;
			for (int d = 0; d < 10; ++d)
				for (int g = 0; g < (leftSide ? 2 : 1); ++g) {
					float off = 0;
					for (int i = 0; i < 4; ++i) off += std::abs(w[i] * 7 / sum - float(kDigits[d][g ? 3 - i : i]));
					if (off < best) {
						second = best;
						best = off;
						out = {d, g == 1};
					} else
						second = std::min(second, off);
				}
			return best <= rules::sharp::kWorst && second - best >= rules::sharp::kLead ? out : Digit{};
		}

		bool checked(const std::string& code) {
			int sum = 0;
			for (size_t i = 0; i < code.size(); ++i) sum += (code[code.size() - 1 - i] - '0') * (i % 2 ? 3 : 1);
			return sum % 10 == 0;
		}

		// runs: Breiten abwechselnd dunkel und hell, das erste ist der erste dunkle Rand des Codes
		std::string decode(const float* runs, int half) {
			const int count = half * 8 + 11;  // 3 Rand, half Ziffern, 5 Mitte, half Ziffern, 3 Rand
			float total = 0;
			for (int i = 0; i < count; ++i) total += runs[i];
			const float unit = total / float(half * 14 + 11);
			if (unit < rules::sharp::kUnit) return {};
			const int middle = 3 + half * 4, end = count - 3;
			// Unschärfe und Druck machen alle dunklen Streifen gleich viel zu breit oder zu schmal. Die Ränder zeigen, wie viel.
			float dark = 0, light = 0;
			for (const int i : {0, 2, middle + 1, middle + 3, end, end + 2}) dark += runs[i] / 6;
			for (const int i : {1, middle, middle + 2, middle + 4, end + 1}) light += runs[i] / 5;
			const float extra = std::clamp((dark - light) / 2, -rules::sharp::kThicker * unit, rules::sharp::kThicker * unit);
			const auto width = [&](int i) { return runs[i] + (i % 2 ? extra : -extra); };
			for (const int i : {0, 1, 2, middle, middle + 1, middle + 2, middle + 3, middle + 4, end, end + 1, end + 2})
				if (const float w = width(i); w < rules::sharp::kBorderLeast * unit || w > rules::sharp::kBorderMost * unit) return {};
			std::string code;
			int pattern = 0;
			for (int d = 0; d < half * 2; ++d) {
				const int at = 3 + d * 4 + (d >= half ? 5 : 0);
				const float w[4]{width(at), width(at + 1), width(at + 2), width(at + 3)};
				const float sum = w[0] + w[1] + w[2] + w[3];
				if (sum < rules::sharp::kDigitLeast * unit || sum > rules::sharp::kDigitMost * unit) return {};
				const Digit digit = digitAt(w, d < half);
				if (digit.value < 0) return {};
				code += char('0' + digit.value);
				if (d < half) pattern = pattern * 2 + digit.g;
			}
			if (half == 4) return pattern == 0 && checked(code) ? code : "";
			for (int first = 0; first < 10; ++first)
				if (kFirst[first] == pattern) {
					code.insert(code.begin(), char('0' + first));
					return checked(code) ? code : "";
				}
			return {};
		}

		// Zieht verwaschene Kanten wieder auseinander: jeder Punkt minus das, was seine Nachbarn hineinstreuen
		void sharpen(const std::vector<float>& in, float amount, int far, std::vector<float>& out) {
			out = in;
			for (int i = far; i + far < int(in.size()); ++i) out[size_t(i)] = in[size_t(i)] + amount * (in[size_t(i)] - (in[size_t(i - far)] + in[size_t(i + far)]) / 2);
		}

		// Kleinster oder größter Wert höchstens reach neben jedem Punkt. Erst über 2 Punkte, daraus über 4, dann 8 und so weiter.
		// Das sind wenige einfache Durchgänge, bei denen der Prozessor viele Punkte auf einmal rechnet.
		template <class Better>
		void extremes(const std::vector<float>& in, int reach, float outside, Better better, std::vector<float>& out) {
			const size_t n = in.size(), side = size_t(reach), window = 2 * side + 1;
			out.assign(n + 2 * side, outside);
			std::copy(in.begin(), in.end(), out.begin() + reach);
			float* p = out.data();
			size_t span = 1, count = out.size();
			for (; span * 2 <= window; span *= 2) {
				count -= span;
				for (size_t i = 0; i < count; ++i) p[i] = better(p[i], p[i + span]);
			}
			for (size_t i = 0; i < n; ++i) p[i] = better(p[i], p[i + window - span]);
		}

		// Streifenbreiten einer Linie, auf Bruchteile eines Bildpunkts genau. Das erste Element ist hell.
		void runsOf(const std::vector<float>& line, int reach, std::vector<float>& runs) {
			runs.clear();
			const int n = int(line.size());
			// Schwelle: Mitte zwischen dem hellsten und dem dunkelsten Punkt der Umgebung, so stören Schatten nicht
			static thread_local std::vector<float> low, high, off;
			extremes(line, reach, 1e9f, [](float a, float b) { return b < a ? b : a; }, low);
			extremes(line, reach, -1e9f, [](float a, float b) { return b > a ? b : a; }, high);
			off.resize(size_t(n));                                                                                                                 // Abstand zur Schwelle, darunter ist es dunkel
			for (size_t i = 0; i < size_t(n); ++i) off[i] = line[i] - (high[i] - low[i] < rules::sharp::kContrast ? -1 : (low[i] + high[i]) / 2);  // -1: einfarbig, gilt als hell

			bool dark = false;
			float from = 0;
			for (int i = 1; i < n; ++i) {
				const float a = off[size_t(i - 1)], b = off[size_t(i)];
				if ((b < 0) == dark) continue;
				const float at = float(i - 1) + std::clamp(a == b ? .5f : a / (a - b), 0.f, 1.f);
				runs.push_back(at - from);
				from = at;
				dark = !dark;
			}
			runs.push_back(float(n) - from);
		}
	}  // namespace

	namespace {
		// Für unscharfe Codes: Jede Ziffer wird als Ganzes mit ebenso unscharfen Mustern verglichen.
		constexpr int kFine = 4, kSamples = 7 * kFine;  // Messpunkte je Einheit und je Ziffer
		constexpr size_t kLooks = std::size(rules::blurred::kBlur) * std::size(rules::blurred::kThick);

		// Zieht den Mittelwert ab und bringt alles auf die Länge 1. Danach ist die Ähnlichkeit einfach das Produkt.
		bool normal(std::array<float, kSamples>& s) {
			float mean = 0, size = 0;
			for (const float v : s) mean += v / kSamples;
			for (float& v : s) size += (v - mean) * (v - mean);
			size = std::sqrt(size);
			for (float& v : s) v = size > 0 ? (v - mean) / size : 0;
			return size > 0;
		}

		struct Shapes {
			std::array<float, kSamples> left[kLooks][20], right[kLooks][10];  // links: erst L, dann G
			Shapes() {
				for (size_t b = 0; b < kLooks; ++b)
					for (int k = 0; k < 30; ++k) {
						// Links kommt vor jeder Ziffer ein dunkler Streifen und danach ein heller, rechts umgekehrt
						const bool atRight = k >= 20;
						const int* widths = kDigits[k % 10];
						std::array<float, kSamples> s{};
						for (int i = 0; i < kSamples; ++i) {
							const float x = (float(i) + .5f) / kFine;
							const auto below = [&](float edge) { return .5f * (1 + std::erf((x - edge) / (rules::blurred::kBlur[b % std::size(rules::blurred::kBlur)] * 1.41421f))); };
							float value = atRight ? 1 : 0, sign = atRight ? -1 : 1, edge = 0;
							for (int j = 0; j <= 4; ++j) {
								value += sign * below(edge + sign * rules::blurred::kThick[b / std::size(rules::blurred::kBlur)] / 2);  // sign > 0: von dunkel nach hell
								sign = -sign;
								if (j < 4) edge += float(widths[k / 10 == 1 ? 3 - j : j]);
							}
							s[size_t(i)] = value;
						}
						normal(s);
						(atRight ? right[b][k - 20] : left[b][k]) = s;
					}
			}
		};

		// Wie ähnlich eine Stelle des Bilds jeder möglichen Ziffer ist: links 0-9 nach L und 10-19 nach G, rechts nur 0-9
		struct Reading {
			BarcodePlace place;
			int half = 6;
			float quality = 0;  // Mittel über die jeweils ähnlichste Ziffer
			std::array<std::array<float, 20>, 12> like{};
		};

		// Vergleicht alles zwischen zwei Rändern mit den Mustern und behält in best die Lesart, die am besten passt.
		// b: welche Unschärfe und Streifenbreite. Liefert, ob es besser wurde.
		bool compare(const std::vector<float>& line, float from, float to, int half, size_t b, Reading& best) {
			static const Shapes shapes;
			const float unit = (to - from) / float(half * 14 + 11);
			Reading now;
			now.half = half;
			float drift = 0;  // gekrümmte Packungen verschieben die Ziffern etwas
			int d = 0;
			for (; d < half * 2; ++d) {
				const float at = from + unit * float(3 + d * 7 + (d >= half ? 5 : 0));
				auto& like = now.like[size_t(d)];
				like.fill(-1);
				float top = -1, shift = 0;
				for (int step = -rules::blurred::kShifts; step <= rules::blurred::kShifts; ++step) {
					const float move = drift + float(step) * rules::blurred::kShift;
					std::array<float, kSamples> s;
					for (int i = 0; i < kSamples; ++i) {
						const float x = std::clamp(at + unit * (move + (float(i) + .5f) / kFine) - .5f, 0.f, float(line.size()) - 2);
						const size_t xi = size_t(x);
						s[size_t(i)] = line[xi] + (line[xi + 1] - line[xi]) * (x - float(xi));
					}
					if (!normal(s)) continue;
					for (int k = 0; k < (d < half ? 20 : 10); ++k) {
						const std::array<float, kSamples>& t = d < half ? shapes.left[b][k] : shapes.right[b][k];
						std::array<float, 4> part{};  // vier Summen nebeneinander rechnet der Prozessor auf einmal
						for (size_t i = 0; i < kSamples; i += 4)
							for (size_t j = 0; j < 4; ++j) part[j] += s[i + j] * t[i + j];
						const float sum = part[0] + part[1] + part[2] + part[3];
						like[size_t(k)] = std::max(like[size_t(k)], sum);
						if (sum > top) {
							top = sum;
							shift = move;
						}
					}
				}
				if (top < rules::blurred::kPoor) break;
				now.quality += top / float(half * 2);
				if (now.quality + float(half * 2 - 1 - d) / float(half * 2) < best.quality - 1e-4f)  // kann nicht mehr besser werden
					break;
				drift = std::clamp(shift, -rules::blurred::kDrift, rules::blurred::kDrift);
			}
			if (d < half * 2 || now.quality <= best.quality) return false;
			best = now;
			return true;
		}

		// Eine Linie im Bild: rechnet Stellen auf ihr in Bildpunkte um
		struct Where {
			float x = 0, y = 0, dx = 1, dy = 0;  // Anfang und Richtung
			float length = 0;
			bool back = false;  // wird gerade rückwärts gelesen

			BarcodePlace operator()(float from, float to) const {
				if (back) {
					from = length - from;
					to = length - to;
				}
				return {x + from * dx, y + from * dy, x + to * dx, y + to * dy};
			}
		};

		// Sucht Stellen, die so breit und so gestreift sind wie ein Code, mit hellem Rand davor und danach
		void blurred(const std::vector<float>& line, const std::vector<float>& runs, const Where& where, std::vector<Reading>& found) {
			static thread_local std::vector<float> edges;
			edges.assign(1, 0);
			for (const float r : runs) edges.push_back(edges.back() + r);
			for (size_t i = 1; i < runs.size(); i += 2) {
				float widest = 0;
				for (size_t j = i; j < runs.size() && j < i + rules::blurred::kRunsMost; ++j) {
					widest = std::max(widest, runs[j]);
					if ((j - i) % 2 || j < i + rules::blurred::kRunsLeast) continue;
					const float length = edges[j + 1] - edges[i];
					if (widest > length / rules::blurred::kWidestPart) continue;
					const float after = j + 1 < runs.size() ? runs[j + 1] : 99;
					for (const int half : {6, 4}) {
						const float unit = length / float(half * 14 + 11);
						// Innerhalb eines langen Codes ist kein heller Streifen breiter als 4: Der größere Rand schützt vor Teilstücken.
						// Auch verwaschen bleibt gut die Hälfte der Streifen übrig. Ohne diese Grenze kosten Streifenmuster viel Zeit.
						if (int(j - i) + 1 < half * 5 + 5 || unit < rules::blurred::kUnitLeast || unit > rules::blurred::kUnitMost || widest > rules::blurred::kWidest * unit ||
						    std::min(runs[i - 1], after) < (half == 4 ? rules::blurred::kMarginShort : rules::blurred::kMargin) * unit || int(j - i) + 1 > half * 8 + 13)
							continue;
						Reading best;
						size_t looks = 0;  // erst Unschärfe und Streifenbreite bestimmen, dann die Ränder genauer
						for (size_t k = 0; k < kLooks; ++k)
							if (compare(line, edges[i], edges[j + 1], half, k, best)) looks = k;
						for (const float a : {0.f, -.5f, .5f})
							for (const float b : {0.f, -.5f, .5f})
								if (a != 0 || b != 0)
									for (const size_t k : best.quality > 0 ? std::initializer_list<size_t>{looks} : std::initializer_list<size_t>{0, 1, 2}) compare(line, edges[i] + a * unit, edges[j + 1] + b * unit, half, k, best);
						if (best.quality > 0) {
							best.place = where(edges[i], edges[j + 1]);
							found.push_back(best);
						}
					}
				}
			}
		}
	}  // namespace

	namespace {
		// Was ein einzelnes Bild hergibt
		struct Seen {
			std::string code;            // klar gelesen
			int lines = 0;               // auf so vielen Linien
			std::vector<Reading> found;  // sonst: mögliche Stellen, die besten zuerst
			BarcodePlace place;          // wo der Code ist
			float height = 0;            // so lang sind seine Streifen in Bildpunkten, 0: keine gefunden
			float form = 0;              // wie sehr die Stelle nach einem Code aussieht, auch wenn er nicht zu lesen ist
		};

		// Prüft, ob an einer Stelle wirklich Streifen wie bei einem Code sind, und misst sie genau aus: Richtung, Breite und Höhe.
		// Bei einem Code sind die Kanten über die ganze Höhe dieselben. Bei Schrift, einer Brille oder Haaren ist das nicht so.
		Seen barsAt(const std::uint8_t* gray, int width, int height, int stride, const BarcodePlace& near) {
			// Wie stark sich die Helligkeit in Richtung (dx, dy) ändert
			const auto slope = [&](float x, float y, float dx, float dy) {
				const auto at = [&](float px, float py) -> float {
					const int xi = int(px), yi = int(py);
					if (px < 0 || py < 0 || xi + 1 >= width || yi + 1 >= height) return -1;
					const float fx = px - float(xi), fy = py - float(yi);
					const std::uint8_t* p = gray + size_t(yi) * size_t(stride) + xi;
					return (float(p[0]) * (1 - fx) + float(p[1]) * fx) * (1 - fy) + (float(p[stride]) * (1 - fx) + float(p[stride + 1]) * fx) * fy;
				};
				const float a = at(x - dx, y - dy), b = at(x + dx, y + dy);
				return a < 0 || b < 0 ? 0.f : b - a;
			};
			float cx = near.x(), cy = near.y(), length = near.length(), high = length * .2f;
			Direction along = near.direction();
			if (length < rules::stripes::kSmallest) return {};
			static thread_local std::vector<float> same, total, best, bestTotal, row;
			Seen seen;
			for (int round = 0; round < 2; ++round)  // beim zweiten Mal mit genauer Mitte und Höhe
			{
				const int half = int(length * (round ? .6f : .8f)) + 10, count = 2 * half + 1;
				constexpr int kSide = 5;  // Reihen nach oben und unten
				const auto sum = [&](const Direction& a) {
					const float dx = a.x, dy = a.y;
					same.assign(size_t(count), 0);
					total.assign(size_t(count), 0);
					for (int k = -kSide; k <= kSide; ++k) {
						const float off = high * .45f * float(k) / kSide;
						for (int u = 0; u < count; ++u) {
							const float g = slope(cx + float(u - half) * dx - off * dy, cy + float(u - half) * dy + off * dx, dx, dy);
							same[size_t(u)] += g;
							total[size_t(u)] += std::abs(g);
						}
					}
					float all = 0;
					for (const float v : same) all += std::abs(v);
					return all;
				};
				// In der richtigen Richtung liegen die Kanten aller Reihen genau übereinander und löschen sich nicht aus
				float top = -1;
				Direction turned = along;
				const auto attempt = [&](const Direction& a) {
					if (const float value = sum(a); value > top) {
						top = value;
						turned = a;
						best.swap(same);
						bestTotal.swap(total);
					}
				};
				const float turn = round ? rules::bars::kTurnFine : rules::bars::kTurn;
				for (int step = -3; step <= 3; ++step) attempt(along.turned(float(step) * turn));
				const Direction middle = turned;
				for (const float step : {-.5f, .5f}) attempt(middle.turned(step * turn));
				along = turned;

				// Breite: so weit reicht das Stück, auf dem sich die Reihen einig sind
				const int window = std::max(rules::bars::kWindowLeast, int(length * rules::bars::kWindow));
				constexpr float kAll = 2 * kSide + 1;
				int from = -1, to = -1, start = -1, last = -1;
				const int gap = std::max(rules::bars::kHoleLeast, int(length * rules::bars::kHole));
				const auto close = [&] {
					if (start >= 0 && last - start > to - from) {
						from = start;
						to = last;
					}
					start = -1;
				};
				float d = 0, t = 0;
				for (int u = 0; u < count; ++u) {
					d += std::abs(best[size_t(u)]);
					t += bestTotal[size_t(u)];
					if (u >= 2 * window + 1) {
						d -= std::abs(best[size_t(u - 2 * window - 1)]);
						t -= bestTotal[size_t(u - 2 * window - 1)];
					}
					const int here = u - window;
					if (here < 0) continue;
					if (d > rules::bars::kAgree * t && d > rules::bars::kEdge * kAll * float(2 * window + 1)) {
						if (start < 0) start = here;
						last = here;
					} else if (start >= 0 && here - last > gap)
						close();
				}
				close();
				if (to - from < rules::stripes::kSmallest) return {};
				// Zwischen den Streifen wechselt es ständig zwischen hell und dunkel, und nirgends ist eine große Lücke
				float strongest = 0;
				for (int u = from; u <= to; ++u) strongest = std::max(strongest, std::abs(best[size_t(u)]));
				int changes = 0, previous = -1, first = -1, widest = 0;
				float sign = 0;
				for (int u = std::max(1, from - window); u <= std::min(count - 2, to + window); ++u) {
					const float v = best[size_t(u)];
					if (std::abs(v) < rules::bars::kWeakest * strongest || std::abs(v) < std::abs(best[size_t(u - 1)]) || std::abs(v) < std::abs(best[size_t(u + 1)])) continue;
					if (v * sign < 0 || sign == 0) {
						++changes;
						if (previous >= 0) widest = std::max(widest, u - previous);
					}
					previous = u;
					sign = v;
					if (first < 0) first = u;
				}
				const float across = float(previous - first);
				if (changes < rules::bars::kChanges || across < rules::stripes::kSmallest || float(widest) > rules::bars::kGap * across) return {};

				// Höhe: von der Mitte aus so weit, wie die Reihen dieselben Kanten haben
				const float dx = along.x, dy = along.y;
				float size = 0;
				for (int u = first; u <= previous; ++u) size += best[size_t(u)] * best[size_t(u)];
				const auto alike = [&](float off) {
					float product = 0, own = 0;
					for (int u = first; u <= previous; ++u) {
						const float g = slope(cx + float(u - half) * dx - off * dy, cy + float(u - half) * dy + off * dx, dx, dy);
						product += g * best[size_t(u)];
						own += g * g;
					}
					return own > 0 ? product / std::sqrt(own * size) : 0.f;
				};
				const float step = std::max(1.f, across / 60);
				float edge[2]{};
				float likeness = 0;
				int rows = 0;
				for (int side = 0; side < 2; ++side)
					for (int k = side, missed = 0; float(k) * step < across && missed < rules::bars::kRowsMissed; ++k) {
						const float off = float(k) * step * (side ? 1.f : -1.f), like = alike(off);
						if (like < rules::bars::kRowAlike) {
							++missed;
							continue;
						}
						missed = 0;
						edge[side] = off;
						likeness += like;
						++rows;
					}
				high = edge[1] - edge[0];
				if (rows < rules::bars::kRows || high < std::max(rules::bars::kHighLeast, rules::bars::kRoughLow * across) || high > rules::bars::kRoughHigh * across) return {};
				const float u = float(first + previous) / 2 - float(half), v = (edge[0] + edge[1]) / 2;
				cx += u * dx - v * dy;
				cy += u * dy + v * dx;
				length = across;
				const float hx = dx * length / 2, hy = dy * length / 2;
				seen.place = {cx - hx, cy - hy, cx + hx, cy + hy};
				seen.height = high;
				// Längs der Streifen bleibt die Helligkeit bei einem Code gleich, bei Schrift, Brille und Haaren nicht
				float lengthwise = 0, over = 0;
				constexpr int kLook = 6;  // Reihen nach oben und unten
				for (int k = -kLook; k <= kLook; ++k)
					for (float q = -across / 2; q <= across / 2; ++q) {
						const float off = high * .4f * float(k) / kLook, x = cx + q * dx - off * dy, y = cy + q * dy + off * dx;
						const float g = slope(x, y, dx, dy), h = slope(x, y, -dy, dx);
						over += g * g;
						lengthwise += h * h;
					}
				const float like = likeness / float(rows), loose = over > 0 ? lengthwise / over : 1.f;
				if (round == 1 && (loose > rules::bars::kAlong || like < rules::bars::kAlike || high < rules::bars::kLow * across || high > rules::bars::kHigh * across)) return {};
				seen.form = like * (1 - loose) * std::min(1.f, float(changes) / rules::bars::kChangesGood);
			}
			return seen;
		}

		Seen clear(const std::uint8_t* gray, int width, int height, int stride) {
			static const auto options = ZXing::ReaderOptions().setFormats(
			    ZXing::BarcodeFormats(std::vector{ZXing::BarcodeFormat::EAN13, ZXing::BarcodeFormat::EAN8, ZXing::BarcodeFormat::UPCA}));  // UPC-E nicht: Der ist so kurz, dass Teilstücke anderer Codes dafür gehalten werden
			Seen best;
			for (const auto& code : ZXing::ReadBarcodes(ZXing::ImageView(gray, width, height, ZXing::ImageFormat::Lum, stride), options))
				if (code.isValid() && code.text().size() > best.code.size())  // mehrere: der längste, kurze sind eher Lesefehler
				{
					const auto& p = code.position();
					best = {code.text(), code.lineCount(), {}, {float(p[0].x + p[3].x) / 2, float(p[0].y + p[3].y) / 2, float(p[1].x + p[2].x) / 2, float(p[1].y + p[2].y) / 2}};
				}
			if (!best.code.empty())  // zxing liest auch schräg über die Streifen, daraus ergibt sich nicht ihre Richtung
				if (const Seen bars = barsAt(gray, width, height, stride, best.place); bars.form > 0 && bars.place.step(best.place) < rules::bars::kSamePlace) {
					best.place = bars.place;
					best.height = bars.height;
					best.form = bars.form;
				}
			// Bei winzigen Codes liest zxing manchmal eine falsche Nummer, aber nur auf wenigen Linien und wo keine Streifen
			// zu messen sind. Steht das Bild still, wiederholt sich der Fehler und würde sich selbst bestätigen.
			if (best.form <= 0 && best.lines < rules::clear::kLinesWithoutBars) return {};
			if (best.code.size() == 12) best.code.insert(0, "0");  // UPC-A ist EAN-13 mit einer 0 davor
			return best;
		}

		// zxing, aber nur rund um diese Stelle
		Seen clearAt(const std::uint8_t* gray, int width, int height, int stride, const BarcodePlace& near) {
			if (!gray) return {};
			const float reach = near.length() * rules::follow::kReach;
			const auto within = [](float v, int most) { return int(std::clamp(v, 0.f, float(most))); };
			const int left = within(near.x() - reach, width), right = within(near.x() + reach, width);
			const int top = within(near.y() - reach, height), bottom = within(near.y() + reach, height);
			if (right - left < rules::stripes::kSmallest || bottom - top < rules::stripes::kSmallest) return {};
			Seen seen = clear(gray + size_t(top) * size_t(stride) + left, right - left, bottom - top, stride);
			seen.place = seen.place.moved(float(left), float(top));
			return seen;
		}

		// Liest genau, aber nur rund um diese Stelle
		Seen lookAt(const std::uint8_t* gray, int width, int height, int stride, const BarcodePlace& about) {
			if (!gray || width < rules::stripes::kSmallest || height < rules::stripes::kSmallest) return {};
			Seen seen = barsAt(gray, width, height, stride, about);
			if (seen.form <= 0) return {};
			const BarcodePlace near = seen.place;
			struct Vote {
				int count = 0;
				BarcodePlace sum;
			};
			std::map<std::string, Vote> votes;
			std::vector<float> line, sharp, runs;
			struct Sweep {
				float x, y;
				Direction along;
				float half, across, gap;  // halbe Länge der Linien, so weit zur Seite, Abstand
			};
			std::vector<Sweep> sweeps;
			const float length = near.length();
			for (const float turn : rules::sharp::kTurns)
				sweeps.push_back({near.x(), near.y(), near.direction().turned(turn), length * rules::sharp::kHalf, length * rules::sharp::kAcross, std::max(rules::sharp::kEveryLeast, length / rules::sharp::kEvery)});
			for (const Sweep& sweep : sweeps) {
				const float cx = sweep.x, cy = sweep.y, dx = sweep.along.x, dy = sweep.along.y;
				const float half = sweep.half, across = sweep.across, gap = sweep.gap;
				for (float off = -across + gap / 2; off < across; off += gap) {
					line.clear();
					Where where;
					for (float t = -half; t < half; t += 1) {
						// Mittel aus drei Punkten längs der Streifen, das nimmt das Rauschen
						float sum = 0;
						int count = 0;
						for (int k = -1; k <= 1; ++k) {
							const float x = cx + t * dx - (off + float(k)) * dy, y = cy + t * dy + (off + float(k)) * dx;
							const int xi = int(std::floor(x)), yi = int(std::floor(y));
							if (xi < 0 || yi < 0 || xi + 1 >= width || yi + 1 >= height) continue;
							const float fx = x - float(xi), fy = y - float(yi);
							const std::uint8_t* p = gray + size_t(yi) * size_t(stride) + xi;
							const std::uint8_t* q = p + stride;
							sum += (float(p[0]) * (1 - fx) + float(p[1]) * fx) * (1 - fy) + (float(q[0]) * (1 - fx) + float(q[1]) * fx) * fy;
							++count;
						}
						if (!count) continue;
						if (line.empty()) where = {cx + t * dx - off * dy, cy + t * dy + off * dx, dx, dy};
						line.push_back(sum / float(count));
					}
					where.length = float(line.size());
					if (line.size() < rules::sharp::kLength) continue;
					std::string here;  // eine Linie zählt für jede Nummer nur einmal
					for (const rules::sharp::Try& t : rules::sharp::kTries) {
						if (t.far) sharpen(line, t.amount, t.far, sharp);
						runsOf(t.far ? sharp : line, t.reach, runs);
						for (int turn = 0; turn < 2; ++turn) {
							// Dunkle Streifen haben ungerade Nummern. Rückwärts gilt das nur bei ungerader Anzahl.
							const size_t first = turn == 0 || runs.size() % 2 ? 1 : 0;
							for (const int digits : {6, 4}) {
								const size_t count = size_t(digits) * 8 + 11;
								for (size_t i = first; i + count <= runs.size(); i += 2) {
									// Vor und nach dem Code ist es hell, das unterscheidet ihn von Schrift und Mustern
									const float edge = (runs[i] + runs[i + 1] + runs[i + 2]) / 3;
									if ((i > 0 && runs[i - 1] < rules::sharp::kMargin * edge) || (i + count < runs.size() && runs[i + count] < rules::sharp::kMargin * edge)) continue;
									if (const std::string code = decode(&runs[i], digits); !code.empty() && code != here) {
										here = code;
										Vote& vote = votes[code];
										++vote.count;
										const float from = std::accumulate(runs.begin(), runs.begin() + std::ptrdiff_t(i), 0.f);
										where.back = turn == 1;
										vote.sum += where(from, std::accumulate(runs.begin() + std::ptrdiff_t(i), runs.begin() + std::ptrdiff_t(i + count), from));
									}
								}
							}
							std::reverse(runs.begin(), runs.end());
						}
						if (t.far == 0) {
							for (int turn = 0; turn < 2; ++turn) {
								if (turn) {
									std::reverse(line.begin(), line.end());
									runsOf(line, t.reach, runs);
								}
								where.back = turn == 1;
								blurred(line, runs, where, seen.found);
							}
							std::reverse(line.begin(), line.end());
						}
					}
				}
				// Nach jeder Richtung: Eine Nummer muss auf mehreren Linien stehen und klar öfter als jede andere.
				int most = 0, next = 0;
				const std::string* best = nullptr;
				for (const auto& [code, vote] : votes)
					if (vote.count > most) {
						next = std::exchange(most, vote.count);
						best = &code;
					} else
						next = std::max(next, vote.count);
				if (best && most >= (best->size() == 13 ? rules::clear::kLines : rules::clear::kLinesShort) && most >= rules::clear::kAgainst * next) return {*best, most, {}, seen.place, seen.height, seen.form};
				if (votes.empty() && seen.found.empty())  // sieht gar nicht nach Code aus, ein paar Grad ändern daran nichts
					break;
			}
			std::sort(seen.found.begin(), seen.found.end(), [](const Reading& a, const Reading& b) { return a.quality > b.quality; });
			return seen;
		}

		// Gestreifte Stellen im Bild, die größten zuerst: Kacheln, in denen fast alle Kanten in dieselbe Richtung zeigen
		std::vector<BarcodePlace> striped(const std::uint8_t* gray, int width, int height, int stride) {
			const int w = width / rules::stripes::kTile, h = height / rules::stripes::kTile;
			struct Tile {
				Direction twice;  // quer zu den Streifen, doppelt so weit gedreht: Dann sind vorwärts und rückwärts dieselbe Richtung
				float strength = 0;
				bool open = false;  // gestreift und noch keiner Stelle zugeordnet
			};
			std::vector<Tile> tiles(size_t(w) * size_t(h));
			for (int ty = 0; ty < h; ++ty)
				for (int tx = 0; tx < w; ++tx) {
					int xx = 0, yy = 0, xy = 0;
					for (int y = std::max(1, ty * rules::stripes::kTile); y < std::min(height - 1, ty * rules::stripes::kTile + rules::stripes::kTile); y += 2)  // jede zweite Zeile reicht
					{
						const std::uint8_t* p = gray + size_t(y) * size_t(stride);
						for (int x = std::max(1, tx * rules::stripes::kTile); x < std::min(width - 1, tx * rules::stripes::kTile + rules::stripes::kTile); ++x) {
							const int dx = p[x + 1] - p[x - 1], dy = p[x + stride] - p[x - stride];
							xx += dx * dx;
							yy += dy * dy;
							xy += dx * dy;
						}
					}
					const float all = float(xx) + float(yy), a = float(xx) - float(yy), b = 2 * float(xy);
					const float strength = all / (rules::stripes::kTile * rules::stripes::kTile / 2);
					tiles[size_t(ty * w + tx)] = {Direction::of(a, b), strength, strength > rules::stripes::kStrength && std::hypot(a, b) > rules::stripes::kOneDirection * all};
				}

			std::vector<std::pair<size_t, BarcodePlace>> places;
			std::vector<int> group;
			for (int start = 0; start < w * h; ++start) {
				if (!tiles[size_t(start)].open) continue;
				// Alle Nachbarn mit derselben Richtung gehören dazu
				group.assign(1, start);
				tiles[size_t(start)].open = false;
				for (size_t n = 0; n < group.size(); ++n)
					for (int dy = -1; dy <= 1; ++dy)
						for (int dx = -1; dx <= 1; ++dx) {
							const int x = group[n] % w + dx, y = group[n] / w + dy;
							if (x < 0 || y < 0 || x >= w || y >= h) continue;
							Tile& next = tiles[size_t(y * w + x)];
							if (next.open && next.twice.alike(tiles[size_t(group[n])].twice) > rules::stripes::kSameDirection) {
								next.open = false;
								group.push_back(y * w + x);
							}
						}
				if (group.size() < rules::stripes::kTiles) continue;
				float c = 0, s = 0;
				for (const int i : group) {
					c += tiles[size_t(i)].strength * tiles[size_t(i)].twice.x;
					s += tiles[size_t(i)].strength * tiles[size_t(i)].twice.y;
				}
				const Direction across = Direction::of(c, s).halved();
				const float dx = across.x, dy = across.y;
				float left = 1e9f, right = -1e9f, top = 1e9f, bottom = -1e9f;
				for (const int i : group) {
					const float x = (float(i % w) + .5f) * rules::stripes::kTile, y = (float(i / w) + .5f) * rules::stripes::kTile;
					left = std::min(left, x * dx + y * dy);
					right = std::max(right, x * dx + y * dy);
					top = std::min(top, y * dx - x * dy);
					bottom = std::max(bottom, y * dx - x * dy);
				}
				left -= rules::stripes::kTile / 2;
				right += rules::stripes::kTile / 2;
				const float middle = (top + bottom) / 2;
				if (right - left >= rules::stripes::kLength) places.push_back({group.size(), {left * dx - middle * dy, left * dy + middle * dx, right * dx - middle * dy, right * dy + middle * dx}});
			}
			std::stable_sort(places.begin(), places.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
			std::vector<BarcodePlace> out;
			for (size_t i = 0; i < std::min(rules::stripes::kPlaces, places.size()); ++i) out.push_back(places[i].second);
			return out;
		}

		// Im ganzen Bild: erst grob nach gestreiften Stellen suchen, dann nur diese genau lesen. Auf Bildern der Kamera ist
		// das siebenmal so schnell wie Linien durchs ganze Bild und liest genauso viel.
		Seen look(const std::uint8_t* gray, int width, int height, int stride) {
			if (!gray || width < rules::stripes::kSmallest || height < rules::stripes::kSmallest) return {};
			if (Seen read = clear(gray, width, height, stride); !read.code.empty()) return read;
			// Jede Stelle für sich, verteilt auf mehrere Kerne. Hat eine eine klare Nummer, sind die kleineren egal.
			const auto places = striped(gray, width, height, stride);
			std::vector<Seen> all(places.size());
			std::atomic<size_t> next{0}, done{places.size()};
			const auto work = [&] {
				for (size_t i; (i = next++) < places.size() && i < done;) {
					all[i] = lookAt(gray, width, height, stride, places[i]);
					if (size_t now = done; !all[i].code.empty())
						while (i < now && !done.compare_exchange_weak(now, i));
				}
			};
			std::vector<std::thread> helpers;
			for (size_t i = 1; i < std::min<size_t>(rules::stripes::kThreads, places.size()); ++i) helpers.emplace_back(work);
			work();
			for (std::thread& t : helpers) t.join();
			const auto worth = [](const Seen& s) { return s.found.empty() ? s.form - 1 : s.found[0].quality; };
			Seen best;
			for (Seen& seen : all) {
				if (!seen.code.empty()) return std::move(seen);
				if (seen.form > 0 && (best.form <= 0 || worth(seen) > worth(best))) best = std::move(seen);
			}
			return best;
		}
	}  // namespace

	namespace {
		// Wie sehr etwas je Stelle für jede Ziffer spricht, Spalten wie in Reading
		struct Scores {
			std::array<std::array<float, 20>, 12> places{};
			auto& operator[](size_t i) { return places[i]; }
			const auto& operator[](size_t i) const { return places[i]; }
			auto begin() { return places.begin(); }
			auto end() { return places.end(); }
			size_t size() const { return places.size(); }
		};

		// Spalte in Scores: Links hängt die Schreibweise von der ersten Ziffer der Nummer ab
		size_t column(int half, int lead, int place, int digit) { return size_t(digit + (half == 6 && place < half && (kFirst[lead] >> (half - 1 - place) & 1) ? 10 : 0)); }

		// Alle Spalten, die eine Nummer belegt, der Reihe nach
		template <class F>
		void eachPlace(const std::string& code, F use) {
			const int half = code.size() == 13 ? 6 : 4, lead = half == 6 ? code[0] - '0' : 0;
			for (int d = 0; d < half * 2; ++d) use(size_t(d), column(half, lead, d, code[size_t(d) + (half == 6)] - '0'));
		}

		// Wie sehr ein Bild für jede Ziffer spricht. Leer, wenn es nichts beiträgt.
		std::optional<Scores> scoresOf(const Seen& seen, int half) {
			Scores out{};
			if (!seen.code.empty()) {
				if (seen.code.size() != (half == 6 ? 13u : 8u)) return std::nullopt;
				eachPlace(seen.code, [&](size_t d, size_t k) { out[d][k] = rules::blurred::kClear * std::min(1.f, float(seen.lines) / rules::blurred::kClearLines); });
				return out;
			}
			float best = 0, all = 0;
			int count = 0;
			for (const Reading& r : seen.found) {
				if (r.half != half || r.quality < rules::blurred::kGood) continue;
				if (++count > rules::blurred::kLines) break;
				best = std::max(best, r.quality);
				const float weight = std::exp((r.quality - best) / rules::blurred::kSpread);
				all += weight;
				for (size_t d = 0; d < size_t(half) * 2; ++d) {
					const size_t kinds = d < size_t(half) ? 20 : 10;
					const auto& like = r.like[d];
					const float top = *std::max_element(like.begin(), like.begin() + std::ptrdiff_t(kinds));
					float total = 0;
					for (size_t k = 0; k < kinds; ++k) total += std::exp(rules::blurred::kSharp * (like[k] - top));
					for (size_t k = 0; k < kinds; ++k) out[d][k] += weight * std::log((1 - rules::blurred::kDoubt) * float(kinds) * std::exp(rules::blurred::kSharp * (like[k] - top)) / total + rules::blurred::kDoubt);
				}
			}
			if (all <= 0) return std::nullopt;
			for (auto& place : out)
				for (float& v : place) v *= rules::blurred::kGain * std::sqrt(std::min(all, rules::blurred::kLinesFull)) / all;
			return out;
		}

		struct Choice {
			std::string code;
			float lead = 0;  // Vorsprung vor der zweitbesten Nummer
		};

		// Die beste Nummer unter allen mit passender Prüfziffer. Exakt: Für jeden Rest der Prüfsumme werden die zwei besten Anfänge behalten.
		Choice choose(const Scores& sum, int half) {
			struct Way {
				float score = -1e9f;
				std::uint64_t code = 0;
			};
			const auto keep = [](std::array<Way, 2>& to, const Way& w) {
				if (w.score > to[0].score)
					to[1] = std::exchange(to[0], w);
				else if (w.score > to[1].score)
					to[1] = w;
			};
			std::array<Way, 2> best{};
			for (int lead = 0; lead < (half == 6 ? 10 : 1); ++lead) {
				std::array<std::array<Way, 2>, 10> now{};
				now[size_t(lead)][0] = {0, std::uint64_t(lead)};
				for (int d = 0; d < half * 2; ++d) {
					std::array<std::array<Way, 2>, 10> next{};
					const int weight = (half * 2 - 1 - d) % 2 ? 3 : 1;
					for (int rest = 0; rest < 10; ++rest)
						for (const Way& way : now[size_t(rest)])
							if (way.score > -1e8f)
								for (int v = 0; v < 10; ++v) keep(next[size_t((rest + v * weight) % 10)], {way.score + sum[size_t(d)][column(half, lead, d, v)], way.code * 10 + std::uint64_t(v)});
					now = next;
				}
				for (const Way& w : now[0]) keep(best, w);
			}
			std::string code = std::to_string(best[0].code);
			code.insert(0, size_t(half == 6 ? 13 : 8) - code.size(), '0');
			return {code, best[0].score - best[1].score};
		}

		// Welche Nummer jede gute Linie für sich allein ergibt, und wie oft
		std::map<std::string, int> alone(const Seen& seen, int half) {
			std::map<std::string, int> out;
			if (!seen.code.empty()) out[seen.code] = seen.lines;
			int left = rules::blurred::kLinesAlone;
			for (const Reading& r : seen.found)
				if (r.half == half && r.quality >= rules::blurred::kGood && left-- > 0)
					if (const auto own = scoresOf({{}, 0, {r}, {}}, half))
						if (const Choice choice = choose(*own, half); choice.lead > rules::blurred::kLeadAlone) ++out[choice.code];
			return out;
		}

		// Spricht dieses Bild auch für sich genommen für die Nummer?
		bool supports(const Scores& scores, const std::string& code) {
			float own = 0, most = 0;
			eachPlace(code, [&](size_t d, size_t k) {
				own += scores[d][k];
				most += *std::max_element(scores[d].begin(), scores[d].end());
			});
			return most > 0 && own >= rules::blurred::kSupport * most;
		}
	}  // namespace

	struct BarcodeReader::Memory {
		struct Part {
			Scores scores;
			std::map<std::string, int> lines;
			bool clear;
			std::uint64_t timestamp;
		};
		Scores sum[2]{};  // EAN-13 und EAN-8 getrennt
		std::deque<Part> parts[2];
		BarcodeProgress progress;
		std::uint64_t last = 0;
		MotionGraph motion;                   // wo der Code war und wie er sich bewegt
		std::optional<std::uint64_t> placed;  // wann der Code zuletzt gesehen wurde, leer: noch nie
		bool fresh = false;                   // letztes Bild ergab eine Nummer
		std::optional<std::uint64_t> looked;  // wann zuletzt das ganze Bild durchsucht wurde, obwohl ein Code verfolgt wird
	};

	BarcodeReader::BarcodeReader() : memory(std::make_unique<Memory>()) {}
	BarcodeReader::~BarcodeReader() = default;
	void BarcodeReader::reset() { *memory = {}; }

	BarcodeProgress BarcodeReader::add(const CameraImage& image, std::uint64_t timestamp) {
		if (ended) {
			memory->progress.code.clear();  // nichts Neues erkannt
			return memory->progress;
		}
		const auto from = std::chrono::steady_clock::now();
		const std::string code = read(image, timestamp);
		memory->progress.code = code;
		memory->progress.width = image.width;
		memory->progress.height = image.height;
		memory->progress.timestamp = timestamp;
		memory->progress.took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
		return memory->progress;
	}

	std::string BarcodeReader::read(const CameraImage& image, std::uint64_t timestamp) {
		const std::uint8_t* gray = grayOf(image).data();
		const int width = image.width, height = image.height, stride = width;
		if (memory->placed && secondsBetween(*memory->placed, timestamp) > rules::follow::kForget)  // zu lange nichts gesehen
			reset();
		if (std::exchange(memory->fresh, false)) memory->progress = {};
		BarcodeProgress& now = memory->progress;
		++now.frames;
		const float fade = std::exp(-float(std::clamp(secondsBetween(memory->last, timestamp), 0., 10.)) / rules::follow::kFade);
		memory->last = timestamp;

		// Erst dort suchen, wo der Code jetzt sein müsste
		const BarcodePlace expected = memory->motion.at(timestamp);
		const auto useful = [](const Seen& s) { return !s.code.empty() || s.form > 0; };
		const auto readable = [](const Seen& s) { return !s.code.empty() || (!s.found.empty() && s.found[0].quality >= rules::blurred::kGood); };
		Seen seen;
		now.tracked = false;
		if (memory->placed) {
			seen = clearAt(gray, width, height, stride, expected);
			if (seen.code.empty()) seen = lookAt(gray, width, height, stride, expected);
			now.tracked = useful(seen);
			// Auch Schrift kann wie ein unscharfer Code aussehen. Solange hier nichts klar zu lesen ist, zwischendurch auch
			// im Rest des Bilds nachsehen, sonst bleibt der Leser an der falschen Stelle hängen.
			if (now.tracked && seen.code.empty()) {
				const bool all = !memory->looked || secondsBetween(*memory->looked, timestamp) >= rules::follow::kLookAround;
				if (all) memory->looked = timestamp;
				Seen other = all ? look(gray, width, height, stride) : clear(gray, width, height, stride);
				if (!other.code.empty() || (readable(other) && (seen.found.empty() || other.found[0].quality > seen.found[0].quality + rules::follow::kBetter))) {
					seen = std::move(other);
					now.tracked = false;
				}
			}
		}
		if (!now.tracked && !useful(seen)) seen = look(gray, width, height, stride);
		now.found = useful(seen);
		const bool legible = !seen.code.empty();
		if (now.found)  // der Rahmen geht immer mit
		{
			const BarcodePlace& at = seen.place;
			// Ist die Höhe nicht bekannt, so hoch wie ein üblicher Code
			const float part = seen.height > 0 && at.length() > 0 ? seen.height / at.length() / 2 : .2f;
			const float dx = -(at.y2 - at.y1) * part, dy = (at.x2 - at.x1) * part;
			now.corners = {{{at.x1 - dx, at.y1 - dy}, {at.x2 - dx, at.y2 - dy}, {at.x2 + dx, at.y2 + dy}, {at.x1 + dx, at.y1 + dy}}};
		}
		const bool jumped = now.found && !memory->motion.add(seen.place, seen.form > 0, timestamp);
		if (jumped)  // zählt noch nicht
			now.found = false;
		else if (now.found)
			memory->placed = timestamp;
		now.legible = legible;

		std::string result;
		now.lead = 0;
		for (const int which : {0, 1}) {
			const int half = which ? 4 : 6;
			Scores& sum = memory->sum[which];
			auto& parts = memory->parts[which];
			for (auto& place : sum)
				for (float& v : place) v *= fade;
			const auto scores = now.found && readable(seen) ? scoresOf(seen, half) : std::nullopt;
			if (scores) {
				for (size_t d = 0; d < sum.size(); ++d)
					for (size_t k = 0; k < sum[d].size(); ++k) sum[d][k] += (*scores)[d][k];
				parts.push_back({*scores, alone(seen, half), !seen.code.empty(), timestamp});
				if (parts.size() > rules::follow::kPictures) parts.pop_front();
			}
			if (parts.empty()) continue;
			// Nie entscheidet ein Bild allein: Es braucht zwei klare oder vier unscharfe Bilder. Kurze Codes
			// sind leichter zu verwechseln, dort muss mindestens ein klares dabei sein.
			// Verwaschen sehen sich manche Ziffern sehr ähnlich, zum Beispiel 1 und 7.
			const Choice choice = choose(sum, half);
			int count = 0, points = 0, worth = 0;
			std::uint64_t since = 0;
			bool clear = false, sure = false;
			std::map<std::string, int> lines, together;  // andere Nummern: insgesamt, und in den Bildern kurz nacheinander
			std::vector<int> own;                        // Linien je Bild, auf denen die Nummer schon ganz steht
			for (const auto& part : parts) {
				if (!supports(part.scores, choice.code))  // vielleicht noch das Produkt davor
					continue;
				++count;
				clear |= part.clear;
				// Bilder kurz nacheinander sind fast gleich, auch in ihren Fehlern: Sie zählen zusammen wie das beste von ihnen
				if (own.empty() || secondsBetween(since, part.timestamp) >= rules::accept::kApart) {
					since = part.timestamp;
					points += worth;
					worth = 0;
					own.push_back(0);
					for (const auto& [code, times] : together) lines[code] += times;
					together.clear();
				}
				// Zwei klare Bilder, in denen sich sehr viele Linien einig sind, reichen auch kurz nacheinander
				const auto mine = part.lines.find(choice.code);
				const bool strong = part.clear && !which && mine != part.lines.end() && mine->second >= rules::accept::kStrongLines;
				worth = std::max(worth, strong && std::exchange(sure, true) ? rules::accept::kPointsStrong : part.clear ? rules::accept::kPointsClear : which ? rules::accept::kPointsBlurredShort : rules::accept::kPointsBlurred);
				for (const auto& [code, times] : part.lines)
					if (code == choice.code)
						own.back() = std::max(own.back(), times);
					else
						together[code] = std::max(together[code], times);
			}
			points += worth;
			for (const auto& [code, times] : together) lines[code] += times;
			// Bei ruhiger Kamera steckt derselbe Fehler in jedem Bild und addiert sich. Er verrät sich dadurch, dass
			// die einzelnen Linien sich nicht einig sind. Nur die drei besten Bilder zählen, sonst hilft auch hier bloßes Warten.
			int others = 0;
			for (const auto& [code, times] : lines) others = std::max(others, times);
			const int all = std::accumulate(own.begin(), own.end(), 0);
			std::sort(own.rbegin(), own.rend());
			const int best = std::accumulate(own.begin(), own.begin() + std::ptrdiff_t(std::min<size_t>(rules::accept::kBestPictures, own.size())), 0);
			const rules::accept::Evidence evidence{which == 1, clear, choice.lead, points, best, all, others};
			const float needed = rules::accept::neededLead(evidence);
			if (choice.lead / needed > now.lead / now.needed || now.lead <= 0) {
				now.best = choice.code;
				now.lead = choice.lead;
				now.needed = needed;
				now.supporting = count;
				now.lines = best;
				now.sure.clear();
				eachPlace(choice.code, [&](size_t d, size_t k) {
					float total = 0;
					for (size_t v = k / 10 * 10; v < k / 10 * 10 + 10; ++v) total += std::exp(sum[d][v] - sum[d][k]);
					now.sure.push_back(1 / total);
				});
			}
			if (result.empty() && rules::accept::recognised(evidence)) result = choice.code;
		}
		now.found |= jumped;
		if (!result.empty())  // danach kann ein anderes Produkt kommen, die Anzeige bleibt noch stehen
		{
			BarcodeProgress done = std::move(now);
			done.best = result;
			reset();
			memory->progress = std::move(done);
			memory->fresh = true;
		}
		return result;
	}

	std::string readBarcode(const std::uint8_t* gray, int width, int height, int stride) {
		const Seen seen = look(gray, width, height, stride);
		if (!seen.code.empty()) return seen.code;
		for (const int half : {6, 4})
			if (const auto scores = scoresOf(seen, half)) {
				// Ein einzelnes Bild hat keine Bestätigung, dafür müssen sich seine Linien einig sein.
				const Choice choice = choose(*scores, half);
				const auto lines = alone(seen, half);
				int own = 0, others = 0;
				for (const auto& [code, times] : lines) (code == choice.code ? own : others) = code == choice.code ? times : std::max(others, times);
				if (choice.lead >= (half == 6 ? rules::photo::kLead : rules::photo::kLeadShort) && own >= (half == 6 ? rules::photo::kLines : rules::photo::kLinesShort) && own >= rules::photo::kAgainst * others) return choice.code;
			}
		return {};
	}
}  // namespace tagwerk
