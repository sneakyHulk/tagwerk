#include "nutrition_reader.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <tuple>

#include "product.h"
#include "rules.h"

namespace tagwerk {
	namespace {
		// Kleinbuchstaben ohne Umlaute, damit auch schlecht Gelesenes passt: "Eiweiß" und "EiweiB" beginnen beide mit "eiwei"
		std::string simple(const std::string& s) {
			std::string out;
			for (std::size_t i = 0; i < s.size(); ++i) {
				const auto c = static_cast<unsigned char>(s[i]);
				if (c == 0xC3 && i + 1 < s.size()) {
					const auto next = static_cast<unsigned char>(s[++i]);
					out += next == 0xA4 || next == 0x84 ? 'a' : next == 0xB6 || next == 0x96 ? 'o' : next == 0xBC || next == 0x9C ? 'u' : next == 0x9F ? 's' : '?';
				} else if (c >= 0x80) {
					if (c >= 0xC0) out += '?';  // ein Zeichen, egal wie viele Bytes
				} else
					out += char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
			}
			return out;
		}

		bool digit(char c) { return c >= '0' && c <= '9'; }
		bool letter(char c) { return c >= 'a' && c <= 'z'; }

		struct Number {
			double value;
			int decimals;
			bool comma_lost;
			std::string unit;  // was direkt dahinter steht: "kj", "kcal", "g", "%" oder leer
			float along;       // wo in der Zeile, in Bildpunkten
			const TextBox* box;
		};

		// Alle Zahlen in einem Textstück. from und length: wo es in der Zeile liegt
		void numbersIn(const TextBox& box, std::string s, float from, float length, std::vector<Number>& out) {
			for (std::size_t i = 0; i < s.size(); ++i)  // "O,5" ist 0,5
				if (s[i] == 'o' && ((i + 1 < s.size() && (s[i + 1] == ',' || s[i + 1] == '.')) || (i && (digit(s[i - 1]) || s[i - 1] == ',')))) s[i] = '0';
			for (std::size_t i = 0; i < s.size(); ++i) {  // "5Tg" ist 51 g, "B,1" ist 8,1
				const bool after = i && digit(s[i - 1]), last = i + 1 == s.size() || !letter(s[i + 1]) || (s[i + 1] == 'g' && (i + 2 == s.size() || !letter(s[i + 2])));
				if (after && last && (s[i] == 't' || s[i] == 'l' || s[i] == 'i' || s[i] == '|')) s[i] = '1';
				if (s[i] == 'b' && (!i || s[i - 1] == ' ') && i + 1 < s.size() && (digit(s[i + 1]) || s[i + 1] == ',' || s[i + 1] == '.')) s[i] = '8';
			}
			for (std::size_t i = 0; i < s.size();) {
				if (!digit(s[i]) || (i && letter(s[i - 1]))) {
					++i;
					continue;
				}
				const std::size_t begin = i;
				double value = 0, place = 1;
				int decimals = -1;
				for (; i < s.size(); ++i) {
					if (digit(s[i])) {
						value = value * 10 + (s[i] - '0');
						if (decimals >= 0) ++decimals, place *= 10;
					} else if (decimals < 0 && (s[i] == ',' || s[i] == '.') && i + 1 < s.size() && digit(s[i + 1]))
						decimals = 0;
					else if (decimals < 0 && s[i] == ' ' && i - begin == 1 && i + 3 < s.size() && digit(s[i + 1]) && digit(s[i + 2]) && digit(s[i + 3]))
						;  // "1 560 kJ"
					else
						break;
				}
				value /= place;
				if (decimals == 3) value *= 1000, decimals = 0;                                                                        // "1.560 kJ"
				if (decimals < 0 && s[begin] == '0' && i - begin > 1) decimals = int(i - begin) - 1, value /= std::pow(10, decimals);  // "012" ist 0,12
				std::size_t next = i;
				while (next < s.size() && s[next] == ' ') ++next;
				std::string unit;
				if (next < s.size() && s[next] == '%') unit = "%";
				for (; next < s.size() && letter(s[next]); ++next) unit += s[next];
				out.push_back({value, std::max(0, decimals), decimals < 0 && value >= 10, unit, from + length * float(begin) / float(s.size()), &box});
			}
		}

		// Wo ein Textstück beginnt, wie lang und wie hoch es ist
		struct Place {
			explicit Place(const TextBox& b) {
				const auto& c = b.corners;
				x = (c[0].first + c[3].first) / 2;
				y = (c[0].second + c[3].second) / 2;
				dx = (c[1].first + c[2].first) / 2 - x;
				dy = (c[1].second + c[2].second) / 2 - y;
				length = std::hypot(dx, dy);
				height = std::hypot(c[3].first - c[0].first, c[3].second - c[0].second);
			}
			float x, y, dx, dy, length, height;
		};

		// In welche Richtung die Zeilen laufen. Kurze Wörter wie "Fett" zeigen das nur ungenau, darum zählen lange mehr
		std::pair<float, float> directionOf(const std::vector<TextBox>& text) {
			float dx = 0, dy = 0;
			for (const TextBox& b : text) {
				const Place p(b);
				dx += p.dx * p.length;
				dy += p.dy * p.length;
			}
			const float length = std::hypot(dx, dy);
			return length > 0 ? std::pair{dx / length, dy / length} : std::pair{1.f, 0.f};
		}

		// Beschriftungen beginnen mit einem Wort, Werte mit einer Zahl
		bool isLabel(const std::string& s) {
			const auto begin = std::ranges::find_if(s, letter);
			return std::ranges::none_of(s.begin(), begin, digit) && s.end() - begin >= 4 && std::all_of(begin, begin + 4, letter);
		}

		// Wie viele Buchstaben man ändern muss, damit s mit word beginnt
		int wrongLetters(const std::string& word, const std::string& s) {
			std::vector<int> row(std::min(s.size(), word.size() * 2) + 1);
			for (std::size_t i = 0; i < row.size(); ++i) row[i] = int(i);
			for (std::size_t w = 0; w < word.size(); ++w) {
				int before = std::exchange(row[0], int(w) + 1);
				for (std::size_t i = 1; i < row.size(); ++i) before = std::exchange(row[i], std::min({before + (word[w] != s[i - 1]), row[i] + 1, row[i - 1] + 1}));
			}
			return *std::ranges::min_element(row);
		}

		// Welche Zeile das ist. Wörter dürfen Lesefehler haben, es zählt das ähnlichste, bei gleichen das längere
		std::optional<Nutrient> nutrientOf(const std::string& s) {
			static const std::pair<const char*, std::optional<Nutrient>> words[]{{"fett", Nutrient::Fat}, {"gesattigt", Nutrient::Saturated}, {"fettsaure", Nutrient::Saturated}, {"saturate", Nutrient::Saturated},
			    {"kohlenhydrat", Nutrient::Carbs}, {"carbohydrate", Nutrient::Carbs}, {"zucker", Nutrient::Sugar}, {"sugar", Nutrient::Sugar}, {"mehrwertige", Nutrient::Polyols}, {"polyol", Nutrient::Polyols},
			    {"ballaststoff", Nutrient::Fiber}, {"fibre", Nutrient::Fiber}, {"eiweiss", Nutrient::Protein}, {"protein", Nutrient::Protein}, {"salz", Nutrient::Salt}, {"salt", Nutrient::Salt}, {"fat", Nutrient::Fat}, {"ungesattigt", {}},
			    {"einfach", {}}, {"mehrfach", {}}, {"unsaturate", {}}, {"nahrwert", {}}, {"nahrwertinformation", {}}, {"durchschnittlich", {}}, {"energie", {}}, {"brennwert", {}}, {"portion", {}}};
			std::optional<Nutrient> best;
			float least = rules::table::kWrongLetters;
			std::size_t longest = 0;
			for (std::size_t at = 0; at < std::min(s.size(), rules::table::kWordStart); ++at) {
				if (!letter(s[at]) || (at && letter(s[at - 1]))) continue;
				const std::string rest = s.substr(at);
				const std::size_t letters = std::size_t(std::ranges::find_if_not(rest, letter) - rest.begin());
				for (const auto& [word, nutrient] : words) {
					const std::size_t size = std::string(word).size();
					if (size < 5 && letters != size) continue;  // kurze nur als ganzes Wort
					const float wrong = float(wrongLetters(word, rest)) / float(size);
					if (wrong > least || (wrong == least && size <= longest)) continue;
					best = nutrient;
					least = wrong;
					longest = size;
				}
			}
			return best;
		}

		bool isEnergy(const std::string& s) {
			return s.find("kj") != std::string::npos || s.find("kcal") != std::string::npos || std::min(float(wrongLetters("energie", s)) / 7, float(wrongLetters("brennwert", s)) / 9) < rules::table::kWrongLetters;
		}

		// Wo "100 g" oder "100 ml" steht, die Überschrift der Spalte, sonst npos
		std::size_t headingAt(const std::string& s) {
			const std::size_t at = s.find("100");
			if (at == std::string::npos || (at && digit(s[at - 1])) || (at + 3 < s.size() && digit(s[at + 3]))) return std::string::npos;
			const std::size_t next = s.find_first_not_of(' ', at + 3);
			return next == std::string::npos || s[next] == 'g' || s[next] == 'm' ? at : std::string::npos;
		}

		struct Row {
			std::string label;
			std::optional<Nutrient> nutrient;
			bool energy;
			float along, across, height;  // wo die Beschriftung beginnt, längs und quer zur Schrift
			std::vector<Number> numbers;
		};

		// Teilt die Zahlen auf die Beschriftungen auf. Von der Seite fotografiert laufen die Zeilen auseinander, darum zählt nicht jede
		// Zeile für sich: Gesucht ist die Verzerrung, mit der die ganze Tabelle am besten zusammenpasst.
		std::vector<Row> rowsOf(const std::vector<TextBox>& text) {
			const auto [dx, dy] = directionOf(text);
			const auto along = [&](float x, float y) { return x * dx + y * dy; };
			const auto across = [&](float x, float y) { return y * dx - x * dy; };
			std::vector<Row> rows;
			for (const TextBox& b : text) {
				const std::string s = simple(b.text);
				if (!isLabel(s)) continue;
				const Place p(b);
				rows.push_back({s, nutrientOf(s), isEnergy(s), along(p.x, p.y), across(p.x, p.y), p.height, {}});
				numbersIn(b, s, along(p.x, p.y), p.length, rows.back().numbers);
			}
			// Nur was in der Spalte der bekannten Beschriftungen steht
			std::vector<Row> known;
			std::ranges::copy_if(rows, std::back_inserter(known), [](const Row& r) { return r.nutrient || r.energy; });
			if (known.empty()) return {};
			std::ranges::sort(known, {}, &Row::along);
			const float left = known[known.size() / 2].along, height = known[known.size() / 2].height;
			const auto [top, bottom] = std::ranges::minmax(known, {}, &Row::across);
			std::erase_if(rows, [&](const Row& r) { return std::abs(r.along - left) > rules::table::kIndent * height || r.across < top.across - 2 * height || r.across > bottom.across + 2 * height; });
			if (rows.empty()) return {};
			std::ranges::sort(rows, {}, &Row::across);
			std::vector<float> steps;
			for (std::size_t i = 1; i < rows.size(); ++i) steps.push_back(rows[i].across - rows[i - 1].across);
			std::ranges::sort(steps);
			const float step = steps.empty() ? height * 1.3f : std::max(steps[steps.size() / 2], height * .5f);  // von Zeile zu Zeile
			const float middle = (rows.front().across + rows.back().across) / 2;

			struct Value {
				float along, across;
				bool energy;
				std::vector<Number> numbers;
			};
			std::vector<Value> values;
			for (const TextBox& b : text) {
				const std::string s = simple(b.text);
				const Place p(b);
				Value v{along(p.x + p.dx / 2, p.y + p.dy / 2), across(p.x + p.dx / 2, p.y + p.dy / 2), s.find("kj") != std::string::npos || s.find("kcal") != std::string::npos, {}};
				if (isLabel(s) || headingAt(s) != std::string::npos || v.along < left + height) continue;
				numbersIn(b, s, along(p.x, p.y), p.length, v.numbers);
				if (!v.numbers.empty()) values.push_back(std::move(v));
			}

			if (std::ranges::none_of(rows, &Row::energy)) rows.push_back({"", {}, true, left, -1e9f, height, {}});  // Beschriftung nicht gelesen

			// Wo die Zeile eines Werts am linken Rand ankommt
			const auto at = [&](const Value& v, float turned, float spread) { return middle + (v.across - turned * (v.along - left) - middle) * spread; };
			float best = -1e9f, best_turned = 0, best_spread = 1;
			for (float turned = -rules::table::kTurned; turned <= rules::table::kTurned; turned += .01f)
				for (float spread = 1 - rules::table::kSpread; spread <= 1 + rules::table::kSpread; spread += .025f) {
					float score = -turned * turned * rules::table::kStraight * 10 - (spread - 1) * (spread - 1) * rules::table::kStraight;  // im Zweifel wenig verzerrt
					for (const Value& v : values) {
						float nearest = 1;
						for (const Row& r : rows)
							if (v.energy == r.energy) nearest = std::min(nearest, std::abs(at(v, turned, spread) - r.across) / step * 2);
						score += (1 - nearest * nearest) * (v.energy ? 3.f : 1.f);  // wohin Kalorien gehören, ist sicher
					}
					if (score > best) best = score, best_turned = turned, best_spread = spread;
				}
			for (const Value& v : values) {
				Row* nearest = nullptr;
				const auto distance = [&](const Row& r) { return std::abs(at(v, best_turned, best_spread) - r.across) / step; };
				for (Row& r : rows)
					if ((v.energy ? r.energy : !r.energy || r.label.find("kj") != std::string::npos) && (!nearest || distance(r) < distance(*nearest))) nearest = &r;
				if (nearest && (v.energy || distance(*nearest) < rules::table::kBeside)) std::ranges::copy(v.numbers, std::back_inserter(nearest->numbers));  // Kalorien erkennt man an der Einheit, egal wo
			}
			for (Row& r : rows) std::ranges::sort(r.numbers, {}, &Number::along);
			return rows;
		}

		NutritionValue valueOf(const Number& n) { return {n.value, n.comma_lost, n.box->corners}; }
	}  // namespace

	const char* nameOf(Nutrient n) {
		static constexpr const char* names[]{"Brennwert", "Brennwert", "Fett", "davon gesättigt", "Kohlenhydrate", "davon Zucker", "mehrw. Alkohole", "Ballaststoffe", "Eiweiß", "Salz"};
		return names[std::size_t(n)];
	}
	const char* unitOf(Nutrient n) { return n == Nutrient::Kilojoule ? "kJ" : n == Nutrient::Kcal ? "kcal" : "g"; }

	std::array<std::optional<NutritionValue>, kNutrients> readTable(const std::vector<TextBox>& text) {
		std::array<std::optional<NutritionValue>, kNutrients> out;
		// Die Spalte je 100 g oder 100 ml. Daneben steht oft noch eine für die Portion.
		std::optional<float> column;
		const auto [dx, dy] = directionOf(text);
		for (const TextBox& b : text) {
			const std::string s = simple(b.text);
			const std::size_t at = headingAt(s);
			if (column || at == std::string::npos) continue;
			const Place p(b);
			const float part = (float(at) + 1.5f) / float(s.size());
			column = (p.x + p.dx * part) * dx + (p.y + p.dy * part) * dy;
		}
		// Von mehreren Zahlen die unter der Überschrift, sonst die erste
		const auto choose = [&](const std::vector<Number>& all) -> const Number* {
			if (all.empty()) return nullptr;
			if (!column) return &all.front();
			return &*std::ranges::min_element(all, {}, [&](const Number& n) { return std::abs(n.along - *column); });
		};

		for (const Row& row : rowsOf(text)) {
			const std::string& s = row.label;
			if (const auto n = row.nutrient; n && !out[std::size_t(*n)]) {
				auto all = row.numbers;
				std::erase_if(all, [](const Number& v) { return !v.unit.empty() && v.unit != "g"; });  // Prozent und anderes
				if (const Number* best = choose(all)) {
					NutritionValue value = valueOf(*best);
					// "0,5 g" wird leicht zu "0,59" und "13 g" zu "139". Zwei Stellen nach dem Komma hat nur Salz.
					const bool nine = best->unit.empty() && std::llround(best->value * std::pow(10, best->decimals)) % 10 == 9;
					if (nine && ((best->decimals == 2 && *n != Nutrient::Salt) || best->decimals == 3 || best->value > 100)) value.value = std::floor(best->value * std::pow(10, best->decimals - 1)) / std::pow(10, best->decimals - 1);
					if (nine) value.comma_lost = value.value >= 10 && value.value == std::floor(value.value);
					if (value.value <= 100) out[std::size_t(*n)] = value;
				}
			}
			if (!row.energy) continue;
			std::vector<Number> joule, kcal, bare;
			for (const Number& n : row.numbers)
				if (n.unit == "kj")
					joule.push_back(n);
				else if (n.unit == "kcal")
					kcal.push_back(n);
				else if (n.unit.empty() && n.value > 0)
					bare.push_back(n);
			// "kJ/kcal 264/63": Die Einheiten stehen davor, die Zahlen kommen immer zu zweit
			if (joule.empty() && kcal.empty() && s.find("kcal") != std::string::npos && s.find("kj") != std::string::npos && s.find("kj") < s.find("kcal"))
				for (std::size_t i = 0; i + 1 < bare.size(); i += 2) {
					joule.push_back(bare[i]);
					kcal.push_back(bare[i + 1]);
				}
			if (const Number* best = choose(joule); best && !out[std::size_t(Nutrient::Kilojoule)]) out[std::size_t(Nutrient::Kilojoule)] = valueOf(*best);
			if (const Number* best = choose(kcal); best && !out[std::size_t(Nutrient::Kcal)]) out[std::size_t(Nutrient::Kcal)] = valueOf(*best);
		}
		return out;
	}

	NutritionProgress NutritionReader::add(const CameraImage& image, std::uint64_t timestamp) {
		progress.nutrition.reset();
		if (timestamp < next_read) return progress;
		const auto begin = std::chrono::steady_clock::now();
		readings.push_back({timestamp, readTable(readText(image))});
		while (double(timestamp - readings.front().timestamp) / 1e6 > rules::table::kRemember) readings.pop_front();

		// Kein Bild entscheidet allein: Für jede Zeile zählt, was die meisten der letzten Bilder sagen
		std::array<std::vector<double>, kNutrients> possible;  // was genug Bilder zeigen
		for (std::size_t i = 0; i < kNutrients; ++i) {
			const auto all = candidates(Nutrient(i));
			const auto shown = std::ranges::count_if(readings, [&](const Reading& r) { return r.values[i].has_value(); });
			for (const auto& [value, supporting] : all)
				if (supporting >= rules::table::kPictures && float(supporting) >= rules::table::kAgree * float(shown)) possible[i].push_back(value);
			progress.rows[i] = {};
			progress.rows[i].found = readings.back().values[i];
			if (!all.empty()) std::tie(progress.rows[i].value, progress.rows[i].supporting) = all.front();
			progress.rows[i].sure = possible[i].size() == 1;
		}

		// Gleiche Lesefehler in jedem Bild und fehlende Kommas fallen auf, weil die Werte dann nicht zusammenpassen
		const auto of = [&](Nutrient n) -> std::vector<double>& { return possible[std::size_t(n)]; };
		for (const Nutrient n : {Nutrient::Fiber, Nutrient::Polyols})
			if (of(n).empty()) of(n).push_back(0);  // stehen nicht auf jeder Packung
		progress.energyFits = progress.sumFits = false;
		std::vector<Nutrition> fitting;
		for (const double kcal : of(Nutrient::Kcal))
			for (const double joule : of(Nutrient::Kilojoule)) {
				if (std::abs(joule / 4.184 - kcal) > rules::table::kEnergyPart * kcal + rules::table::kEnergyMore) continue;
				progress.energyFits = true;
				for (const double fat : of(Nutrient::Fat))
					for (const double carbs : of(Nutrient::Carbs))
						for (const double protein : of(Nutrient::Protein))
							for (const double fiber : of(Nutrient::Fiber))
								for (const double polyols : of(Nutrient::Polyols)) {
									const double sum = 9 * fat + 4 * (carbs - polyols) + 2.4 * polyols + 4 * protein + 2 * fiber;
									if (polyols > carbs || fat + carbs + protein > 101 || std::abs(sum - kcal) > rules::table::kSumPart * kcal + rules::table::kSumMore || !plausible({kcal, protein})) continue;
									if (fitting.empty())  // die mit den meisten Bildern zuerst
										for (const auto& [n, value] : {std::pair{Nutrient::Fat, fat}, {Nutrient::Carbs, carbs}, {Nutrient::Protein, protein}}) {
											progress.rows[std::size_t(n)].value = value;
											progress.rows[std::size_t(n)].sure = true;
										}
									fitting.push_back({kcal, protein});
								}
			}
		progress.sumFits = !fitting.empty();
		const auto now = std::ranges::count_if(progress.rows, [](const NutritionRow& r) { return r.found && r.value && (r.found->value == *r.value || (r.found->comma_lost && r.found->value / 10 == *r.value)); });
		// Geht es auf mehrere Arten auf, weiß er es noch nicht
		if (now >= rules::table::kRowsNow && progress.sumFits && std::ranges::all_of(fitting, [&](const Nutrition& n) { return n.kcal == fitting[0].kcal && n.protein == fitting[0].protein; })) progress.nutrition = fitting[0];

		progress.width = image.width;
		progress.height = image.height;
		progress.timestamp = timestamp;
		++progress.frames;
		progress.took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
		next_read = timestamp + std::uint64_t(progress.took * 1000);
		return progress;
	}

	std::vector<std::pair<double, int>> NutritionReader::candidates(Nutrient n) const {
		std::map<double, int, std::greater<>> votes;
		for (const Reading& r : readings)
			if (const auto& found = r.values[std::size_t(n)]) {
				++votes[found->value];
				if (found->comma_lost && n != Nutrient::Kcal && n != Nutrient::Kilojoule) ++votes[found->value / 10];
			}
		std::vector<std::pair<double, int>> out(votes.begin(), votes.end());
		std::ranges::stable_sort(out, std::greater{}, &std::pair<double, int>::second);
		return out;
	}
}  // namespace tagwerk
