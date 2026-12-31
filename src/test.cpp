#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <thread>
#include <tuple>

#include "barcode.h"
#include "download.h"
#include "images.h"
#include "lidl.h"
#include "log.h"
#include "mensa.h"
#include "motion_graph.h"
#include "nutrition.h"
#include "nutrition_reader.h"
#include "pictures.h"
#include "product.h"
#include "recipes.h"
#include "rules.h"
#include "scanner/color.h"
#include "scanner/scanner.h"
#include "secrets.h"
#include "src/camera/clock.h"
#include "src/camera/turned.h"
#include "sync.h"
#include "uuid.h"
#include "versions.h"
#include "video.h"
#include "zip.h"

using namespace tagwerk;

static int failures = 0;
#define CHECK(x) \
	do { \
		if (!(x)) { \
			std::printf("FEHLER Zeile %d: %s\n", __LINE__, #x); \
			++failures; \
		} \
	} while (false)

// Beispiele nur für die Tests, die App selbst kennt keine eingebauten Lebensmittel
static const std::vector<Food>& builtinFoods() {
	// Übliche Durchschnittswerte; Packungsangaben sind genauer.
	static const std::vector<Food> foods{
	    {"Apfel", 52, 0.3, 170, "Stück"},
	    {"Banane", 90, 1.1, 120, "Stück", "", "", "4011"},
	    {"Brötchen", 270, 9, 60, "Stück"},
	    {"Brokkoli", 34, 2.8, 250, "Portion", "", "", "4060"},
	    {"Ei", 150, 12.7, 55, "Stück"},
	    {"Gemischtes Gemüse", 35, 2.2, 250, "Portion"},
	    {"Gemüsemaultaschen", 190, 6.5, 250, "Portion"},
	    {"Haferflocken", 370, 13.5, 40, "Portion"},
	    {"Hähnchenbrust (roh)", 108, 23, 200, "Portion"},
	    {"Kartoffeln", 77, 2, 350, "Portion"},
	    {"Kidneybohnen (Dose)", 105, 7.5, 200, "Portion"},
	    {"Lachsfilet", 200, 20, 150, "Stück"},
	    {"Milch 1,5 %", 47, 3.4, 200, "Glas"},
	    {"Nüsse", 620, 18, 15, "kleine Handvoll"},
	    {"Öl", 884, 0, 10, "EL"},
	    {"Passierte Tomaten", 32, 1.5, 250, "Portion"},
	    {"Putenaufschnitt", 105, 21, 80, "Portion"},
	    {"Räucherlachs", 180, 21, 80, "Portion"},
	    {"Reis (trocken)", 350, 7.5, 80, "Portion"},
	    {"Rote Linsen (trocken)", 340, 24, 60, "Portion"},
	    {"Salat", 20, 1.2, 150, "Schüssel"},
	    {"Skyr", 63, 11, 250, "Portion"},
	    {"Thunfisch (eigener Saft)", 110, 25, 130, "Dose"},
	    {"Vollkornbrot", 215, 7.5, 50, "Scheibe"},
	    {"Vollkornnudeln (trocken)", 345, 13, 80, "Portion"},
	    {"Wrap", 300, 8, 60, "Stück"},
	    {"Avocado", 160, 2, 150, "Stück"},
	    {"Birne", 55, 0.4, 170, "Stück"},
	    {"Butter", 741, 0.7, 10, "Portion"},
	    {"Champignons", 22, 3, 150, "Portion"},
	    {"Erdbeeren", 32, 0.7, 150, "Portion"},
	    {"Gurke", 12, 0.6, 150, "Portion"},
	    {"Karotten", 38, 0.9, 80, "Stück"},
	    {"Kichererbsen (Dose)", 120, 7, 200, "Portion"},
	    {"Magerquark", 67, 12, 250, "Portion"},
	    {"Naturjoghurt 3,5 %", 65, 3.9, 150, "Portion"},
	    {"Orange", 47, 0.9, 180, "Stück"},
	    {"Paprika", 32, 1, 150, "Stück"},
	    {"Rinderhackfleisch", 220, 19, 150, "Portion"},
	    {"Süßkartoffeln", 86, 1.6, 300, "Portion"},
	    {"Toastbrot", 260, 8, 25, "Scheibe"},
	    {"Tomaten", 18, 0.9, 80, "Stück"},
	    {"Vollmilch 3,5 %", 65, 3.4, 200, "Glas"},
	    {"Weintrauben", 70, 0.7, 150, "Portion"},
	    {"Zucchini", 19, 1.6, 200, "Stück"},
	    {"Zwiebeln", 40, 1.2, 80, "Stück"},
	};
	return foods;
}

static const Food& builtinFood(const std::string& name) {
	for (const Food& f : builtinFoods())
		if (f.name == name) return f;
	throw std::logic_error("Unbekanntes Lebensmittel: " + name);
}

// Statt der Texterkennung, wie src/text/mac.mm: was im Bild stehen soll
static std::vector<TextBox> written;
bool tagwerk::canReadText() { return true; }
std::vector<TextBox> tagwerk::readText(const CameraImage&) { return written; }

// Statt der echten Kamera, wie src/camera/mac.mm: Hier gibt der Test die Bilder hinein
namespace {
	std::function<void(const std::shared_ptr<const CameraImage>&)> feed;
	std::string opened;
}  // namespace
struct Camera::System {
	State state = State::Off;
};
Camera::Camera() : system(std::make_unique<System>()) {
	feed = [this](const std::shared_ptr<const CameraImage>& image) { std::atomic_load(&images_subject)->get_observer().on_next(image); };
}
Camera::~Camera() = default;
bool Camera::available() const { return true; }
std::vector<CameraDevice> CameraDevices::find() { return {{"a", "Hinten"}, {"b", "Vorne"}}; }
Camera::State Camera::state() const { return system->state; }
void Camera::open(const std::string& deviceId) {
	opened = deviceId;
	system->state = State::Running;
}
void Camera::close() { system->state = State::Off; }

int main() {
	const Date monday = *parseDate("2026-12-28");
	const auto dir = std::filesystem::temp_directory_path() / "tagwerk_test";
	std::filesystem::remove_all(dir);
	const std::string path = (dir / "daten").string();

	// Datum und Zahlen
	CHECK(longDate(monday) == "Montag, 28. Dezember 2026");
	CHECK(isoDate(monday + days(4)) == "2027-01-01");
	CHECK(!parseDate("2026-02-30") && !parseDate("") && !parseDate("2026-12-28x"));
	CHECK(number(2350) == "2.350" && number(-0.04, 1) == "0,0" && number(82.46, 1) == "82,5");
	CHECK(number(1234567.5, 1) == "1.234.567,5" && number(-150) == "-150");

	Store store(path, monday);
	CHECK(store.load().empty());

	// Rezepte: bekannte Zutaten, sinnvolle Werte, jede Zutat genau einmal als Startknoten
	CHECK(store.recipes().size() == 10 && store.training().size() == 6);
	for (const RecipeData& recipe : store.recipes()) {
		std::vector<std::string> missing;
		const Nutrition n = nutritionOf(recipe, builtinFoods(), &missing);
		CHECK(missing.empty() && n.kcal > 400 && n.kcal < 1000 && n.protein >= 25);
		const Flow flow = flowOf(recipe, builtinFoods());
		CHECK(flow.nodes.size() == recipe.parts.size() + recipe.steps.size() + 1);
		std::vector<int> used(flow.nodes.size(), 0);
		for (size_t i = 0; i < flow.nodes.size(); ++i) {
			const FlowNode& node = flow.nodes[i];
			CHECK(node.start >= 0 && !node.text.empty() && (!node.ingredient() || (!node.amount.empty() && node.inputs.empty())));
			for (const int in : node.inputs) {
				CHECK(in < int(i));
				++used[size_t(in)];
				CHECK(flow.nodes[size_t(in)].start + flow.nodes[size_t(in)].minutes == node.start);
			}
			for (const int in : node.shared) CHECK(in < int(i) && flow.nodes[size_t(in)].ingredient() && node.text.find("½ EL Öl") != std::string::npos);
		}
		for (size_t i = 0; i + 1 < used.size(); ++i) CHECK(used[i] == 1);
		std::printf("Mahlzeit %-40s %2d Min., %4.0f kcal, %2.0f g\n", recipe.name.c_str(), flow.minutes, n.kcal, n.protein);
	}
	CHECK(amountText(builtinFood("Vollkornbrot"), 150) == "3 Scheiben" && amountText(builtinFood("Skyr"), 150) == "150 g");
	{
		// Eigenes Rezept auf Basis eines eigenen Lebensmittels
		RecipeData own{"Testbrei", 2, "warm", {{"Haferzeug", 100, "", true, 0}, {"Salz", 0, "etwas", false, 1}}, {{"Mischen", 2, 1}, {"Kochen", 5, 2}, {"Ruhen", 3}}};
		own.parts[1].also = 0;
		store.addFood({"Haferzeug", 400, 10, 50, "EL"});
		store.setRecipe("", own);
		CHECK(std::abs(nutritionOf(own, store.foods()).kcal - 400) < 1e-9 && flowOf(own, store.foods()).minutes == 10);
		store.removeFood("Haferzeug");
		store.addFood({"Haferflocken fein", 400, 10, 50, "EL"});
		store.renameFood("Haferzeug", "Haferflocken fein");
		store.removeFood("Haferflocken fein");
		own.removeStep(1);  // Salz und Mischen rücken zum Ruhen weiter
		CHECK(own.steps.size() == 2 && own.steps[0].into == 1 && own.parts[1].into == 1 && own.parts[1].also == 0);
		store.setExercise("Plank", {"Unterarmstütz", 4, "60 Sek.", {"atmen"}, "ruhig", 2.5, "Plank", {{"Hoch", 0}, {"Halten", 60}}});
		store.moveExerciseUp(5);
		store.setSession("", {"Kurz", 90, {"Liegestütze"}});
	}

	// Speichern und Laden
	store.addFood({"Käsefreies Müsli", 380.5, 11, 60, "Portion"});
	store.edit(monday).addWeighing({20 * 60, 85.1, 1.4, "Hose, T-Shirt, Hoodie"});
	store.edit(monday).addWeighing({7 * 60 + 5, 83.4});
	store.settings.clothes[2] = 0.75;
	store.edit(monday).entries.push_back({750, "Suppe", {300, 12}});
	store.edit(monday).setsDone["Liegestütze"] = {5, 7.5};
	store.setExercise("Liegestütze", {"Push-ups", 3, "8–15", {}, "", 0, "Liegestütze"});
	store.edit(monday).addBelly({1200, 95.5});
	store.edit(monday).addBelly({425, 94.5});  // nichts wird ersetzt
	CHECK(sportText(store.day(monday)) == "Kraftübungen" && sportText(store.day(monday + days(1))).empty());
	store.setSport("", {"Badminton", 75, "Halle"});
	store.edit(monday + days(1)).addSport({"Badminton", 80, 18 * 60});
	store.edit(monday + days(1)).addSport({"Schwimmen", 40, 7 * 60});
	store.setSport("Badminton", {"Federball", 75, "Halle"});
	store.settings.targetKcal = 2200;
	CHECK(store.save());
	Store loaded(path, monday + days(30));
	CHECK(loaded.load().empty());
	CHECK(std::abs(*loaded.day(monday).weight() - 83.475) < 1e-9 && loaded.day(monday).setsDone.at("Push-ups").mask == 5 && loaded.day(monday).setsDone.at("Push-ups").kg == 7.5);
	CHECK(lastWorkout(loaded, "Push-ups", monday + days(3))->second.count() == 2 && !lastWorkout(loaded, "Push-ups", monday));
	CHECK(loaded.training().size() == 6 && loaded.training()[4].name == "Unterarmstütz" && loaded.training()[4].kg == 2.5 && loaded.training()[4].steps.size() == 2 && loaded.training()[4].steps[1].seconds == 60 &&
	      loaded.training()[4].cues[0] == "atmen");
	CHECK(loaded.recipes().size() == 11);
	CHECK(loaded.sessions().size() == 2 && loaded.sessions()[0].exercises[1] == "Push-ups" && loaded.sessions()[0].exercises[5] == "Unterarmstütz" && loaded.sessions()[1].pause == 90);
	loaded.removeExercise("Push-ups");
	CHECK(loaded.sessions()[0].exercises.size() == 5 && loaded.sessions()[1].exercises.empty());
	for (const RecipeData& r : loaded.recipes())
		if (r.name == "Testbrei") CHECK(r.portions == 2 && r.parts[0].name == "Haferflocken fein" && r.parts[1].also == 0 && r.parts[1].into == 1 && r.steps[0].into == 1 && r.steps[2].into == -1 && r.note == "warm");
	CHECK(loaded.day(monday).belly() == 95 && loaded.day(monday).bellies.size() == 2 && loaded.day(monday).bellies[0].minute == 425);
	CHECK(sportText(loaded.day(monday + days(1))) == "Schwimmen 40 Min., Federball 80 Min.");
	CHECK(loaded.day(monday + days(1)).sports[1].start == 1080 && loaded.sports().size() == 5 && loaded.sports()[0].name == "Federball" && loaded.sports()[0].note == "Halle");
	CHECK(loaded.day(monday).entries[0].minute == 750 && loaded.day(monday).entries[0].name == "Suppe");
	CHECK(loaded.day(monday).weighings.size() == 2 && loaded.day(monday).weighings[1].worn == "Hose, T-Shirt, Hoodie");
	CHECK(std::abs(loaded.day(monday).weighings[1].net() - 83.55) < 1e-9 && loaded.settings.clothes[2] == 0.75);
	{
		std::ifstream file(path + "/v2/gewicht.json");
		const std::string text(std::istreambuf_iterator<char>(file), {});
		CHECK(text.find("\"hose\": true") != std::string::npos && text.find("\"hoodie\": false") != std::string::npos);
		CHECK(text.find("kleidung") == std::string::npos);
		loaded.settings.clothes = {1, 1, 1};  // neue Einstellung gilt für alle Messungen
		loaded.updateClothes();
		CHECK(std::abs(loaded.day(monday).weighings[1].net() - 82.1) < 1e-9 && std::abs(*loaded.day(monday).weight() - 82.75) < 1e-9);
	}
	CHECK(parseTime("07:05") == 425 && timeText(425) == "07:05" && !parseTime("24:00") && !parseTime("7") && !parseTime("12:60"));
	CHECK(loaded.day(monday).entries.size() == 1 && loaded.settings.targetKcal == 2200);
	CHECK(loaded.foods().size() == 1);

	// Dateien der ersten Version mit nur einem Gewicht pro Tag
	const auto writeOld = [](const std::string& folder, const std::string& text) {
		std::filesystem::create_directories(folder);
		std::ofstream(folder + "/daten.json") << text;
	};
	writeOld(path + "-alt", R"({"settings":{"targetKcal":2100},"foods":[],"receiptNames":{"xy":""},"days":{"2026-12-28":
        {"weight":82.5,"belly":95,"work":false,"sets":{"1":3},"entries":[{"slot":3,"name":"A","kcal":5,"protein":1}]}}})");
	for (int start = 0; start < 2; ++start)  // erst aufteilen, dann aus den einzelnen Dateien lesen
	{
		Store old(path + "-alt", monday + days(start));
		CHECK(old.load().empty() && old.day(monday).weight() == 82.5 && old.day(monday).belly() == 95 && old.day(monday).bellies[0].minute == -1);
		CHECK(old.settings.targetKcal == 2100);
		CHECK(old.day(monday).setsDone.at("Liegestütze").mask == 3);
		CHECK(old.day(monday).entries.at(0).minute == -1);
		CHECK(!std::filesystem::exists(path + "-alt/daten.json") && std::filesystem::exists(path + "-alt/daten.json.alt"));
		CHECK(std::filesystem::exists(path + "-alt/v2/gewicht.json") && std::filesystem::exists(path + "-alt/v2/bauchumfang.json"));
	}

	const auto product = parseProduct(R"({"product":{"product_name":"Skyr Natur","brands":"Muster, X",
        "serving_quantity":"150","nutriments":{"energy_100g":264,"proteins_100g":"11"}}})");
	CHECK(product && product->name == "Muster Skyr Natur" && product->portion == 150 && product->per100);
	CHECK(product && product->per100 && std::abs(product->per100->kcal - 63.1) < .1 && product->per100->protein == 11);
	CHECK(!parseProduct("{\"status\":0}") && !parseProduct("<html>"));
	const auto bare = parseProduct(R"({"product":{"product_name":"Ohne Werte"}})");
	CHECK(bare && !bare->per100);

	// Stück oder Gramm am Namen erkennen
	const auto unit = [](const char* name) {
		const auto g = guessUnit(name);
		return g ? g->unit : std::string();
	};
	CHECK(unit("Grafschafter Weizenbrötchen") == "Stück" && unit("6 Eier, Bodenhaltung") == "Stück");
	CHECK(unit("Äpfel") == "Stück" && unit("Vollkorn-Wraps") == "Stück" && unit("BRÖTCHEN") == "Stück");
	CHECK(unit("Vollkornbrot") == "Scheibe" && unit("Buttertoast") == "Scheibe");
	CHECK(guessUnit("Knäckebrot")->grams == 10);
	for (const char* name : {"Milbona Skyr Apfel", "Bananenchips", "Apfelsaft", "Apfelmus", "Basmati Reis", "Hähnchenbrust", "Leipziger Allerlei", "Eiersalat", "Brotaufstrich Paprika", "Haferflocken", ""}) CHECK(!guessUnit(name));

	CHECK(unit("Bürger Gemüse-Maultaschen") == "Stück" && unit("Rote Zwiebeln") == "Stück" && guessUnit("Zwiebel")->grams == 80 && unit("Knoblauch") == "Zehe" && unit("Zitrone") == "Stück");
	for (const char* name : {"Passierte Tomaten", "Röstzwiebeln", "Knoblauch Granulat", "Zwiebelpulver", "Paprikapulver", "Zitronensaft", "Geschälte Tomaten"}) CHECK(!guessUnit(name));
	CHECK(amountText({"Rote Zwiebeln", 43, 1.3, 80, "Stück"}, 80) == "1 Stück" && amountText({"Rote Zwiebeln", 43, 1.3, 80, "Stück"}, 90) == "90 g");
	CHECK(unitName("Zehe", 2) == "Zehen");

	// Abhaken: 0 und 1 kommen in 2, 2 und 3 in 4, 1 zur Hälfte auch in 5, alles in 6
	{
		Flow f;
		f.nodes = {{"A"}, {"B"}, {"S1", "", true, 1, {0, 1}}, {"C"}, {"S2", "", true, 1, {2, 3}}, {"S3", "", true, 1, {}, {1}}, {"Fertig", "", true, 0, {4, 5}}};
		std::set<int> done;
		toggleDone(f, done, 4);
		CHECK((done == std::set<int>{0, 1, 2, 3, 4}));
		toggleDone(f, done, 0);  // ohne A sind S1, S2 und Fertig auch nicht erledigt
		CHECK((done == std::set<int>{1, 3}));
		toggleDone(f, done, 6);
		CHECK(done.size() == 7);
		toggleDone(f, done, 1);
		CHECK((done == std::set<int>{0, 3}));
		toggleDone(f, done, 9);
		CHECK(done.size() == 2);
	}

	// Mahlzeiten suchen und filtern
	{
		Food egg{"Ei", 156, 13, 55, "Stück"}, salt{"Bad Reichenhaller Salz", 0, 0, 2, "Portion"}, oil{"Olivenöl", 821, 0, 10, "EL"}, pasta{"Nudeln", 350, 15, 100, "Portion"};
		egg.article = "4711";
		const std::vector<Food> f{egg, salt, oil, pasta};
		const std::vector<RecipeData> all{{"A", 1, "", {{"Ei", 200}, {"Bad Reichenhaller Salz", 1}}, {{"Braten", 10, -1}}},
		    {"B", 2, "", {{"Nudeln", 200}, {"Olivenöl", 10}, {"Bad Reichenhaller Salz", 1}, {"Oregano", 0, "1 TL", false}}, {{"Kochen", 30, -1}}}, {"C", 1, "", {{"Fehlt", 100}}}};
		const auto names = [&](const RecipeFilter& x) {
			std::string out;
			for (const auto& r : findRecipes(all, f, x)) out += r.name;
			return out;
		};
		CHECK(names({}) == "ABC" && names({"ei"}) == "A" && names({"reichen"}) == "AB" && names({"öl"}) == "B" && names({"OREGANO nudel"}) == "B");
		CHECK(names({"4711"}) == "A" && names({"ei nudel"}).empty());
		CHECK(names({"", {"Bad Reichenhaller Salz"}}) == "AB" && names({"", {"Ei", "Nudeln"}}).empty());
		CHECK(names({"", {}, 350}) == "A" && names({"", {}, 0, 20}) == "A" && names({"", {}, 0, 0, 15}) == "AC");
		CHECK(names({"", {}, 0, 0, 0, RecipeFilter::Sort::Kcal}) == "ABC" && names({"", {}, 0, 0, 0, RecipeFilter::Sort::Minutes}) == "CAB");
		CHECK(names({"", {}, 0, 0, 0, RecipeFilter::Sort::Protein}) == "ABC");
	}

	// Ton ist an, bis man ihn ausschaltet
	{
		const std::string folder = path + "-ton";
		std::filesystem::remove_all(folder);
		Store a(folder, monday);
		CHECK(a.settings.sound);
		a.settings.sound = false;
		CHECK(a.save());
		Store b(folder, monday);
		CHECK(b.load().empty() && !b.settings.sound);
	}

	// Session läuft nach Plan
	{
		const std::vector<Exercise> list{{"Knie", 2, "5 pro Bein"}, {"Plank", 1, "30–60 Sek."}};
		std::vector<Exercise> l = list;
		l[0].oneSided = true;
		CHECK(setSeconds(l[0]) == 20 && setSeconds(l[1]) == 60 && setSeconds({"x", 1, "1–2 Min."}) == 120 && setSeconds({"x"}) == 40);
		CHECK(setSeconds({"x", 3, "8–12", {}, "", 0, "", {{"runter", 2}, {"hoch", 1}}}) == 36);
		SessionRun::Sets sets;
		SessionRun r;
		r.start(l, sets, 1000);
		const auto plan = r.plan(l, sets, 30, 1000);
		// 10 bereit, 20 links, 5 Wechsel, 20 rechts, 30 Pause, 45 zweiter Satz, 30 Pause, 60 Plank
		CHECK(plan[0].first == 1000 && plan[0].second == 1130 && plan[1] == std::pair(1160LL, 1220LL));
		CHECK(!r.advance(l, sets, 30, 1009) && r.phase == SessionRun::Phase::Ready);
		CHECK(!r.advance(l, sets, 30, 1036) && r.right);
		CHECK(r.advance(l, sets, 30, 1055) && sets["Knie"].mask == 1 && sets["Knie"].at[0] == 1055 && r.phase == SessionRun::Phase::Pause);
		CHECK(r.plan(l, sets, 30, 1060)[1] == plan[1]);                                            // Plan bleibt, solange nichts abweicht
		CHECK(r.advance(l, sets, 30, 5000) && r.finished == 1220 && sets["Plank"].at[0] == 1220);  // alles nachgeholt
		r.back(l, sets, 5000);
		CHECK(r.finished == 0 && r.at == 1 && sets["Plank"].mask == 0 && r.openCount(l[1], sets) == 1);
		r.skip(l, sets, 5005);
		CHECK(r.finished == 5005 && sets["Plank"].mask == 0);

		sets.clear();
		r.start(l, sets, 0);
		r.choose(1, 3);  // andere Reihenfolge
		CHECK(r.advance(l, sets, 30, 73) && sets["Plank"].mask == 1 && r.at == 0);
		r.until += 30;  // länger Pause
		CHECK(!r.advance(l, sets, 30, 132) && r.phase == SessionRun::Phase::Pause);
		CHECK(!r.complete(l, sets, 30, 133) && r.phase == SessionRun::Phase::Work);
		r.remove({"Plank", 0}, sets);
		CHECK(sets["Plank"].mask == 0 && r.openCount(l[1], sets) == 0);

		const std::string folder = path + "-geschafft";
		std::filesystem::remove_all(folder);
		Store a(folder, monday);
		Workout w{0b11, 8};
		w.reps[1] = 6;
		a.edit(monday).setsDone["Rudern"] = w;
		CHECK(a.save());
		Store b(folder, monday);
		const std::map<int, int> wanted{{1, 6}};
		CHECK(b.load().empty() && b.day(monday).setsDone.at("Rudern").reps == wanted);
	}

	// Einseitig oder beidseitig
	{
		const std::string folder = path + "-seite";
		std::filesystem::remove_all(folder);
		std::filesystem::create_directories(folder);
		std::ofstream(folder + "/uebungen.json") << R"([{"name":"Beine","saetze":3,"wiederholungen":"8","animation":"Bulgarische Kniebeuge"},
            {"name":"Rudern","saetze":3,"animation":"Rudern mit Rucksack"},{"name":"Curls","saetze":2,"wiederholungen":"10 pro Arm"}])";
		Store a(folder, monday);
		CHECK(a.load().empty() && a.training().size() == 3);
		CHECK(a.training()[0].oneSided && a.training()[0].how == "ein Bein nach dem anderen" && !a.training()[1].oneSided && a.training()[2].oneSided);
		CHECK(sideText(a.training()[0]) == "einseitig, ein Bein nach dem anderen · 3 Sätze je Seite, zusammen 6 Durchgänge");
		CHECK(sideText(a.training()[1]) == "beidseitig, beide Hände gleichzeitig");
		CHECK(sideName(a.training()[0], false) == "Linkes Bein" && sideName(a.training()[2], true) == "Rechter Arm");
		Exercise e = a.training()[1];
		e.oneSided = true;  // einarmig, selbst geändert
		e.how = "";
		a.setExercise("Rudern", e);
		CHECK(a.save());
		Store b(folder, monday);
		CHECK(b.load().empty() && b.training()[1].oneSided && b.training()[1].how.empty() && sideName(b.training()[1], false) == "Linke Seite");
	}

	// Uhrzeit der Sätze
	{
		const std::string folder = path + "-saetze";
		std::filesystem::remove_all(folder);
		Store a(folder, monday);
		Workout w{0b101, 8};
		w.at[2] = 1798512000;  // Satz 1 ohne Zeit
		a.edit(monday).setsDone["Rudern"] = w;
		a.edit(monday).setsDone["Plank"] = {1, 0};
		CHECK(a.save());
		Store b(folder, monday);
		CHECK(b.load().empty());
		const auto& done = b.day(monday).setsDone;
		CHECK(done.at("Rudern").mask == 0b101 && done.at("Rudern").at.size() == 1 && done.at("Rudern").at.at(2) == 1798512000 && done.at("Plank").at.empty());
	}

	// Trainingsuhr
	{
		const Date day = *parseDate("2026-12-29");
		const long long ten = stampOf(day, 600);
		TrainingClock c{ten};
		CHECK(c.seconds(ten + 90) == 90 && clockText(90) == "1:30" && clockText(3725) == "1:02:05");
		c.pause(ten + 600);
		CHECK(c.seconds(ten + 900) == 600 && c.breakSeconds(ten + 900) == 300);
		c.resume(ten + 900);
		CHECK(c.seconds(ten + 1200) == 900);
		c.setStart(590, ten + 1200);  // 10 Minuten zu spät gedrückt
		CHECK(c.seconds(ten + 1200) == 1500);
		c.finish(ten + 1800);
		CHECK(c.seconds(ten + 9999) == 2100 && c.breakSince == 0);
		c.setEnd(620, ten + 9999);  // schon um 10:20 fertig
		CHECK(c.seconds(ten + 9999) == 1500);
		c.setEnd(1000, ten + 1800);  // Zukunft geht nicht
		CHECK(c.end == ten + 1800);
		const long long night = stampOf(day, 20);  // nach Mitternacht, Start war gestern um 23:40
		TrainingClock n{night};
		n.setStart(1420, night);
		CHECK(n.start == stampOf(day - days(1), 1420) && n.seconds(night) == 2400);
		n.setEnd(10, night);
		CHECK(n.end == stampOf(day, 10));
	}

	// Anstrengung
	{
		const std::string folder = path + "-schwer";
		std::filesystem::remove_all(folder);
		Store a(folder, monday);
		a.setSession("", {"Ganz", 60, {"Plank"}});
		a.edit(monday).addSport({"Krafttraining", 42, 600, 7, "Ganz", 5});
		a.edit(monday).addSport({"Laufen", 30, 700});
		a.setSession("Ganz", {"Oben", 60, {"Plank"}});
		CHECK(a.save() && sportText(a.day(monday)) == "Krafttraining 42 Min. (7/10), Laufen 30 Min.");
		Store b(folder, monday);
		CHECK(b.load().empty() && b.day(monday).sports[0].effort == 7 && b.day(monday).sports[0].session == "Oben" && b.day(monday).sports[0].breaks == 5 && b.day(monday).sports[1].breaks == 0 && b.day(monday).sports[1].effort == 0);
		CHECK(effortText(7) == "7 von 10, schwer" && effortText(0).empty() && effortText(11).empty());
	}

	// Unix-Zeitstempel: hin und zurück, auch über die Zeitumstellung; alte Dateien mit Datum und Uhrzeit
	{
		for (const char* day : {"2026-12-29", "2026-07-01", "2026-03-28", "2026-03-30", "2026-10-26", "2028-02-29"})
			for (const int minute : {0, 203, 720, 1439}) CHECK(fromStamp(stampOf(*parseDate(day), minute)) == std::pair(*parseDate(day), minute));
		CHECK(stampOf(*parseDate("2026-12-29"), 61) - stampOf(*parseDate("2026-12-29"), 0) == 3660);
		const std::string folder = path + "-stempel";
		std::filesystem::remove_all(folder);
		std::filesystem::create_directories(folder);
		std::ofstream(folder + "/bauchumfang.json") << R"([{"datum":"2026-12-29","uhrzeit":"03:24","umfang_cm":96.0},{"datum":"2026-12-29","uhrzeit":"","umfang_cm":95}])";
		const Date day = *parseDate("2026-12-29");
		for (int round = 0; round < 2; ++round) {
			Store s(folder, day);
			CHECK(s.load().empty() && s.day(day).bellies.size() == 2 && s.day(day).bellies[0].minute == -1 && s.day(day).bellies[1].minute == 204);
			CHECK(s.save());
		}
		std::ifstream in(folder + "/v2/bauchumfang.json");
		const std::string text((std::istreambuf_iterator<char>(in)), {});
		CHECK(text.find("\"zeitstempel\": " + std::to_string(stampOf(day, 204))) != std::string::npos && text.find("uhrzeit") == std::string::npos);
	}

	// Gegessenes mit Zutaten
	{
		const std::vector<Food> f{{"Ei", 156, 13, 55, "Stück"}, {"Brot", 250, 10, 100, "Portion"}};
		const RecipeData r{"Eierbrot", 2, "", {{"Ei", 110}, {"Brot", 200}, {"Salz", 0, "etwas", false}}};
		const Entry e = entryOf(r, f, 0.5);  // halbe von zwei Portionen
		CHECK(e.parts.size() == 2 && std::abs(e.parts[0].grams - 27.5) < 1e-9 && std::abs(e.n.kcal - (42.9 + 125)) < 1e-9);
		CHECK(e.title() == "0,50 × Eierbrot" && entryOf(f[0], 110).title() == "2 Stück Ei" && entryOf(f[1], 80).name == "80 g Brot");
		const double kcal = nutritionOf(r, f).kcal, protein = nutritionOf(r, f).protein;
		Entry old{600, "2,00 × Eierbrot", {kcal, protein}};
		fillParts(old, {r}, f);
		CHECK(old.parts.size() == 2 && old.portions == 2 && old.minute == 600 && old.title() == "2 × Eierbrot");
		Entry other{600, "Eierbrot", {kcal + 50, protein}}, mensa{600, "Mensa: 200 g Eierbrot", {kcal, protein}};
		fillParts(other, {r}, f);
		fillParts(mensa, {r}, f);
		CHECK(other.parts.empty() && mensa.parts.empty() && mensa.portions == 1);
		const std::string folder = path + "-gegessen";
		std::filesystem::remove_all(folder);
		Store a(folder, monday);
		a.edit(monday).entries = {e, {-1, "Frei", {100, 5}}};
		CHECK(a.save());
		a.renameFood("Ei", "Bio-Ei");
		CHECK(a.day(monday).entries[0].parts[0].food == "Bio-Ei");
		Store b(folder, monday);
		CHECK(b.load().empty());
		const auto& read = b.day(monday).entries;
		CHECK(read.size() == 2 && read[0].portions == 0.5 && read[0].parts.size() == 2 && read[0].parts[1].food == "Brot" && read[0].parts[0].kcal100 == 156 && read[1].parts.empty() && read[1].portions == 1);
	}

	// Name aus den Zutaten
	{
		const std::vector<Food> f{{"Vollkornnudeln", 348, 15.6}, {"Golden Sun Rote Linsen", 339, 25.8}, {"Passierte Tomaten", 29, 1.2}, {"Milbona SKYR NATUR", 62.4, 11}, {"Bertolli Olivenöl Cucina neutral", 821, 0},
		    {"ORYZA Basmati & Wildreis im Glad", 356, 9.7}, {"Bürger Gemüse-Maultaschen", 178, 6.9}};
		const auto name = [&](std::vector<RecipePart> parts) { return nameFromParts({"", 1, "", std::move(parts)}, f); };
		CHECK(name({{"Passierte Tomaten", 250}, {"Golden Sun Rote Linsen", 60}, {"Vollkornnudeln", 80}, {"Bertolli Olivenöl Cucina neutral", 10}, {"Salz", 0, "etwas", false}}) == "Vollkornnudeln, Rote Linsen und Passierte Tomaten");
		CHECK(name({{"Milbona SKYR NATUR", 150}, {"ORYZA Basmati & Wildreis im Glad", 80}}) == "Basmati & Wildreis und Skyr");
		CHECK(name({{"Bürger Gemüse-Maultaschen", 240}}) == "Gemüse-Maultaschen" && name({}).empty());
		CHECK(name({{"Bertolli Olivenöl Cucina neutral", 10}}) == "Olivenöl Cucina" && name({{"Tee", 0, "1", false}}) == "Tee");
	}

	// Stück statt Gramm
	CHECK(piecesText(builtinFood("Brötchen"), 2) == "2 Stück Brötchen");
	CHECK(piecesText(builtinFood("Vollkornbrot"), 3) == "3 Scheiben Vollkornbrot");
	CHECK(piecesText(builtinFood("Vollkornbrot"), 1) == "1 Scheibe Vollkornbrot");
	CHECK(piecesText(builtinFood("Banane"), 0.5) == "0,5 Stück Banane");
	CHECK(piecesText(builtinFood("Banane"), 1.25) == "1,25 Stück Banane");
	{
		Store pieces(path + ".stück", monday);
		pieces.addFood({"Laugenstange", 300, 9, 85, "Stück"});
		CHECK(pieces.save());
		Store again(path + ".stück", monday);
		CHECK(again.load().empty() && again.ownFoods().size() == 1 && again.ownFoods()[0].portionName == "Stück");
	}

	// Eigene Lebensmittel: ersetzen, suchen, löschen
	store.addFood({"Käsefreies Müsli", 400, 12, 50, "Portion"});
	CHECK(store.ownFoods().size() == 1 && store.ownFoods()[0].kcal100 == 400);
	CHECK(matchesSearch("Käsefreies Müsli", "musli KASE") && matchesSearch("Öl", "öl") && matchesSearch("Öl", ""));
	CHECK(!matchesSearch("Käsefreies Müsli", "müsli skyr"));
	store.removeFood("Käsefreies Müsli");
	CHECK(store.foods().empty());  // nichts, was nicht selbst angelegt ist

	// Suche über Artikelnummer, PLU und Barcode
	const Food skyr{"Milbona Skyr", 62, 11, 200, "Portion", "4056489012345", "0083421", "5512, 94011"};
	CHECK(matchesFood(skyr, "0083421") && matchesFood(skyr, "5512") && matchesFood(skyr, "40564890"));
	CHECK(matchesFood(skyr, "skyr 5512") && matchesFood(skyr, "PLU 5512") && matchesFood(skyr, "milb"));
	CHECK(!matchesFood(skyr, "512") && !matchesFood(skyr, "4011") && !matchesFood(skyr, "müsli 5512"));
	CHECK(matchesFood(builtinFood("Banane"), "4011") && matchesFood(skyr, "PLU 94011"));
	CHECK(!matchesFood(skyr, "PLU 0083421") && !matchesFood(skyr, "PLU 4056489012345"));
	{
		Store numbers(path + ".nummer", monday);
		numbers.addFood(skyr);
		CHECK(numbers.save());
		Store again(path + ".nummer", monday);
		CHECK(again.load().empty() && again.ownFoods()[0].article == "0083421" && again.ownFoods()[0].plu == "5512, 94011");
		// Datei aus der Zeit mit nur einem Nummernfeld
		writeOld(path + "-nummer", R"({"settings":{},"days":{},"foods":[{"name":"X","kcal100":1,"protein100":1,"portion":1,"number":"0083421, 5512"}]})");
		Store old(path + "-nummer", monday);
		CHECK(old.load().empty() && old.ownFoods()[0].article == "0083421" && old.ownFoods()[0].plu == "5512");
	}

	// Bilder
	{
		Store pics(path, monday);
		const std::string image = pics.saveImage({1, 2, 3}, "Käse & Öl 3,5 % ");
		CHECK(image == "kaese-oel-3-5.jpg" && pics.loadImage(image) == std::vector<unsigned char>({1, 2, 3}));
		CHECK(pics.loadImage("../daten.json").empty() && pics.loadImage("").empty() && pics.loadImage("..").empty());
		const int version = pics.imageVersion();
		CHECK(pics.saveImage({4}, "Käse & Öl 3,5 %", image) == image && pics.loadImage(image).size() == 1);    // ersetzt
		CHECK(pics.imageVersion() != version && pics.saveImage({5}, "Käse-Öl 3.5") == "kaese-oel-3-5-2.jpg");  // nie überschreiben
		pics.removeImage("kaese-oel-3-5-2.jpg");
		pics.removeImage(image);
		CHECK(pics.loadImage(image).empty() && pics.saveImage({1}, "???") == "lebensmittel.jpg");
		pics.removeImage("lebensmittel.jpg");
		const auto good = parseProduct(R"({"product":{"image_front_small_url":"https://images.openfoodfacts.org/a.jpg"}})");
		const auto bad = parseProduct(R"({"product":{"image_front_small_url":"https://example.org/a.jpg"}})");
		CHECK(good && !good->imageUrl.empty() && bad && bad->imageUrl.empty());
	}

	// Der Kassenzettel ist weg. Seine alte Datei bleibt liegen, wie sie ist.
	{
		const std::string folder = path + ".zettel", old = folder + "/v2/kassenzettel.json", text = R"([{"zettel":"biobananen","lebensmittel":"Banane"}])";
		std::filesystem::remove_all(folder);
		std::filesystem::create_directories(folder + "/v2");
		std::ofstream(old) << text;
		Store shop(folder, monday);
		CHECK(shop.load().empty());
		shop.addFood({"Banane", 90, 1.1, 120, "Stück"});
		shop.addFood({"Mein Skyr", 62, 11, 200, "Portion"});
		shop.renameFood("Mein Skyr", "Lidl Skyr");
		shop.addFood({"Lidl Skyr", 62, 11, 200, "Portion"});  // gleicher Name: nur einmal
		CHECK(shop.save() && shop.ownFoods().size() == 2 && shop.foods().size() == 2);
		std::ifstream in(old);
		CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == text);
		const auto names = Store::fileNames();
		CHECK(std::find(names.begin(), names.end(), "kassenzettel.json") == names.end());  // auch der Abgleich fasst sie nicht an
		CHECK(similarKeys(plainKey("Skyr Natur 500g"), plainKey("Skyr Natun 500g")) && !similarKeys(plainKey("Milch 1,5%"), plainKey("Milch 3,5%")));
	}

	// Mensa
	{
		CHECK(mensaWeek(*parseDate("2026-12-18")) == "2026/51" && mensaWeek(*parseDate("2027-01-01")) == "2026/53");
		CHECK(mensaWeek(*parseDate("2027-01-07")) == "2027/01" && mensaWeek(*parseDate("2024-12-30")) == "2025/01");
		const auto menu = parseMensa(R"({"number":51,"year":2026,"days":[{"date":"2026-12-18","dishes":[
            {"name":"Pasta Bolognese","prices":{"students":{"base_price":0,"price_per_unit":0.9,"unit":"100g"},
             "staff":{"base_price":0,"price_per_unit":1.15,"unit":"100g"},"guests":null},"labels":[],"dish_type":"Pasta"},
            {"name":"Gegrilltes Putensteak (1 Stück) mit Paprikasauce","prices":{"students":{"base_price":1.0,
             "price_per_unit":0.9,"unit":"100g"}},"labels":[],"dish_type":"Grill"},
            {"name":"Pizza Salami","prices":{"students":{"base_price":5.0,"price_per_unit":0.0,"unit":"100g"}},
             "dish_type":"Pizza"}]}]})");
		CHECK(menu && menu->size() == 1 && !parseMensa("<html>") && !parseMensa("{}"));
		const auto& dishes = menu->begin()->second;
		CHECK(dishes.size() == 3 && std::abs(dishes[1].priceFor(300, 0) - 3.7) < 1e-9 && dishes[2].priceFor(400, 0) == 5);
		for (const MensaDish& d : dishes) CHECK(guessMensa(d).kcal100 > 100 && guessMensa(d).grams > 100);
		CHECK(guessMensa({"Gemüse", "Beilage"}).kcal100 == 45 && guessMensa({"Tomatensuppe", "Tagessupe, Brot, Obst"}).kcal100 < 80);
		std::vector<MensaPortion> plate{{dishes[1], 200}, {mensaSides()[0], 100}};
		CHECK(scaleToPrice(plate, 4.60, 0) && std::abs(plate[0].grams - 267) < 1 && std::abs(plate[1].grams - 133) < 1);
		CHECK(!scaleToPrice(plate, 0.5, 0));  // weniger als der feste Anteil

		Store mensa(path + "-mensa", monday);
		mensa.setMensaValue("Pasta Bolognese", {150, 8});
		mensa.settings.mensaGroup = 1;
		mensa.saveMenu("2026/51", "{}");
		CHECK(mensa.save());
		Store again(path + "-mensa", monday);
		CHECK(again.load().empty() && again.mensaValue("Pasta Bolognese")->protein == 8 && !again.mensaValue("X"));
		CHECK(again.settings.mensaGroup == 1 && again.loadMenu("2026/51") == "{}" && again.loadMenu("2026/50").empty());
	}

	// Artikelnummern von Lidl
	{
		const LidlIndex index = parseLidlIndex(
		    "<urlset><url><loc>https://sortiment.lidl.ch/de/fisch</loc></url>"
		    "<url><loc>https://sortiment.lidl.ch/de/catalog/product/view/id/15688</loc><image:image><image:loc>"
		    "https://sortiment.lidl.ch/media/a/1/7/176789_FKBF.jpg</image:loc><image:title>Br&#xF6;tli &amp; mehr</image:title>"
		    "</image:image></url><url><loc>https://example.org/x</loc><image:loc>https://example.org/1234_a.jpg</image:loc></url>");
		CHECK(index.size() == 1 && index.at(176789).name == "Brötli & mehr" && index.at(176789).page.ends_with("15688"));
		CHECK(readLidlIndex(lidlIndexText(index)).at(176789).image == index.at(176789).image && readLidlIndex("kaputt").empty());

		const std::string page =
		    "<title>High Protein Br&#xF6;tli mit Skyr  | Lidl Schweiz</title><p> PLU: 20920 </p><p> Artikelnr.: 176789 </p>"
		    "<div id=\"pdp-base-price\">pro 80g | 100g = 1.11 CHF</div><p>Weizen 12%. N&auml;hr. Nährwerte ø/100g: Energie 1169 kJ/280 kcal, "
		    "Fett 13,0 g, davon gesättigte Fettsäuren 1,7 g, Kohlenhydrate 12,0 g, Eiweiss 24,5 g, Salz 0,98 g.</p>";
		const auto a = parseLidlPage(page);
		CHECK(a && a->number == 176789 && a->name == "High Protein Brötli mit Skyr" && a->plu == "20920" && a->grams == 80 && a->piece());
		CHECK(a->per100 && a->per100->kcal == 280 && std::abs(a->per100->protein - 24.5) < 1e-9);
		const auto b = parseLidlPage("<title>Plätzli | Lidl</title>Artikelnr.: 5112462<div id=\"pdp-base-price\">pro 100g, ca. 200-400g</div>");
		CHECK(b && !b->per100 && b->grams == 0 && b->plu.empty() && !b->piece());
		CHECK(!parseLidlPage("<html>Wartung</html>") && !parseLidlPage(""));
		CHECK(lidlNumber(" 176789") == 176789 && lidlNumber("4011 176789") == 176789 && !lidlNumber("abc") && !lidlNumber("123") && !lidlNumber("8001505005707"));

		// Deutschland
		const std::string german = R"(<script type="application/ld+json">{"@type":"Product","sku":"11001365001","name":"Buttercroissant",
            "brand":{"@type":"Brand"},"image":["https://www.lidl.de/assets/a.png"]}</script><script id="__NUXT_DATA__">[
            {"erpNumber":1,"eans":2,"ians":3},"11001365",[4],[5],"20805692","121471",
            "\u003Ch4>N\u00e4hrwertdeklaration\u003C/h4>\u003Cstyle>table{width:100%;} td{padding-right: 30px; padding: 0.5rem; border-bottom: 0.0625rem solid #e3e4e5; color: #123456; margin: 0}\u003C/style>\u003Cp>je 100 ml\u003C/p>Energie 1215 kJ / 290 kcal Fett 7,0 g Eiwei\u00df 4,4 g",
            {"erpNumber":8,"eans":9,"ians":10},"999",[11],[12],"4000000000000","7777"]</script>)";
		const auto g = parseGermanPage(german);
		CHECK(g && g->id == "11001365" && g->name == "Buttercroissant" && g->numbers == std::vector<int>{121471});
		CHECK(g->barcodes == std::vector<std::string>{"20805692"} && g->per100 && g->per100->kcal == 290 && std::abs(g->per100->protein - 4.4) < 1e-9);
		CHECK(!parseGermanPage("") && !parseGermanPage("<script type=\"application/ld+json\">{kaputt</script>"));
		const GermanIndex saved = readGermanIndex(germanIndexText({"2026-12-29", {*g}}));
		CHECK(saved.date == "2026-12-29" && saved.find(121471) && saved.find(121471)->barcodes == g->barcodes && !saved.find(7777));
		CHECK(readGermanIndex("kaputt").articles.empty() && readGermanIndex("{}").articles.empty());
		const auto pages = germanPages("<loc>https://www.lidl.de/p/a-b/p11001365</loc><loc>https://www.lidl.de/p/x/p100397895</loc><loc>https://x.org/p/p11001366</loc>");
		CHECK(pages.size() == 1 && germanId(pages[0]) == "11001365" && lidlNumber("100397895") == 100397895);

		const auto hits = parseProductSearch(R"({"hits":[{"product_name":"Frischkäse","brands":["xx:milbona"],"nutriments":
            {"energy-kcal_100g":226,"proteins_100g":5.2}},{"product_name":"Ohne"}]})");
		CHECK(hits.size() == 1 && hits[0].name == "Frischkäse" && hits[0].per100->kcal == 226 && parseProductSearch("x").empty());
		CHECK(productSearchUrl("Brötli (Co)").find("q=Br%C3%B6tli%20%20Co%20%20nutriments") != std::string::npos);
	}

	// Mahlzeit ohne Ablauf: alles führt in einen Endzustand
	{
		const RecipeData plain{"Müsli", 1, "", {{"Haferflocken", 40}, {"Banane", 120}, {"Zimt", 0, "etwas", false}}};
		const Flow flow = flowOf(plain, builtinFoods());
		CHECK(flow.nodes.size() == 4 && flow.minutes == 0 && flow.nodes.back().inputs.size() == 3);
		CHECK(flow.nodes.back().text == "Fertig: Müsli" && flow.nodes.back().step);
	}

	// Nur ein Teil des Ablaufs ist in der Datei festgelegt, der Rest geht von selbst in den Endzustand
	{
		const std::string folder = path + "-teilweise";
		std::filesystem::create_directories(folder);
		std::ofstream(folder + "/mahlzeiten.json") << R"([{"name":"Frühstück","zutaten":[
            {"lebensmittel":"Ei","gramm":110,"in_schritt":1},{"lebensmittel":"Vollkornbrot","gramm":100},{"zutat":"Salz"}],
            "schritte":[{"text":"Eier kochen","minuten":9},{"text":"Tisch decken"}]}])";
		Store s(folder, monday);
		CHECK(s.load().empty() && s.recipes().size() == 1);
		const Flow flow = flowOf(s.recipes()[0], builtinFoods());
		CHECK(flow.nodes.size() == 6 && flow.nodes.back().text == "Fertig: Frühstück" && flow.nodes.back().inputs.size() == 4);
		CHECK(flow.minutes == 9 && flow.nodes[1].text == "Eier kochen" && flow.nodes[1].inputs.size() == 1);
	}

	// Daten früherer Versionen ziehen um, ohne etwas zu überschreiben
	{
		namespace fs = std::filesystem;
		const std::string folder = path + "-umzug";
		fs::remove_all(folder);
		fs::create_directories(folder + "/bilder/lebensmittel");
		std::ofstream(folder + "/rezepte.json") << R"([{"name":"Müsli","zutaten":[{"lebensmittel":"Banane","gramm":120}]}])";
		std::ofstream(folder + "/bilder/bild-1.jpg") << "eins";
		std::ofstream(folder + "/bilder/bild-2.jpg") << "alt";
		std::ofstream(folder + "/bilder/lebensmittel/bild-2.jpg") << "neuer";
		std::ofstream(folder + "/essen.json") << R"([{"datum":"2026-12-28","mahlzeit":"Mittagessen","name":"Alt","kcal":500,"eiweiss_g":20}])";
		Store s(folder, monday);
		CHECK(s.load().empty() && s.recipes().size() == 1 && s.recipes()[0].steps.empty() && s.recipes()[0].parts[0].into == -1);
		CHECK(!fs::exists(folder + "/rezepte.json") && fs::exists(folder + "/v1/mahlzeiten.json"));
		CHECK(s.loadImage("bild-1.jpg").size() == 4 && s.loadImage("bild-2.jpg").size() == 5 && fs::exists(folder + "/bilder/bild-2.jpg"));
		const Date day = *parseDate("2026-12-28");
		CHECK(s.day(day).entries.size() == 1 && s.day(day).entries[0].minute == -1);  // früher ohne Uhrzeit
		s.edit(day).entries[0].name = "Neu";
		s.edit(day).entries.push_back({1170, "Abends", {1, 1}});
		s.edit(day).entries.push_back({480, "Morgens", {1, 1}});
		CHECK(s.save());
		Store again(folder, monday);
		CHECK(again.load().empty() && again.day(day).entries[0].minute == -1 && again.day(day).entries[1].minute == 1170 && again.day(day).entries[2].minute == 480 && again.recipes().size() == 1);
	}

	// Alte Bildnamen bekommen den Namen des Lebensmittels
	{
		namespace fs = std::filesystem;
		const std::string folder = path + "-bildnamen", pics = folder + "/bilder/lebensmittel/";
		fs::remove_all(folder);
		fs::create_directories(pics);
		std::ofstream(pics + "bild-123.jpg") << "abc";
		std::ofstream(folder + "/lebensmittel.json") << R"([{"name":"Rigoni Nocciolata ","kcal_je_100g":544,"eiweiss_g_je_100g":8.1,
            "gramm_je_einheit":100,"bild":"bild-123.jpg"},{"name":"Ohne Datei","kcal_je_100g":1,"eiweiss_g_je_100g":0,"gramm_je_einheit":1,"bild":"weg.jpg"}])";
		Store s(folder, monday);
		CHECK(s.load().empty() && s.ownFoods()[0].image == "rigoni-nocciolata.jpg" && s.loadImage("rigoni-nocciolata.jpg").size() == 3);
		CHECK(!fs::exists(pics + "bild-123.jpg"));
		Store again(folder, monday);  // steht auch so in der Datei
		CHECK(again.load().empty() && again.ownFoods()[0].image == "rigoni-nocciolata.jpg" && again.ownFoods()[1].image == "weg.jpg");
		Food renamed = again.ownFoods()[0];
		again.removeFood(renamed.name);
		renamed.name = "Nussmus";
		again.addFood(renamed);
		CHECK(again.ownFoods().back().image == "nussmus.jpg" && again.loadImage("nussmus.jpg").size() == 3);
	}

	// Werte nach dem Namen
	{
		const auto hits = parseProductSearch(R"({"hits":[{"product_name":"Ei"},{"product_name":"Ei","nutriments":{}},
            {"product_name":"10 Eier","nutriments":{"energy-kcal_100g":153,"proteins_100g":12.5}},
            {"product_name":"10 Eier","nutriments":{"energy-kcal_100g":153,"proteins_100g":12.5}}]})");
		const auto sorted = parseProductSearch(R"({"hits":[{"product_name":"Rührei","nutriments":{"energy-kcal_100g":212,"proteins_100g":8}},
            {"product_name":"Ei","nutriments":{"energy-kcal_100g":156,"proteins_100g":13}}]})",
		    "ei");
		CHECK(sorted.size() == 2 && sorted[0].name == "Ei");     // gleicher Name zuerst
		CHECK(hits.size() == 1 && hits[0].per100->kcal == 153);  // ohne Werte und doppelte weg
	}

	// Nährwerttabellen
	{
		const auto t = parseSwissTable(
		    R"([{"id":1,"foodName":"Hühnerei, ganz, roh","amount":140},{"id":2,"foodName":"Kartoffel, geschält, roh","amount":79},
                {"id":3,"foodName":"Kartoffelstärke","amount":336},{"id":4,"foodName":"Teigwaren mit Ei, trocken","amount":365},
                {"id":5,"foodName":"Poulet, Brust, ohne Haut, roh","amount":107},{"id":6,"foodName":"Ohne Eiweiß","amount":10},
                {"id":7,"foodName":"Falsch","amount":5000},{"id":"x"},3,{"id":8,"foodName":"Teigwaren ohne Ei, Vollkorn, trocken","amount":338},
                {"id":9,"foodName":"Süsskartoffel, roh","amount":85},{"id":10,"foodName":"Haferbrei","amount":80}])",
		    R"([{"id":1,"amount":12.6},{"id":2,"amount":2},{"id":3,"amount":0.6},{"id":4,"amount":13.3},{"id":5,"amount":24.6},
                {"id":7,"amount":1},{"id":8,"amount":12.6},{"id":9,"amount":1.6},{"id":10,"amount":3},{"id":3}])");
		CHECK(t.size() == 8);
		const auto first = [&](const char* name) {
			const auto h = searchTable(t, name);
			return h.empty() ? std::string() : h[0].name;
		};
		CHECK(first("Ei") == "Hühnerei, ganz, roh" && first("Eier") == "Hühnerei, ganz, roh" && first("kartoffeln") == "Kartoffel, geschält, roh");
		CHECK(first("Hähnchenbrust") == "Poulet, Brust, ohne Haut, roh" && first("Vollkornnudeln") == "Teigwaren ohne Ei, Vollkorn, trocken");
		CHECK(first("Süßkartoffel") == "Süsskartoffel, roh" && first("Schraube").empty() && first("").empty() && first(" ,").empty());
		CHECK(searchTable(t, "Teigwaren", 1).size() == 1 && searchTable(t, "Teigwaren").size() == 2 && searchTable(t, "Ei").size() == 1);
		const FoodTable de{{"Linse rot reif", 334, 26}, {"Kartoffeln geschält, roh gebraten", 222, 2.9}, {"Kartoffel geschält, roh", 83, 1.9}, {"Apfelkuchen (Quark-Öl-Teig)", 177, 3.4}, {"Rapsöl", 899, 0},
		    {"Gemüsemischung Kaisergemüse, roh", 37, 2}, {"Käse-Auflauf", 260, 15}, {"Hartkäse", 400, 28}};
		const auto top = [&](const char* name) {
			const auto h = searchTable(de, name);
			return h.empty() ? std::string() : h[0].name;
		};
		CHECK(top("Rote Linsen") == "Linse rot reif" && top("Kartoffeln") == "Kartoffel geschält, roh" && top("Öl") == "Rapsöl");
		CHECK(searchTable(de, "Öl").size() == 1 && top("Gemischtes Gemüse") == "Gemüsemischung Kaisergemüse, roh" && top("Käse") == "Hartkäse");
		CHECK(parseSwissTable("kaputt", "[]").empty());

		// Deutschland: Link finden, Zip in Zip auspacken, Tabelle lesen
		CHECK(blsFileUrl(R"(<a href="/x"></a><a href="&#47;assets&#47;BLS&#95;4&#95;DE&#46;zip?token=A-1&amp;b=2">)") == "https://blsdb.de/assets/BLS_4_DE.zip?token=A-1&b=2");
		CHECK(blsFileUrl(R"(<a href="https://example.org/BLS_4_DE.zip">)").empty() && blsFileUrl(R"(<a href="//x.org/BLS_4_DE.zip">)").empty());
		CHECK(blsFileName("https://blsdb.de/a/BLS_4_DE.zip?t=/x") == "BLS_4_DE.zip" && blsFileName("https://blsdb.de/..").empty());
		const auto pack = [](const std::vector<std::pair<std::string, std::string>>& files) {
			const auto n = [](size_t v, int bytes) {
				std::string s;
				for (int i = 0; i < bytes; ++i) s += i < 8 ? char(v >> (8 * i) & 255) : char(0);
				return s;
			};
			std::string out, list;
			for (const auto& [name, body] : files) {
				const std::string sizes = n(0, 4) + n(body.size(), 4) + n(body.size(), 4) + n(name.size(), 2) + n(0, 2);
				list += "PK\x01\x02" + n(0, 6) + n(0, 2) + n(0, 4) + sizes + n(0, 10) + n(out.size(), 4) + name;
				out += "PK\x03\x04" + n(0, 4) + n(0, 2) + n(0, 4) + sizes + name + body;
			}
			return out + list + "PK\x05\x06" + n(0, 6) + n(files.size(), 2) + n(list.size(), 4) + n(out.size(), 4) + n(0, 2);
		};
		const std::string strings =
		    "<sst><si><t>Lebensmittelbezeichnung</t></si><si><t>ENERCC Energie [kcal/100g]</t></si><si><t>PROT625 Protein [g/100g]</t></si>"
		    "<si><r><t>Käse </t></r><r><t xml:space=\"preserve\">&lt; 10 %</t></r></si><si><t>Kokosöl</t></si><si><t>TR</t></si></sst>";
		const std::string sheet =
		    "<row r=\"1\"><c r=\"B1\" t=\"s\"><v>0</v></c><c r=\"G1\" t=\"s\"><v>1</v></c><c r=\"M1\" t=\"s\"><v>2</v></c></row>"
		    "<row r=\"2\"><c r=\"A2\"/><c r=\"B2\" s=\"1\" t=\"s\"><v>3</v></c><c r=\"G2\"><v>64</v></c><c r=\"M2\"><v>10.25</v></c></row>"
		    "<row r=\"3\"><c r=\"B3\" t=\"s\"><v>4</v></c><c r=\"G3\"><v>900</v></c><c r=\"M3\" t=\"s\"><v>5</v></c></row>"
		    "<row r=\"4\"><c r=\"B4\" t=\"s\"><v>99</v></c><c r=\"G4\"/></row>";
		const auto none = [](std::string_view) { return std::string(); };
		const std::string zip = pack({{"x/Info.pdf", "?"}, {"x/BLS_Daten.xlsx", pack({{"xl/sharedStrings.xml", strings}, {"xl/worksheets/sheet1.xml", sheet}})}});
		const FoodTable bls = parseBls(zip, none);
		CHECK(bls.size() == 2 && bls[0].name == "Käse < 10 %" && bls[0].protein100 == 10.25 && bls[1].protein100 == 0 && bls[1].kcal100 == 900);
		for (size_t cut = 0; cut + 22 < zip.size(); cut += 7)  // abgeschnittene Datei darf nie abstürzen
			CHECK(parseBls(zip.substr(0, cut), none).empty());
		Store original(path + "-original", monday);
		original.saveOriginal("BLS_4_DE.zip", std::string("a\0b", 3));
		std::ifstream in(original.originalPath("BLS_"), std::ios::binary);
		CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == std::string("a\0b", 3) && original.originalPath("X").empty());
	}

	// Bildersuche
	{
		const LidlIndex swiss{
		    {1, {"Broccoli", "", "https://l/1.jpg"}}, {2, {"Pouletbrust", "", "https://l/2.jpg"}}, {3, {"Eier Freilandhaltung", "", "https://l/3.jpg"}}, {4, {"Broccoli ohne Bild", "", ""}}, {5, {"Bio Broccoli", "", "https://l/1.jpg"}}};
		const auto hits = lidlPictures(swiss, "Brokkoli");
		CHECK(hits.size() == 1 && hits[0].url == "https://l/1.jpg");  // gleiches Bild nur einmal
		CHECK(lidlPictures(swiss, "Hähnchen brust")[0].name == "Pouletbrust" && lidlPictures(swiss, "Ei")[0].name == "Eier Freilandhaltung");
		CHECK(lidlPictures(swiss, "Schraube").empty() && lidlPictures(GermanIndex{}, "Ei").empty());
		CHECK(pictureSearchUrl(PictureSource::Wikipedia, "Öl & Co").ends_with("gsrsearch=%C3%96l%20%20%20Co") && pictureSearchUrl(PictureSource::LidlSwiss, "x").empty());
		const auto off = parsePictures(PictureSource::OpenFoodFacts, R"({"hits":[{"product_name":"Ei"},{"product_name":"Ei","brands":["xx:Spar"],
            "image_front_url":"https://images.openfoodfacts.org/a.jpg"},{"product_name":"Böse","image_front_url":"https://example.org/a.jpg"},7]})");
		CHECK(off.size() == 1 && off[0].name == "Ei, Spar");
		const auto wiki = parsePictures(PictureSource::Wikipedia, R"({"query":{"pages":{"9":{"title":"Zweiter","index":2,"thumbnail":{"source":"https://upload.wikimedia.org/b.jpg"}},
            "10":{"title":"Erster","index":1,"thumbnail":{"source":"https://thumb.wikimedia.org/a.jpg"}},"11":{"title":"Ohne","index":3}}}})");
		CHECK(wiki.size() == 2 && wiki[0].name == "Erster");
		const auto verse = parsePictures(PictureSource::Openverse, R"({"results":[{"title":"A","thumbnail":"https://api.openverse.org/v1/images/x/thumb/"},{"title":null}]})");
		CHECK(!isPlaceholder({}) && !isPlaceholder(std::vector<std::uint8_t>(18652, 1)));
		CHECK(verse.size() == 1 && parsePictures(PictureSource::Openverse, "kaputt").empty() && parsePictures(PictureSource::Wikipedia, "[]").empty());
	}

	// Log
	{
		const std::string file = path + "-log/log.txt";
		logLine("vor dem Öffnen");
		openLog(file);
		for (int i = 0; i < 5; ++i) logLine("Zeile\n" + std::to_string(i));
		const auto lines = lastLogLines(3);
		CHECK(lines.size() == 3 && lines[2].ends_with("  Zeile 4") && lines[2].starts_with("20"));
		std::ofstream(file, std::ios::app) << std::string(1'000'000, 'x') << "\n";
		logLine("neu");
		CHECK(lastLogLines(9).size() == 1 && std::filesystem::exists(path + "-log/log-alt.txt"));
	}

	// Übungsablauf und Scans
	{
		for (const Exercise& e : exercises()) CHECK(e.steps.size() >= 3 && e.cues.size() == 3 && e.animation == e.name);
		const std::string folder = path + "-neu";
		Store fresh(folder, monday);
		CHECK(fresh.load().empty() && fresh.save(true));
		CHECK(std::filesystem::exists(folder + "/v2/uebungsablauf.json") && std::filesystem::exists(folder + "/v2/mahlzeiten.json"));
		std::filesystem::remove(folder + "/v2/uebungsablauf.json");  // Daten von vorher
		Store before(folder, monday);
		CHECK(before.load().empty() && before.training()[5].name == "Plank" && before.training()[5].steps.size() == 3);

		ScanRecord receipt{"lidl", "", "", 2.01, "", {{"Skyr Natur", 0.99, 0, "Skyr"}, {"Bananen", 1.02}}};
		CHECK(fresh.saveScan(receipt, {{1, 2}, {3}}) && receipt.folder.starts_with("lidl/20"));
		ScanRecord second{"lidl"};  // gleiche Sekunde, eigener Ordner
		CHECK(fresh.saveScan(second, {}) && second.folder != receipt.folder);
		receipt.lines[1].food = "Banane";
		const std::string first = receipt.folder;
		CHECK(fresh.saveScan(receipt, {{1, 2}, {3}}) && receipt.folder == first);
		second.result = "nicht gefunden";
		CHECK(fresh.saveScan(second, {}));
		const auto all = fresh.scans();
		CHECK(all[0].result + all[1].result == "nicht gefunden");
		CHECK(all.size() == 2);
		for (const ScanRecord& r : all)
			if (r.folder == first) CHECK(r.lines.size() == 2 && r.lines[1].food == "Banane" && r.images.size() == 2 && r.total == 2.01);
		CHECK(std::filesystem::file_size(folder + "/scans/" + first + "/bild-1.jpg") == 2);
		for (const char* bad : {"..", "lidl", "", "../bilder", "/tmp/x", "lidl/.."}) fresh.removeScan({"lidl", bad});
		CHECK(fresh.scans().size() == 2 && std::filesystem::exists(folder + "/v2/gewicht.json"));
		fresh.removeScan(receipt);
		CHECK(fresh.scans().size() == 1);
	}

	// Beschädigte Datei bleibt als Kopie erhalten
	writeOld(path + "-kaputt", "{kaputt");
	Store broken(path + "-kaputt", monday);
	CHECK(!broken.load().empty() && !std::filesystem::exists(path + "-kaputt/daten.json"));
	// Nur die beschädigte Datei fällt aus, die anderen werden weiter gelesen
	std::ofstream(path + "/v2/essen.json") << "[{kaputt";
	Store partly(path, monday);
	CHECK(partly.load().starts_with("essen.json") && partly.day(monday).weight());
	CHECK(partly.day(monday).entries.empty() && !std::filesystem::exists(path + "/v2/essen.json"));
	// Beim Speichern wird nur angefasst, was sich geändert hat
	CHECK(partly.save());
	std::ofstream(path + "/v2/bauchumfang.json") << "unverändert";
	partly.edit(monday).addWeighing({600, 83});
	CHECK(partly.save());
	std::ifstream untouched(path + "/v2/bauchumfang.json");
	CHECK(std::string(std::istreambuf_iterator<char>(untouched), {}) == "unverändert");

	// Auswertung
	const auto adviceFor = [&](double start, double perWeek, double bellyDrop = 0, double target = 2350) {
		Store s(path, monday);
		s.settings.targetKcal = target;
		for (int i = 0; i <= 20; i += 2) s.edit(monday + days(i)).addWeighing({420, start + perWeek * i / 7});
		s.edit(monday).addBelly({-1, 95});
		s.edit(monday + days(20)).addBelly({-1, 95 - bellyDrop});
		return advise(s, monday + days(20)).kcalChange;
	};
	CHECK(adviceFor(83, -0.4) == 0);
	CHECK(adviceFor(83, -1.0) == 150);
	CHECK(adviceFor(83, 0) == -150);
	CHECK(adviceFor(83, 0, 2) == 0);        // Bauch sinkt
	CHECK(adviceFor(79, 0) == 0);           // Ziel erreicht
	CHECK(adviceFor(83, 0, 0, 2100) == 0);  // nicht unter 2.000 kcal
	Store few(path, monday);
	few.edit(monday).addWeighing({420, 83});
	CHECK(advise(few, monday).kcalChange == 0);

	// Zusammenführen
	{
		const auto merged = [](const char* file, std::optional<std::string> base, const char* mine, const char* theirs, const std::string& expected) {
			const auto r = mergeFile(file, base, mine, theirs);
			const bool ok = r && sameJson(*r, expected);
			if (!ok) std::printf("  ist: %s\n", r ? r->c_str() : "nichts");
			return ok;
		};
		const char* base = R"([{"zeitstempel":10,"name":"A","kcal":1},{"zeitstempel":20,"name":"B","kcal":2}])";
		CHECK(merged("essen.json", base, R"([{"zeitstempel":10,"name":"A","kcal":1},{"zeitstempel":20,"name":"B","kcal":2},{"zeitstempel":40,"name":"D","kcal":4}])",
		    R"([{"zeitstempel":10,"name":"A","kcal":1},{"zeitstempel":20,"name":"B","kcal":2},{"zeitstempel":30,"name":"C","kcal":3}])",
		    R"([{"zeitstempel":10,"name":"A","kcal":1},{"zeitstempel":20,"name":"B","kcal":2},{"zeitstempel":30,"name":"C","kcal":3},{"zeitstempel":40,"name":"D","kcal":4}])"));
		// Hier gelöscht, dort geändert: A weg, B neu
		CHECK(merged("essen.json", base, R"([{"zeitstempel":20,"name":"B","kcal":2}])", R"([{"zeitstempel":10,"name":"A","kcal":1},{"zeitstempel":20,"name":"B","kcal":9}])", R"([{"zeitstempel":20,"name":"B","kcal":9}])"));
		// Geändert schlägt gelöscht
		CHECK(merged("essen.json", base, R"([{"zeitstempel":20,"name":"B","kcal":2}])", R"([{"zeitstempel":10,"name":"A","kcal":7},{"zeitstempel":20,"name":"B","kcal":2}])",
		    R"([{"zeitstempel":10,"name":"A","kcal":7},{"zeitstempel":20,"name":"B","kcal":2}])"));
		// Zweimal dasselbe zur selben Zeit bleibt zweimal
		CHECK(merged(
		    "essen.json", "[]", R"([{"zeitstempel":10,"name":"A"},{"zeitstempel":10,"name":"A"}])", R"([{"zeitstempel":5,"name":"X"}])", R"([{"zeitstempel":5,"name":"X"},{"zeitstempel":10,"name":"A"},{"zeitstempel":10,"name":"A"}])"));
		// Verschiedene Felder desselben Lebensmittels
		CHECK(merged("lebensmittel.json", R"([{"name":"Ei","kcal":1,"plu":""}])", R"([{"name":"Ei","kcal":2,"plu":""}])", R"([{"name":"Ei","kcal":1,"plu":"7"}])", R"([{"name":"Ei","kcal":2,"plu":"7"}])"));
		CHECK(merged("einstellungen.json", R"({"a":1,"k":{"x":1,"y":1}})", R"({"a":2,"k":{"x":2,"y":1}})", R"({"a":1,"k":{"x":1,"y":3}})", R"({"a":2,"k":{"x":2,"y":3}})"));
		CHECK(merged("einstellungen.json", std::nullopt, R"({"a":1})", R"({"a":5})", R"({"a":5})"));
		CHECK(merged("einstellungen.json", R"({"a":0})", R"({"a":1})", R"({"a":5})", R"({"a":1})"));
		// Sätze vom selben Training auf zwei Geräten
		CHECK(merged("training.json", R"([{"datum":"2026-12-29","uebung":"P","erledigte_saetze":[1],"gewicht_kg":0,"zeitstempel":[5]}])",
		    R"([{"datum":"2026-12-29","uebung":"P","erledigte_saetze":[1,3],"gewicht_kg":0,"zeitstempel":[5,9],"geschafft":[0,6]}])", R"([{"datum":"2026-12-29","uebung":"P","erledigte_saetze":[1,2],"gewicht_kg":0,"zeitstempel":[5,7]}])",
		    R"([{"datum":"2026-12-29","uebung":"P","erledigte_saetze":[1,2,3],"gewicht_kg":0,"zeitstempel":[5,7,9],"geschafft":[0,0,6]}])"));
		// Reihenfolge der Übungen: wer sie geändert hat, gewinnt
		CHECK(merged("uebungen.json", R"([{"uuid":"1","name":"A"},{"uuid":"2","name":"B"}])", R"([{"uuid":"2","name":"B"},{"uuid":"1","name":"A"}])", R"([{"uuid":"1","name":"A"},{"uuid":"2","name":"B"},{"uuid":"3","name":"C"}])",
		    R"([{"uuid":"2","name":"B"},{"uuid":"1","name":"A"},{"uuid":"3","name":"C"}])"));
		CHECK(!mergeFile("essen.json", std::nullopt, "[]", "<html>") && !mergeFile("essen.json", std::nullopt, "[]", "{}"));

		CHECK(serverAddress(" tagwerk.example.de/_/ ") == "https://tagwerk.example.de");
		CHECK(serverAddress("https://example.de/nextcloud/") == "https://example.de/nextcloud" && serverAddress("http://localhost:8080/") == "http://localhost:8080");
		CHECK(serverAddress("http://cloud.example.de").empty() && serverAddress("https://ich@boese.de").empty() && serverAddress("http://localhost.boese.de").empty());
		CHECK(urlPart("a b/ü") == "a%20b%2F%C3%BC");
	}

	// Datenversionen: umwandeln, das Original bleibt gleich
	const auto put = [](const std::string& file, const std::string& text) {
		std::filesystem::create_directories(std::filesystem::path(file).parent_path());
		std::ofstream(file, std::ios::binary) << text;
	};
	const auto get = [](const std::string& file) {
		std::ifstream in(file, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), {});
	};
	{
		namespace fs = std::filesystem;
		CHECK(dataVersion() == 2 && versionOf("v2") == 2 && versionOf("v12") == 12);
		for (const char* no : {"", "v", "v0", "v02", "v2.neu", "vx", "bilder", "v99999999999"}) CHECK(versionOf(no) == 0);
		const std::string folder = path + "-version";
		fs::remove_all(folder);
		const std::string foods = R"([ {"name":"Quark","kcal_je_100g":67,"eiweiss_g_je_100g":12,"gramm_je_einheit":100} ])";
		const std::string meals = R"([{"name":"Schale","zutaten":[{"lebensmittel":"Quark","gramm":200},{"lebensmittel":"Weg","gramm":1},{"zutat":"Salz"}]}])";
		const std::string sessions = R"([{"name":"Kurz","uebungen":["Plank"]}])", moves = R"([{"name":"Plank","saetze":2,"wiederholungen":"20 Sek."}])";
		const std::map<std::string, std::string> first{{"lebensmittel.json", foods}, {"mahlzeiten.json", meals}, {"sessions.json", sessions}, {"uebungen.json", moves}};
		// Ein Teil liegt nach einem Abbruch schon in v1, dazu ein halber neuer Ordner
		put(folder + "/v1/lebensmittel.json", foods);
		for (const char* name : {"mahlzeiten.json", "sessions.json", "uebungen.json"}) put(folder + "/" + name, first.at(name));
		put(folder + "/v2.neu/lebensmittel.json", "[");
		const auto original = [&] { return std::all_of(first.begin(), first.end(), [&](const auto& f) { return get(folder + "/v1/" + f.first) == f.second && !fs::exists(folder + "/" + f.first); }); };
		Store s(folder, monday);
		CHECK(s.load().empty() && original() && !fs::exists(folder + "/v2.neu"));
		CHECK(s.ownFoods().size() == 1 && s.ownFoods()[0].ids.uuid == uuidFor("lebensmittel|Quark") && s.sessions()[0].exercises == std::vector<std::string>{"Plank"});
		CHECK(get(folder + "/v2/mahlzeiten.json").find(uuidFor("lebensmittel|Quark")) != std::string::npos && get(folder + "/v2/sessions.json").find(uuidFor("uebung|Plank")) != std::string::npos);
		// Änderungen landen nur in der neuen Version und werden beim nächsten Start nicht wieder überschrieben
		s.renameFood("Quark", "Magerquark");
		CHECK(s.save() && original());
		Store again(folder, monday);
		CHECK(again.load().empty() && original() && again.ownFoods()[0].name == "Magerquark" && again.recipes()[0].parts[0].name == "Magerquark" && again.recipes()[0].parts[1].name == "Weg");
		CHECK(convertFiles(first, 1) == convertFiles(first, 1) && convertFiles(first, 2) == first);

		// Beschädigt: das Original bleibt auch dann liegen
		const std::string bad = path + "-version-kaputt";
		fs::remove_all(bad);
		put(bad + "/essen.json", "[{kaputt");
		put(bad + "/lebensmittel.json", foods);
		Store broken2(bad, monday);
		CHECK(broken2.load().starts_with("essen.json") && broken2.ownFoods().size() == 1 && get(bad + "/v1/essen.json") == "[{kaputt" && broken2.save());

		// Daten einer neueren App: nichts anfassen
		const std::string newer = path + "-version-neuer";
		fs::remove_all(newer);
		put(newer + "/v3/lebensmittel.json", "{}");
		Store old(newer, monday);
		CHECK(old.load().find("neuere Version") != std::string::npos && !old.save() && !old.save(true) && old.texts().empty());
		CHECK(!fs::exists(newer + "/v2") && get(newer + "/v3/lebensmittel.json") == "{}");
	}

	const auto picture = [](const std::string& code, double unit, double degrees, double blur, int noise, unsigned seed = 7) {
		const char* left[]{"0001101", "0011001", "0010011", "0111101", "0100011", "0110001", "0101111", "0111011", "0110111", "0001011"};
		const char* order[]{"LLLLLL", "LLGLGG", "LLGGLG", "LLGGGL", "LGLLGG", "LGGLLG", "LGGGLL", "LGLGLG", "LGLGGL", "LGGLGL"};
		std::string bars = "101";
		const size_t half = code.size() == 13 ? 6 : 4, from = code.size() == 13 ? 1 : 0;
		for (size_t i = 0; i < half * 2; ++i) {
			std::string d = left[code[from + i] - '0'];
			const bool g = from && i < half && order[code[0] - '0'][i] == 'G';
			if (i >= half || g)
				for (char& c : d) c = c == '0' ? '1' : '0';
			if (g) std::reverse(d.begin(), d.end());
			bars += (i == half ? "01010" : "") + d;
		}
		bars += "101";
		constexpr int w = 960, h = 720;
		std::vector<std::uint8_t> out(size_t(w) * h);
		const double a = degrees * 3.14159265 / 180, length = double(bars.size()) * unit;
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x) {
				const double dx = x - w / 2., dy = y - h / 2., u = dx * std::cos(a) + dy * std::sin(a), v = -dx * std::sin(a) + dy * std::cos(a);
				double value = 0;
				for (int k = -4; k <= 4; ++k)  // verwischt quer zu den Streifen
				{
					const double at = (u + k * blur / 4 + length / 2) / unit;
					const bool dark = std::abs(v) < 70 && at >= 0 && at < double(bars.size()) && bars[size_t(at)] == '1';
					value += (dark ? 50 : 200) / 9.;
				}
				seed = seed * 1103515245 + 12345;
				out[size_t(y) * w + size_t(x)] = std::uint8_t(std::clamp(value + (noise ? int(seed >> 16) % (2 * noise + 1) - noise : 0), 0., 255.));
			}
		return out;
	};

	// Barcode: gezeichnet, gedreht, verwaschen und verrauscht. Lieber nichts lesen als etwas Falsches.
	{
		const auto draw = [&](const std::string& code, double unit, double degrees, double blur, int noise) { return readBarcode(picture(code, unit, degrees, blur, noise).data(), 960, 720, 960); };
		for (const std::string code : {"4056489321347", "8052575090544", "0012345678905", "20319335"})
			for (const double angle : {0., 8., 37., 143., 265.}) {
				CHECK(draw(code, 3, angle, 0, 0) == code);
				CHECK(draw(code, 4, angle, 2, 12) == code);  // um eine Streifenbreite verwischt
			}
		CHECK(draw("4056489321348", 3, 0, 0, 0).empty());  // falsche Prüfziffer

		// Mehrere Bilder gemeinsam: Nie entscheidet eines allein, und ein neues Produkt setzt sich gegen das alte durch.
		BarcodeReader reader;
		BarcodeProgress details;
		const auto add = [&](const CameraImage& image, std::uint64_t timestamp) {  // die Nummer, sobald sie erkannt ist
			details = reader.add(image, timestamp);
			return details.code;
		};
		const auto imageOf = [](const std::vector<std::uint8_t>& gray, int width, int height) {
			auto bytes = std::make_unique<std::uint8_t[]>(imageBytes(width, height));
			std::ranges::copy(gray, bytes.get());
			return CameraImage{width, height, 0, ColorMix::Bt601, std::move(bytes)};
		};
		const CameraImage empty{640, 480};
		std::uint64_t time = 0, step = 150000;  // Mikrosekunden zwischen den Bildern
		const auto next = [&](const std::string& code, double blur, unsigned seed) { return add(imageOf(picture(code, 4, 8, blur, 12, seed), 960, 720), time += step); };
		const auto needed = [&](const std::string& code, double blur, int most = 5)  // so viele Bilder braucht es, 0: falsch oder gar nicht
		{
			for (int i = 1; i <= most; ++i)
				if (const std::string read = next(code, blur, unsigned(i)); !read.empty()) return read == code ? i : 0;
			return 0;
		};
		for (const double blur : {0., 2.}) {
			CHECK(needed("4056489321347", blur) >= 2);
			CHECK(needed("4056489321347", blur) >= 2);  // nach einem Treffer beginnt es von vorn
			CHECK(next("4056489321347", blur, 9).empty() && needed("8052575090544", blur) >= 2);
			CHECK(next("4056489321347", blur, 9).empty());
			reader.reset();
			CHECK(next("4056489321347", blur, 8).empty());  // nach reset() zählt das Bild davor nicht mehr
			reader.reset();
		}
		CHECK(needed("20319335", 0) >= 2);
		CHECK(next("4056489321347", 0, 9).empty());  // im nächsten Bild steht die alte Nummer nicht mehr
		reader.reset();
		// Mit 30 Bildern je Sekunde sind mehrere nacheinander fast gleich und zählen zusammen nur einmal
		step = 1000000 / 30;
		for (const double blur : {0., 2.}) {
			// Außer sie sind so scharf, dass sich sehr viele Linien einig sind. Eines allein reicht aber nie.
			CHECK(needed("4056489321347", blur, 20) >= (blur > 0 ? 5 : 2));
			time += 1000000;
		}
		CHECK(next("4056489321347", 0, 1).empty() && details.found);
		CHECK(add(empty, time += step).empty());  // leer, während ein Code verfolgt wird
		reader.reset();
		CHECK(add(empty, time += step).empty());

		std::vector<std::uint8_t> other(640 * 480);
		unsigned seed = 3;
		for (int kind = 0; kind < 4; ++kind)  // Rauschen und Streifen sind kein Code
		{
			for (size_t i = 0; i < other.size(); ++i) {
				seed = seed * 1103515245 + 12345;
				other[i] = std::uint8_t(kind == 0 ? seed >> 16 : i % 640 / size_t(2 * kind + 1) % 2 ? 220 : 30);
			}
			CHECK(readBarcode(other.data(), 640, 480, 640).empty());
			for (int i = 0; i < 3; ++i) CHECK(add(imageOf(other, 640, 480), time += 150000).empty());
		}
		CHECK(readBarcode(other.data(), 20, 20, 640).empty() && readBarcode(nullptr, 640, 480, 640).empty());
	}

	// Zwei Geräte und ein nachgemachter Server
	{
		using json = nlohmann::json;
		struct Doc {
			json content;
			int rev = 0, seq = 0;
			bool deleted = false;
			std::string image = {};
		};
		std::map<std::string, Doc> server;  // nachgemachter Server
		int last = 0, puts = 0, status = 0, loaded = 0;
		std::function<void()> beforePut;
		const auto revOf = [](const Doc& d) { return std::to_string(d.rev) + "-x"; };
		const auto on = [&](const std::string& id) { return server.contains(id) && !server[id].deleted; };
		const auto place = [&](const std::string& id, const json& content) { server[id] = {content, server[id].rev + 1, ++last, false, {}}; };
		const auto drop = [&](const std::string& id) { server[id] = {{}, server[id].rev + 1, ++last, true, {}}; };
		const auto count = [&](const std::string& start) { return std::count_if(server.begin(), server.end(), [&](const auto& d) { return d.first.starts_with(start) && !d.second.deleted; }); };
		const std::string base = "https://c.de/api/tagwerk/", users = "https://c.de/api/collections/users/";
		std::string password = "geheim-geheim", token = "t1";
		const Http http = [&](const HttpRequest& r, const std::atomic<bool>&) -> HttpAnswer {
			if (status) return {status};
			if (r.url == base + "info") return {200, R"({"app":"tagwerk"})"};
			const json sent = json::parse(r.body, nullptr, false);
			const auto signedIn = [&] { return HttpAnswer{200, json{{"token", token}, {"record", {{"id", "k1"}}}}.dump()}; };
			if (r.url == base + "account") return sent.at("code") != "code" ? HttpAnswer{403} : (password = sent.at("password"), HttpAnswer{200});
			if (r.url == users + "auth-with-password") return sent.at("identity") == "ich@c.de" && sent.at("password") == password ? signedIn() : HttpAnswer{400};
			const auto head = [&](const std::string& name) {
				for (const auto& [n, v] : r.headers)
					if (n == name) return v;
				return std::string();
			};
			if (head("Authorization") != token) return {401};
			if (r.url == users + "auth-refresh") return signedIn();
			if (r.url == users + "records/k1" && r.method == "PATCH") {
				if (sent.at("oldPassword") != password) return {400};
				password = sent.at("password");
				token += "x";  // alle alten sind damit ungültig
				return {200};
			}
			if (!r.url.starts_with(base)) return {403};
			const std::string path = r.url.substr(base.size());
			if (path.starts_with("changes?since=")) {
				const int since = std::stoi(path.substr(14));
				std::map<int, std::string> order;
				for (const auto& [id, d] : server)
					if (d.seq > since || since > last) order[d.seq] = id;
				json out{{"last", last}, {"more", false}, {"all", since > last}, {"entries", json::array()}};
				for (const auto& [seq, id] : order) {
					if (out["entries"].size() == 3)  // kleine Seiten, damit auch das Blättern geprüft wird
					{
						out["more"] = true;
						break;
					}
					const Doc& d = server[id];
					json entry = d.deleted ? json::object() : d.content;
					entry["id"] = id;
					entry["state"] = revOf(d);
					entry["deleted"] = d.deleted;
					out["entries"].push_back(entry);
					out["last"] = seq;
					++loaded;
				}
				return {200, out.dump()};
			}
			if (path == "changes" && r.method == "POST") {
				if (beforePut) std::exchange(beforePut, nullptr)();
				++puts;
				for (const json& x : sent.at("entries"))
					if (const std::string id = x.at("id"); (on(id) ? revOf(server[id]) : "") != x.at("state").get<std::string>()) return {409};
				json states = json::array();
				for (json x : sent.at("entries")) {
					const std::string id = x.at("id");
					const bool gone = x.value("deleted", false);
					x.erase("id");
					x.erase("state");
					gone ? drop(id) : place(id, x);
					states.push_back(revOf(server[id]));
				}
				return {200, json{{"states", states}}.dump()};
			}
			if (!path.starts_with("images/")) return {404};
			const std::string id = "image:" + path.substr(7, path.find('?') - 7);
			if (r.method == "GET") return on(id) ? HttpAnswer{200, server[id].image} : HttpAnswer{404};
			if ((on(id) ? revOf(server[id]) : "") != head("X-State")) return {409};
			++puts;
			place(id, json::object());
			server[id].image = r.body;
			return {200, json{{"state", revOf(server[id])}}.dump()};
		};
		const std::string one = path + "-geraet1", two = path + "-geraet2";
		std::filesystem::remove_all(one);
		std::filesystem::remove_all(two);
		Store a(one, monday), b(two, monday);
		const auto account = [](const std::string& folder) {
			std::filesystem::create_directories(folder + "/abgleich");
			std::ofstream(folder + "/abgleich/konto.json") << R"({"art":"pocketbase","adresse":"https://c.de","anmeldename":"ich@c.de","konto":"k1"})";
		};
		account(one);
		account(two);
		CloudHooks hooks;
		hooks.http = http;
		hooks.loadSecret = [](const std::string& key) { return key == "ich@c.de@https://c.de" ? std::optional<std::string>("t1") : std::nullopt; };
		hooks.saveSecret = [](const std::string&, const std::string&) { return true; };
		hooks.removeSecret = [](const std::string&) {};
		const auto sync = [&](Store& s)  // wie ein Neustart der App: der gemeinsame Stand kommt von der Platte
		{
			CloudSync c(s, hooks);
			const bool on = c.connected();
			c.touch();
			c.finish(20);
			if (!c.error().empty()) std::printf("  Abgleich: %s\n", c.error().c_str());
			return on && c.error().empty();
		};
		a.addFood({"Skyr", 60, 11, 125});
		Food skyr = a.ownFoods()[0];
		skyr.image = a.saveImage({1, 2, 3}, "Skyr");
		a.addFood(skyr);
		a.edit(monday).entries.push_back({600, "Skyr", {60, 11}});
		a.setExercise("Plank", {"Plank", 5, "20 Sek."});
		CHECK(sync(a) && on("v2:essen") && count("v2:essen:") == 1 && on("image:skyr.jpg"));
		// Ein neues Gerät mit den Startübungen übernimmt den Server, statt ihn zu überschreiben
		CHECK(sync(b) && b.day(monday).entries.size() == 1 && b.ownFoods().size() == 1 && b.loadImage("skyr.jpg").size() == 3);
		CHECK(std::any_of(b.training().begin(), b.training().end(), [](const Exercise& e) { return e.name == "Plank" && e.sets == 5; }));
		puts = 0;
		CHECK(sync(a) && sync(b) && puts == 0);  // nichts Neues, nichts geschickt

		// Beide tragen gleichzeitig ein, eins löscht
		a.edit(monday).entries.push_back({700, "Ei", {80, 7}});
		b.edit(monday).entries.erase(b.edit(monday).entries.begin());
		b.edit(monday).entries.push_back({800, "Brot", {200, 8}});
		b.edit(monday).addWeighing({420, 83});
		CHECK(sync(a) && sync(b) && sync(a));
		for (const Store* s : {&a, &b}) {
			const auto& e = s->day(monday).entries;
			CHECK(e.size() == 2 && e[0].name == "Ei" && e[1].name == "Brot" && s->day(monday).weighings.size() == 1);
		}
		// Ein anderes Gerät schreibt genau dazwischen: etwas Neues und eine Änderung am selben Eintrag
		const std::string egg = "v2:essen:" + std::to_string(stampOf(monday, 700)) + "|Ei";
		CHECK(on(egg));
		a.edit(monday).entries[0].n.protein = 8;
		a.edit(monday).entries.push_back({900, "Apfel", {50, 0}});
		beforePut = [&] {
			place("v2:essen:tee", {{"position", 99}, {"data", {{"zeitstempel", stampOf(monday, 1000)}, {"name", "Tee"}, {"kcal", 1}, {"eiweiss_g", 0}}}});
			json changed = server[egg].content;
			changed["data"]["kcal"] = 90;
			place(egg, changed);
		};
		CHECK(sync(a) && a.day(monday).entries.size() == 4 && a.day(monday).entries.back().name == "Tee");
		CHECK(a.day(monday).entries[0].n.kcal == 90 && a.day(monday).entries[0].n.protein == 8);
		// Ein Eintrag mittendrin schreibt nur sich selbst und nicht alle dahinter neu
		a.edit(monday).entries.insert(a.edit(monday).entries.begin() + 1, {750, "Kiwi", {40, 1}});
		const int until = last;
		CHECK(sync(a) && last == until + 1);
		a.edit(monday).entries.erase(a.edit(monday).entries.begin() + 1);
		CHECK(sync(a) && last == until + 2 && a.day(monday).entries.size() == 4);

		// Neues Bild auf einem Gerät
		Food f = b.ownFoods()[0];
		f.image = b.saveImage({9, 9, 9, 9}, "Skyr", f.image);
		b.addFood(f);
		CHECK(sync(b) && sync(a) && a.loadImage(a.ownFoods()[0].image).size() == 4);

		// Kaputtes auf dem Server verändert hier nichts und wird nicht überschrieben
		place("v2:essen:kaputt", {{"position", 100}, {"data", {{"zeitstempel", 1}}}});
		CHECK(!mergeFile("x", std::nullopt, "[]", "kaputt"));
		std::printf("  (ein Fehler ist hier gewollt)\n");
		CHECK(!sync(a) && a.day(monday).entries.size() == 4 && server["v2:essen:kaputt"].content["data"].size() == 1);
		for (auto& [id, d] : server)  // fehlt dort ganz: kommt von hier wieder hoch
			if (id.starts_with("v2:essen")) drop(id);
		CHECK(sync(a) && a.day(monday).entries.size() == 4 && on("v2:essen") && count("v2:essen:") == 4);
		// Der letzte Eintrag einer Tabelle wird gelöscht: Leer ist etwas anderes als nicht vorhanden
		CHECK(sync(b) && count("v2:gewicht:") == 1);
		a.edit(monday).weighings.clear();
		CHECK(sync(a) && count("v2:gewicht:") == 0 && on("v2:gewicht") && sync(b) && b.day(monday).weighings.empty() && count("v2:gewicht:") == 0);
		status = 401;
		a.edit(monday).entries.push_back({1100, "Nuss", {90, 3}});
		std::printf("  (ein Fehler ist hier gewollt)\n");
		CHECK(!sync(a) && a.day(monday).entries.size() == 5);
		status = 0;
		CHECK(sync(a) && sync(b) && b.day(monday).entries.size() == 5);

		// ---- UUIDs
		CHECK(uuidFor("") != uuidFor("a") && uuidFor("lebensmittel|Skyr") == uuidFor("lebensmittel|Skyr") && uuidFor("a")[14] == '5');
		CHECK(newUuid().size() == 36 && newUuid() != newUuid() && newUuid()[14] == '4');
		const auto food = [](Store& s, const std::string& name) -> const Food* {
			for (const Food& f : s.ownFoods())
				if (f.name == name) return &f;
			return nullptr;
		};
		const auto edit = [&](Store& s, const std::string& name, const auto& change) {
			Food f = *food(s, name);
			change(f);
			s.addFood(f);
		};
		const auto same = [&]  // beide Geräte haben am Ende genau dieselben Dateien
		{
			for (int i = 0; i < 3; ++i)
				if (!sync(a) || !sync(b)) return false;
			const auto x = a.texts(), y = b.texts();
			for (const auto& [name, text] : x)
				if (!y.contains(name) || !sameJson(text, y.at(name))) {
					std::printf("  verschieden: %s\n", name.c_str());
					return false;
				}
			const int before = puts;
			return sync(a) && sync(b) && puts == before;  // und es ist Ruhe
		};
		CHECK(same());

		// Hier umbenannt, dort geändert und in einer neuen Mahlzeit benutzt: ein Eintrag, alles passt zusammen
		a.addFood({"Quark", 70, 12, 100, "g"});
		a.setRecipe("", {"Schale", 1, "", {{"Quark", 200}}});
		CHECK(same() && food(b, "Quark"));
		const std::string quark = food(a, "Quark")->ids.uuid;
		a.renameFood("Quark", "Magerquark");
		edit(b, "Quark", [](Food& f) { f.kcal100 = 67; });
		b.setRecipe("", {"Becher", 1, "", {{"Quark", 100}}});
		RecipeData bowl = *std::find_if(b.recipes().begin(), b.recipes().end(), [](const RecipeData& r) { return r.name == "Schale"; });
		bowl.note = "kalt";
		b.setRecipe("Schale", bowl);
		CHECK(same() && !food(a, "Quark") && food(b, "Magerquark") && food(b, "Magerquark")->kcal100 == 67 && food(b, "Magerquark")->ids.uuid == quark);
		for (const char* name : {"Becher", "Schale"})
			for (Store* s : {&a, &b}) {
				const auto r = std::find_if(s->recipes().begin(), s->recipes().end(), [&](const RecipeData& x) { return x.name == name; });
				CHECK(r != s->recipes().end() && r->parts.size() == 1 && r->parts[0].name == "Magerquark" && (r->name == "Becher" || r->note == "kalt"));
			}

		// Auf beiden Geräten neu angelegt: gleicher Name oder gleicher Barcode ist dasselbe
		a.addFood({"Hafer", 370, 13, 50, "g"});
		b.addFood({"Hafer", 370, 13, 50, "g", "4001"});
		a.addFood({"Saft A", 45, 0, 200, "ml", "4002"});
		b.addFood({"Orangentrunk", 45, 0, 200, "ml", "4002"});
		b.setRecipe("", {"Trinken", 1, "", {{"Orangentrunk", 200}}});
		const size_t foods = a.ownFoods().size();
		CHECK(same() && a.ownFoods().size() == foods && food(a, "Hafer")->barcode == "4001" && food(a, "Hafer")->ids.former.size() == 1 && !a.question());
		const std::string juice = food(a, "Saft A") ? "Saft A" : "Orangentrunk";
		CHECK(food(b, juice) && !food(b, juice == "Saft A" ? "Orangentrunk" : "Saft A"));
		const auto drink = std::find_if(a.recipes().begin(), a.recipes().end(), [](const RecipeData& r) { return r.name == "Trinken"; });
		CHECK(drink != a.recipes().end() && drink->parts[0].name == juice);

		// Nur ähnlich: beide bleiben, beide Geräte fragen, eine Antwort gilt überall
		a.addFood({"Reis", 350, 7, 100, "g"});
		b.addFood({"Reis Basmati", 351, 8, 100, "g", "4003"});
		b.addFood({"Ei", 156, 13, 55, "g"});
		b.setRecipe("", {"Pfanne", 1, "", {{"Reis Basmati", 100}}});
		CHECK(same() && food(a, "Reis") && food(a, "Reis Basmati") && a.question() && b.question());
		CHECK(a.question()->first.starts_with("Reis") && a.question()->second.starts_with("Reis"));  // nicht "Ei" und "Reis"
		edit(b, "Reis Basmati", [](Food& f) { f.plu = "77"; });                                      // währenddessen dort noch geändert
		a.combine(Store::Kind::Food, "Reis", "Reis Basmati");
		CHECK(same() && !a.question() && !b.question() && food(b, "Reis") && !food(b, "Reis Basmati") && food(b, "Reis")->barcode == "4003");
		const auto pan = std::find_if(b.recipes().begin(), b.recipes().end(), [](const RecipeData& r) { return r.name == "Pfanne"; });
		CHECK(pan != b.recipes().end() && pan->parts[0].name == "Reis");
		a.addFood({"Milch", 47, 3, 200, "ml"});
		b.addFood({"Milch Laktosefrei", 47, 3, 200, "ml"});
		CHECK(same() && b.question());
		b.keepBoth(*b.question());
		CHECK(same() && !a.question() && !b.question() && food(a, "Milch") && food(a, "Milch Laktosefrei"));

		// Übung hier umbenannt, dort unter dem alten Namen trainiert
		const std::string old = a.training()[0].name;
		Exercise renamed = a.training()[0];
		renamed.name = "Kniebeuge neu";
		a.setExercise(old, renamed);
		b.edit(monday).setsDone[old].mask = 0b101;
		CHECK(same() && a.day(monday).setsDone.contains("Kniebeuge neu") && !b.day(monday).setsDone.contains(old) && b.day(monday).setsDone.at("Kniebeuge neu").mask == 0b101);
		CHECK(b.sessions()[0].exercises[0] == "Kniebeuge neu" && b.training()[0].steps.size() == renamed.steps.size());

		// Gelöscht und neu angelegt ist etwas Neues
		const std::string gone = food(a, "Milch")->ids.uuid;
		a.removeFood("Milch");
		CHECK(same() && !food(b, "Milch"));
		b.addFood({"Milch", 47, 3, 200, "ml"});
		CHECK(same() && food(a, "Milch")->ids.uuid != gone);

		// Beide Geräte und der Server haben noch Version 1, jedes Gerät hat seitdem etwas geändert
		server.clear();
		last = 0;
		const auto food1 = [](const std::string& name, int kcal, const std::string& plu) {
			return "{\"name\":\"" + name + "\",\"kcal_je_100g\":" + std::to_string(kcal) + R"(,"eiweiss_g_je_100g":1,"einheit":"g","gramm_je_einheit":100,"barcode":"","artikelnummer":"","plu":")" + plu + R"(","bild":""})";
		};
		const std::string common = "[" + food1("Butter", 700, "") + "," + food1("Quark", 60, "") + "]";
		const std::string onServer = "[" + food1("Butter", 700, "") + "," + food1("Milch", 47, "") + "," + food1("Quark", 60, "") + "]";
		place("v1:lebensmittel", json::object());
		for (int i = 0; const json& f : json::parse(onServer)) place("v1:lebensmittel:" + f.at("name").get<std::string>(), {{"position", ++i}, {"data", f}});
		std::map<std::string, std::string> original;
		for (const auto& [id, d] : server) original[id] = d.content.dump() + revOf(d);
		const auto device = [&](const std::string& folder, const std::string& local) {
			std::filesystem::remove_all(folder);
			account(folder);
			put(folder + "/lebensmittel.json", local);
			put(folder + "/abgleich/stand.json", R"({"dateien":{"lebensmittel.json":"\"1\""},"bilder":{}})");
			put(folder + "/abgleich/stand/lebensmittel.json", common);
		};
		const std::string three = path + "-geraet3", four = path + "-geraet4", five = path + "-geraet5";
		device(three, "[" + food1("Quark", 67, "") + "]");                                                                  // Butter gelöscht
		device(four, "[" + food1("Butter", 700, "") + "," + food1("Quark", 60, "7") + "," + food1("Reis", 350, "") + "]");  // Reis neu
		std::filesystem::remove_all(five);
		account(five);
		Store c(three, monday), d(four, monday), e(five, monday);
		CHECK(c.load().empty() && d.load().empty() && e.load().empty());
		CHECK(sync(c) && sync(d) && sync(e) && sync(c) && sync(d));
		for (Store* s : {&c, &d, &e}) {
			CHECK(s->ownFoods().size() == 3 && !food(*s, "Butter") && food(*s, "Milch") && food(*s, "Reis"));
			CHECK(food(*s, "Quark") && food(*s, "Quark")->kcal100 == 67 && food(*s, "Quark")->plu == "7" && !s->question());
		}
		CHECK(on("v2:lebensmittel") && std::all_of(original.begin(), original.end(), [&](const auto& o) { return server[o.first].content.dump() + revOf(server[o.first]) == o.second; }));
		CHECK(get(three + "/abgleich/stand/lebensmittel.json") == common);
		const int calm = puts;
		CHECK(sync(c) && sync(d) && sync(e) && puts == calm);

		// Verbinden mit Name und Passwort, danach nur noch Änderungen holen
		{
			std::map<std::string, std::string> safe;
			CloudHooks h;
			h.http = http;
			h.saveSecret = [&](const std::string& k, const std::string& v) {
				safe[k] = v;
				return true;
			};
			h.loadSecret = [&](const std::string& k) { return safe.contains(k) ? std::optional(safe[k]) : std::nullopt; };
			h.removeSecret = [&](const std::string& k) { safe.erase(k); };
			const std::string six = path + "-geraet6";
			std::filesystem::remove_all(six);
			Store x(six, monday);
			CloudSync c1(x, h);
			const auto wait = [&](const auto& until) {
				for (int i = 0; i < 1000 && !until(); ++i, std::this_thread::sleep_for(std::chrono::milliseconds(5))) c1.update(true);
				return until();
			};
			c1.connect("c.de", "ich@c.de", "falsch");
			CHECK(wait([&] { return !c1.loggingIn(); }) && !c1.connected() && c1.error() == "E-Mail oder Passwort stimmt nicht." && safe.empty());
			c1.create("c.de", "ich@c.de", "zu kurz", "code");
			CHECK(!c1.loggingIn() && c1.error().find("10 Zeichen") != std::string::npos);
			c1.create("c.de", "ich@c.de", "ganz-neues-passwort", "falsch");
			CHECK(wait([&] { return !c1.loggingIn(); }) && !c1.connected() && c1.error() == "Der Einladungscode stimmt nicht.");
			c1.create("c.de", " ich@c.de ", "ganz-neues-passwort", " code\n");
			CHECK(wait([&] { return c1.last() > 0; }) && c1.connected() && c1.account().id == "k1" && c1.error().empty() && safe.size() == 1);
			CHECK(food(x, "Milch") && x.ownFoods().size() == 3 && get(six + "/abgleich/konto.json").find("passwort") == std::string::npos);
			loaded = 0;
			c.addFood({"Hafer", 370, 13, 50, "g"});
			CHECK(sync(c));
			loaded = 0;
			c1.syncNow();
			CHECK(wait([&] { return food(x, "Hafer") != nullptr; }) && loaded == 1);  // nur der eine neue Eintrag
			c1.changePassword("falsch", "noch-ein-passwort");
			CHECK(wait([&] { return !c1.loggingIn(); }) && c1.connected() && c1.error().starts_with("Das alte Passwort") && safe.begin()->second == "t1");
			c1.changePassword("ganz-neues-passwort", "noch-ein-passwort");
			CHECK(wait([&] { return !c1.loggingIn(); }) && c1.connected() && c1.error().empty() && safe.begin()->second == "t1x" && password == "noch-ein-passwort");
			c.addFood({"Dinkel", 340, 12, 50, "g"});
			std::printf("  (ein Fehler ist hier gewollt)\n");
			CHECK(!sync(c));  // die anderen Geräte müssen sich neu anmelden
			token = "t1";
			CHECK(sync(c));
			c1.disconnect();
			CHECK(!c1.connected() && safe.empty() && !std::filesystem::exists(six + "/abgleich/konto.json") && food(x, "Hafer"));
		}

		// Ein Gerät mit neuerer App war schon da
		place("v3:lebensmittel", json::object());
		c.addFood({"Neu", 1, 1});
		const int quiet = puts;
		CHECK(!sync(c) && puts == quiet && food(c, "Neu"));
	}

	// ---- Entpacken
	{
		std::string plain;
		for (int i = 0; i < 200; ++i) plain += "fett ";
		const std::string raw = std::string("\x4b\x4b\x2d\x29\x51\x48\x1b\x25\x46\x89\x51\x62\x38\x13\x00", 15);
		const std::string gzip = std::string(
		    "\x1f\x8b\x08\x08\x00\x00\x00\x00\x02\xff\x6e\x61\x6d\x65\x2e\x74\x78\x74\x00\x4b\x4b\x2d\x29\x51"
		    "\x48\x1b\x25\x46\x89\x51\x62\x38\x13\x00\xe3\xf1\x1b\x07\xe8\x03\x00\x00",
		    42);
		CHECK(inflateRaw(raw) == plain && unpackGzip(gzip) == plain);
		CHECK(inflateRaw(raw.substr(0, raw.size() - 4)).empty() && unpackGzip(gzip.substr(0, 12)).empty());
		CHECK(inflateRaw("").empty() && unpackGzip("kein gzip").empty());
	}

	// ---- Downloads und Barcode-Abfrage mit nachgemachtem Netzwerk
	{
		const auto wait = [](auto& job) {
			for (int i = 0; i < 500 && job.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
			return job.take();
		};
		std::atomic<int> cancelled = 0;
		const Http http = [&](const HttpRequest& r, const std::atomic<bool>& cancel) -> HttpAnswer {
			if (r.url.ends_with("/langsam")) {
				while (!cancel) std::this_thread::sleep_for(std::chrono::milliseconds(1));
				++cancelled;
				return {0, "", "", "abgebrochen"};
			}
			if (!r.follow || !r.user.empty()) return {500};
			if (r.url.find("/product/111") != std::string::npos)
				return {200, R"({"status":1,"product":{"product_name":"Skyr","image_front_small_url":"https://images.openfoodfacts.org/s.jpg","nutriments":{"energy-kcal_100g":62,"proteins_100g":11}}})"};
			if (r.url.find("/product/222") != std::string::npos) return {503};
			return r.url.ends_with("/s.jpg") ? HttpAnswer{200, "bild"} : r.url.ends_with("/a") ? HttpAnswer{200, "A"} : HttpAnswer{404};
		};
		Download d;
		CHECK(!d.busy() && !d.take());
		d.start(http, "https://x.de/a");
		auto r = wait(d);
		CHECK(r && r->status == 200 && r->text == "A" && !d.take() && !d.busy());
		d.start(http, "https://x.de/langsam");  // eine neue Anfrage verdrängt die alte
		CHECK(d.busy() && !d.take());
		d.start(http, "https://x.de/a");
		r = wait(d);
		CHECK(r && r->text == "A");
		d.start(http, "https://x.de/langsam");
		d.cancel();
		CHECK(!d.busy() && !d.take());
		{
			std::vector<Download> many(5);  // wie die Vorschaubilder: Schließen wartet nicht
			for (Download& x : many) x.start(http, "https://x.de/langsam");
			many.erase(many.begin());
			CHECK(many[0].busy());
		}
		finishDownloads();
		CHECK(cancelled == 7);
		d.start({}, "https://x.de/a");  // System ohne Netzwerk
		r = wait(d);
		CHECK(r && r->status == 0);

		ProductLookup p;
		p.start(http, "111");
		auto found = wait(p);
		CHECK(found && found->online && found->barcode == "111" && found->product && found->product->name == "Skyr" && found->image.size() == 4);
		p.start(http, "222");
		found = wait(p);
		CHECK(found && !found->online && found->error == "Antwort 503 vom Server" && !found->product);
		p.start(http, "333");
		found = wait(p);
		CHECK(found && found->online && !found->product);
		finishDownloads();
	}

	// ---- Bilddateien
	{
		// Nur das mittlere Quadrat ist weiß
		const auto f = std::make_shared<Frame>(64, 32);
		for (size_t i = 0; i < f->bgra.size(); ++i) f->bgra[i] = i % 4 == 3 || (i / 4 % 64 >= 16 && i / 4 % 64 < 48) ? 255 : 0;
		const auto square = decodeImage(encodeSquare(f), 1000), whole = decodeImage(encodeFrame(f), 1000);
		CHECK(square && square->width == square->height && square->bgra[0] > 240 && square->bgra[square->bgra.size() - 4] > 240);
		CHECK(whole && whole->width == 64 && whole->height == 32 && whole->bgra[0] < 15 && whole->bgra[32 * 4] > 240);
		CHECK(!decodeImage({1, 2}, 10));
		const auto none = std::make_shared<Frame>(0, 0);
		CHECK(encodeSquare(none).empty() && encodeFrame(none).empty() && encodeSquare(nullptr).empty() && encodeFrame(nullptr).empty());
	}

	// ---- Faktorgraph: sagt voraus, wo der Code im nächsten Bild ist
	{
		// Wandert 300 Punkte je Sekunde nach rechts und 90 nach unten, die Bilder kommen ungleichmäßig
		const auto truth = [](double t) { return BarcodePlace{100, 200, 400, 230}.moved(float(300 * t), float(90 * t)); };
		const double times[]{0, .03, .07, .1, .13, .2, .23, .27, .3, .33, .37, .4};
		const auto us = [](double seconds) { return std::uint64_t(std::llround(seconds * 1e6)); };
		MotionGraph graph;
		CHECK(graph.at(us(1)).length() == 0);
		int i = 0;
		for (const double t : times) {
			BarcodePlace p = truth(t).moved(i % 2 ? .6f : -.6f, 0);  // Messfehler
			if (i == 4) p = {p.x2, p.y2, p.x1, p.y1};                // rückwärts gelesen
			if (i == 7) p = p.moved(0, 120);                         // danebengegriffen
			graph.add(p, true, us(t));
			++i;
		}
		CHECK(truth(.43).step(graph.at(us(.43))) < .02f && truth(.5).step(graph.at(us(.5))) < .05f);
		graph = {};
		graph.add(truth(0), true, us(5));
		CHECK(truth(0).step(graph.at(us(5.1))) < .01f);
		graph.add(truth(.1), true, us(5));  // zwei Bilder mit derselben Zeit
		CHECK(std::isfinite(graph.at(us(5.1)).x()));

		// Neustart: einmal woanders zählt nicht, zweimal schon
		const auto walk = [&](MotionGraph& g, BarcodePlace from, double begin, int count) {
			bool all = true;
			for (int n = 0; n < count; ++n) all &= g.add(from.moved(float(10 * n), 0), true, us(begin + n / 30.));
			return all;
		};
		const BarcodePlace here{100, 200, 400, 200}, there = here.moved(0, 900);
		graph = {};
		CHECK(walk(graph, here, 0, 8));
		CHECK(!graph.add(there, true, us(8 / 30.)) && there.step(graph.at(us(9 / 30.))) < .001f);                          // dort als Nächstes suchen
		CHECK(graph.add(here.moved(90, 0), true, us(9 / 30.)) && here.moved(100, 0).step(graph.at(us(10 / 30.))) < .02f);  // war ein Lesefehler
		CHECK(!graph.add(there, true, us(10 / 30.)) && graph.add(there, true, us(11 / 30.)) && there.step(graph.at(us(12 / 30.))) < .02f);
		// nach einer Pause gilt die alte Bewegung nicht mehr, auch nicht die Entfernung
		CHECK(graph.add(here, true, us(11 / 30. + rules::motion::kPause + .1)) && here.step(graph.at(us(11 / 30. + rules::motion::kPause + .13))) < .001f);
		// plötzlich in die andere Richtung
		graph = {};
		walk(graph, here, 0, 10);
		double t = 10 / 30.;
		for (int n = 1; n <= rules::motion::kStrangers + 2; ++n, t += 1 / 30.) graph.add(here.moved(float(90 - 25 * n), 0), true, us(t));
		CHECK(here.moved(float(90 - 25 * (rules::motion::kStrangers + 3)), 0).step(graph.at(us(t))) < .03f);
	}

	// ---- Regeln: Jede einzelne muss stimmen, damit eine Nummer gilt
	{
		const rules::accept::Evidence good{false, true, 7, 8, 12, 12, 3};
		const auto with = [&](const auto& change) {
			auto e = good;
			change(e);
			return rules::accept::recognised(e);
		};
		CHECK(rules::accept::recognised(good));
		CHECK(!with([](auto& e) { e.lead = 6.9f; }) && !with([](auto& e) { e.points = 7; }) && !with([](auto& e) { e.lines = 11; }));
		CHECK(!with([](auto& e) { e.otherLines = 4; }) && !with([](auto& e) { e.clear = false; }) && !with([](auto& e) { e.shortCode = true; }));
		CHECK(with([](auto& e) {
			e.shortCode = true;
			e.lead = 12;
		}) && !with([](auto& e) {
			e.shortCode = true;
			e.lead = 12;
			e.clear = false;
		}));
		CHECK(with([](auto& e) {
			e.lines = 8;
			e.points = 12;
		}) && !with([](auto& e) {
			e.lines = 7;
			e.points = 99;
		}));
	}

	// ---- Scanner: Die Kamera wartet auf niemanden, und kein Empfänger auf einen anderen
	{
		using namespace std::chrono;
		const auto wait = [](const auto& done) {
			for (int i = 0; i < 3000; ++i) {
				if (done()) return true;
				std::this_thread::sleep_for(milliseconds(1));
			}
			return false;
		};
		const auto imageAt = [&](std::uint64_t at) {
			auto bytes = std::make_unique<std::uint8_t[]>(imageBytes(640, 480));
			std::fill_n(bytes.get(), imageBytes(640, 480), std::uint8_t(128));
			return std::make_shared<const CameraImage>(CameraImage{640, 480, at, ColorMix::Bt601, std::move(bytes)});
		};
		{
			const Clock clock;
			const std::uint64_t from = clock.now();
			CHECK(std::abs(double(from) / 1e6 - double(std::time(nullptr))) < 5 && clock.now() >= from);
		}
		{
			// Aus Helligkeit und Farbe wird ein Farbbild
			CameraImage phone{4, 2, 3, ColorMix::Bt601, std::unique_ptr<const std::uint8_t[]>(new std::uint8_t[12]{10, 20, 30, 40, 50, 60, 70, 80, 128, 128, 128, 255})};  // rechts rot
			CHECK(imageBytes(4, 2) == 12 && grayOf(phone).size() == 8 && grayOf(phone)[7] == 80 && colorsOf(phone).size() == 4 && colorsOf(phone)[1] == 128 && colorsOf(phone).back() == 255);
			const auto pixel = [&](int x, int y) {
				const auto f = scanner::colorOf(phone);
				CHECK(f->width == 4 && f->height == 2);
				const std::uint8_t* p = &f->bgra[size_t(y * f->width + x) * 4];
				return std::array<int, 4>{p[0], p[1], p[2], p[3]};
			};
			CHECK(pixel(0, 0) == (std::array<int, 4>{10, 10, 10, 255}) && pixel(1, 1) == (std::array<int, 4>{60, 60, 60, 255}));
			CHECK(pixel(3, 0) == (std::array<int, 4>{40, 0, 218, 255}));
			phone.mix = ColorMix::Bt709;
			CHECK(pixel(3, 0) == (std::array<int, 4>{40, 0, 240, 255}));

			// Rot zuerst: dieselben Bytes bedeuten etwas anderes, vertauscht sind es wieder dieselben Farben
			CameraImage other{4, 2, 3, ColorMix::Bt601, std::unique_ptr<const std::uint8_t[]>(new std::uint8_t[12]{10, 20, 30, 40, 50, 60, 70, 80, 128, 90, 255, 100}), ColorOrder::RedBlue};
			CameraImage usual{4, 2, 3, ColorMix::Bt601, std::unique_ptr<const std::uint8_t[]>(new std::uint8_t[12]{10, 20, 30, 40, 50, 60, 70, 80, 90, 128, 100, 255})};
			CHECK(usual.order == ColorOrder::BlueRed && scanner::colorOf(other)->bgra == scanner::colorOf(usual)->bgra);
			other.order = ColorOrder::BlueRed;
			CHECK(scanner::colorOf(other)->bgra != scanner::colorOf(usual)->bgra);

			// Die Kamera auf Android dreht selbst. Hier 3 x 2 Punkte, dazwischen Lücken (0).
			const std::vector<std::uint8_t> plane{1, 0, 2, 0, 3, 0, 0, 4, 0, 5, 0, 6};
			const auto rotated = [](const std::vector<std::uint8_t>& from, int w, int h, int row, int step, int turn) {
				std::vector<std::uint8_t> out(size_t(w) * size_t(h));
				CHECK(turned(from.data(), w, h, row, step, turn, out.data()) == out.data() + out.size());
				return out;
			};
			CHECK(rotated(plane, 3, 2, 7, 2, 0) == std::vector<std::uint8_t>({1, 2, 3, 4, 5, 6}) && rotated(plane, 3, 2, 7, 2, 90) == std::vector<std::uint8_t>({4, 1, 5, 2, 6, 3}));
			CHECK(rotated(plane, 3, 2, 7, 2, 180) == std::vector<std::uint8_t>({6, 5, 4, 3, 2, 1}) && rotated(plane, 3, 2, 7, 2, 270) == std::vector<std::uint8_t>({3, 6, 2, 5, 1, 4}));
			std::vector<std::uint8_t> colors(12);  // Blau und Rot abwechselnd, beide gedreht
			turned(plane.data(), 3, 2, 7, 2, 90, colors.data(), 2);
			CHECK(turned(plane.data(), 3, 2, 7, 2, 0, colors.data() + 1, 2) == colors.data() + 13);
			CHECK(colors == std::vector<std::uint8_t>({4, 1, 1, 2, 5, 3, 2, 4, 6, 5, 3, 6}));
			std::vector<std::uint8_t> big(100 * 70);  // mehrere Kacheln: viermal ein Viertel ist wieder der Anfang
			for (size_t i = 0; i < big.size(); ++i) big[i] = std::uint8_t(i * 7 + i / 251);
			auto round = big;
			for (int i = 0, w = 100, h = 70; i < 4; ++i, std::swap(w, h)) round = rotated(round, w, h, w, 1, 90);
			CHECK(round == big && rotated(big, 100, 70, 100, 1, 90) != big);
		}
		const std::string film = (dir / "film.mp4").string();
		const auto inFilm = [&]  // so viele Bilder sind darin
		{
			int count = 0;
			CHECK(readVideo(film, [&](const std::shared_ptr<const CameraImage>& image) {
				count += image->width == 640;
				return true;
			}));
			return count;
		};
		std::uint64_t at = 1798650000000000;  // Unix-Zeit in Mikrosekunden, wie von der Kamera
		const auto send = [&](int count) {
			const auto from = steady_clock::now();
			for (int i = 0; i < count; ++i) feed(imageAt(at += 1000000 / 30));
			return duration<double, std::milli>(steady_clock::now() - from).count();
		};
		{
			// Farben überstehen den Weg durch FFmpeg, auch wenn Rot zuerst liegt
			auto bytes = std::make_unique<std::uint8_t[]>(imageBytes(640, 480));
			std::fill_n(bytes.get(), imageBytes(640, 480), std::uint8_t(90));
			for (size_t i = lightBytes(640, 480); i < imageBytes(640, 480); i += 2) bytes[i] = 200;  // Rot
			const auto red = std::make_shared<const CameraImage>(CameraImage{640, 480, 5, ColorMix::Bt709, std::move(bytes), ColorOrder::RedBlue});
			const auto small = std::make_shared<const CameraImage>(CameraImage{320, 240, 6, ColorMix::Bt709, std::make_unique<std::uint8_t[]>(imageBytes(320, 240))});
			scanner::Save one(film);
			one.add(red);
			one.add(small);  // passt nicht in denselben Film
			one.finish();
			CHECK(one.done() && one.result().good && one.result().missing == 1 && one.result().seconds == std::vector<double>{0});
			CHECK(readVideo(film, [&](const std::shared_ptr<const CameraImage>& i) {
				CHECK(i->mix == ColorMix::Bt709 && std::abs(grayOf(*i)[5000] - 90) < 3 && std::abs(colorsOf(*i)[5000] - 90) < 3 && std::abs(colorsOf(*i)[5001] - 200) < 3);
				return true;
			}));
			CHECK(inFilm() == 1);
			scanner::Save nowhere((dir / "fehlt" / "film.mp4").string());
			nowhere.add(red);
			nowhere.finish();
			CHECK(nowhere.done() && !nowhere.result().good && nowhere.result().missing == 1 && !readVideo((dir / "fehlt.mp4").string(), [](const auto&) { return true; }));
		}
		{
			BarcodeImageViewer scannerViewer;
			Scanner<BarcodeReader, BarcodeProgress, BarcodeImageViewer> scanner(scannerViewer);
			CHECK(scanner.camera.available() && scanner.save().done() && !std::atomic_load(&scannerViewer.current_image));
			scanner.record(film);  // ohne Kamera gibt es nichts aufzunehmen
			CHECK(!scanner.save().running() && scanner.save().seconds() == 0);
			scanner.start({});
			std::shared_ptr<const CameraImage> image;
			const auto next = [&] {
				const auto before = std::exchange(image, std::atomic_load(&scannerViewer.current_image));
				return image && image != before;
			};
			const auto done = [&] { return scanner.save().done(); };
			const auto first = imageAt(at);
			feed(first);
			CHECK(wait(next) && image == first);  // dasselbe Bild, keine Kopie
			send(3);
			CHECK(wait([&] { return std::atomic_load(&scannerViewer.current_image)->timestamp == at; }));  // am Ende kommt das neueste an

			// Speichern hält weder die Kamera noch die Vorschau auf, und nichts geht verloren
			scanner.record(film);
			CHECK(scanner.save().running() && send(40) < 100);
			CHECK(wait(next));
			scanner.record("nicht jetzt.mp4");  // es läuft schon eine
			scanner.stopRecording();
			const double length = scanner.save().seconds();
			send(5);                                                                                                                    // zählt nicht mehr
			CHECK(!scanner.save().running() && wait([&] { return std::atomic_load(&scannerViewer.current_image)->timestamp == at; }));  // die Vorschau läuft weiter
			CHECK(wait(done) && scanner.save().seconds() == length);
			const scanner::Save::Result r = scanner.save().result();
			CHECK(r.good && !r.missing && r.seconds.size() == 40 && r.seconds[0] == 0 && std::is_sorted(r.seconds.begin(), r.seconds.end()));
			CHECK(inFilm() == 40 && !std::filesystem::exists("nicht jetzt.mp4"));

			// Kommt es nicht nach, warten die Bilder, keines geht verloren
			scanner.record(film);
			send(200);
			scanner.stopRecording();
			CHECK(wait(done) && !scanner.save().result().missing && scanner.save().result().seconds.size() == 200 && inFilm() == 200);

			// Nach stop() zählt nichts mehr von vorher
			send(3);
			scanner.stop();
			CHECK(!std::atomic_load(&scannerViewer.current_image));
			feed(first);  // ein spätes Bild vom System fällt einfach weg
			std::this_thread::sleep_for(milliseconds(30));
			CHECK(!std::atomic_load(&scannerViewer.current_image));

			// Ein neuer Start fängt von vorn an, mitten in der Aufnahme gestoppt wird trotzdem alles gespeichert
			scanner.start({});
			scanner.record(film);
			send(20);
		}  // mitten in der Aufnahme beendet: alles wird noch gespeichert
		CHECK(inFilm() == 20);
		std::ifstream times(std::filesystem::path(film).parent_path() / "serie.json");
		CHECK(nlohmann::json::parse(times, nullptr, false).at("sekunden").size() == 20);  // die Zeiten liegen daneben

		std::vector<std::shared_ptr<const BarcodeProgress>> all;
		std::atomic<int> count = 0;
		BarcodeImageViewer testViewer;
		Scanner<BarcodeReader, BarcodeProgress, BarcodeImageViewer> test(testViewer);
		test.details_subject.get_observable() | rpp::operators::subscribe([&](const std::shared_ptr<const BarcodeProgress>& details) {
			all.push_back(details);
			++count;
		});
		CameraDevices devices;
		CHECK(devices.all().size() == 2 && devices.index() == 0);
		test.start(devices.selected());
		send(3);
		CHECK(wait([&] { return count == 3; }) && all[0]->width == 640 && all[2]->timestamp == at && all[2]->frames == 3);  // jedes Bild nur einmal gelesen
		test.stop();
		CHECK(opened == "a");
		devices.select(1);
		test.start(devices.selected());  // auch nach einem neuen Start, mit der anderen Kamera
		CHECK(opened == "b");
		devices.refresh();
		CHECK(devices.selected().name == "Hinten");
		send(2);
		CHECK(wait([&] { return count == 5; }) && all[4]->timestamp == at);
		// Zu jedem Bild gibt es genau einmal Details, sonst passte der Rahmen nach zip zum falschen Bild
		const auto numbered = [](std::uint64_t timestamp) {
			auto bytes = std::make_unique<std::uint8_t[]>(imageBytes(640, 480));
			return std::make_shared<const CameraImage>(CameraImage{640, 480, timestamp, ColorMix::Bt601, std::move(bytes)});
		};
		BarcodeReader zipped;
		for (int i = 1; i <= 20; ++i) {  // auch mit Lücken
			const auto image = numbered(std::uint64_t(i) * (i % 7 ? 33333 : 900000));
			CHECK(zipped.add(*image, image->timestamp).timestamp == image->timestamp);
		}
		zipped.end();
		CHECK(zipped.add(*numbered(1), 1).frames == zipped.add(*numbered(2), 2).frames);  // liest nicht mehr, liefert aber weiter

		// Ein erkannter Code steht nur in den Details zu dem Bild, in dem er erkannt wurde
		CHECK(all[4]->code.empty());
		for (unsigned i = 1; i <= 2; ++i) {
			auto bytes = std::make_unique<std::uint8_t[]>(imageBytes(960, 720));
			std::ranges::copy(picture("4056489321347", 4, 8, 0, 12, i), bytes.get());
			feed(std::make_shared<const CameraImage>(CameraImage{960, 720, at += 150000, ColorMix::Bt601, std::move(bytes)}));
		}
		send(1);
		CHECK(wait([&] { return count == 8; }) && all[6]->code == "4056489321347" && all[7]->code.empty());
		CHECK(test.camera.state() == Camera::State::Running);
	}

	// Nährwerttabelle: Beschriftung und Zahl getrennt, zweite Spalte ist die Portion
	{
		const auto box = [](const char* text, float x, float y, float w) { return TextBox{text, {{{x, y}, {x + w, y}, {x + w, y + 30}, {x, y + 30}}}}; };
		const auto value = [](const auto& table, Nutrient n) { return table[std::size_t(n)] ? table[std::size_t(n)]->value : -1; };
		const std::vector<TextBox> table{box("Nährwerte", 100, 100, 200), box("je 100 g", 400, 100, 150), box("je Portion 30 g", 700, 100, 200), box("Energie", 100, 150, 150), box("1560 kJ / 370 kcal", 400, 150, 250),
		    box("468 kJ / 111 kcal", 700, 150, 250), box("Fett", 100, 200, 80), box("7,0 g", 400, 200, 80), box("2,1 g", 700, 200, 80), box("- davon gesättigte Fettsäuren", 100, 250, 300), box("1,3 g", 405, 250, 80),
		    box("0,4 g", 700, 250, 80), box("Kohlenhydrate", 100, 300, 200), box("58,7 g", 400, 300, 90), box("davon Zucker", 100, 350, 200), box("0,79", 400, 350, 80), box("Ballaststoffe", 100, 400, 200), box("10 g", 400, 400, 80),
		    box("EiweiB", 100, 450, 100), box("13,5 g", 400, 450, 90), box("4,1 g", 700, 450, 80), box("Salz", 100, 500, 80), box("0,02 g", 400, 500, 80)};
		const auto all = readTable(table);
		CHECK(value(all, Nutrient::Kilojoule) == 1560 && value(all, Nutrient::Kcal) == 370 && value(all, Nutrient::Fat) == 7 && value(all, Nutrient::Saturated) == 1.3 && value(all, Nutrient::Carbs) == 58.7);
		CHECK(value(all, Nutrient::Sugar) == .7 && value(all, Nutrient::Fiber) == 10 && value(all, Nutrient::Protein) == 13.5 && value(all, Nutrient::Salt) == .02);
		// Portion zuerst, alles in einem Stück, Tausenderpunkt, Einheiten vorn, Prozent vom Tagesbedarf
		CHECK(value(readTable({box("30 g", 400, 100, 80), box("100 g", 700, 100, 80), box("Fett", 100, 200, 80), box("2,1 g", 400, 200, 80), box("7 g", 700, 200, 60)}), Nutrient::Fat) == 7);
		const auto line = readTable({box("Brennwert 1.560 kJ / 370 kcal", 100, 100, 500), box("Eiweiß 13 g 26%", 100, 150, 300)});
		CHECK(value(line, Nutrient::Kilojoule) == 1560 && value(line, Nutrient::Kcal) == 370 && value(line, Nutrient::Protein) == 13);
		const auto before = readTable({box("Brennwert (kJ/kcal)", 100, 100, 300), box("264/63", 500, 100, 100)});
		CHECK(value(before, Nutrient::Kilojoule) == 264 && value(before, Nutrient::Kcal) == 63);
		// Schräg gehalten: um 20 Grad gedreht liegt der Wert nicht mehr auf derselben Höhe
		std::vector<TextBox> turned = table;
		for (TextBox& b : turned)
			for (auto& [x, y] : b.corners) std::tie(x, y) = std::pair{x * .94f - y * .342f, x * .342f + y * .94f};
		const auto slanted = readTable(turned);
		CHECK(value(slanted, Nutrient::Kcal) == 370 && value(slanted, Nutrient::Protein) == 13.5 && value(slanted, Nutrient::Sugar) == .7);
		CHECK(value(readTable({box("Zutaten: Mehl, Zucker 12%, Eiweiß", 100, 100, 500)}), Nutrient::Sugar) == -1);

		// Erst mehrere gleiche Bilder zählen, und nur wenn alles zusammenpasst
		const CameraImage image{1920, 1080};
		std::uint64_t time = 1000000;
		NutritionReader reader;
		written = table;
		CHECK(!reader.add(image, time += 500000).nutrition && !reader.add(image, time += 500000).nutrition);
		const NutritionProgress third = reader.add(image, time += 500000);
		CHECK(third.nutrition && third.nutrition->kcal == 370 && third.nutrition->protein == 13.5 && third.energyFits && third.sumFits && third.frames == 3);
		CHECK(!reader.add(image, time).nutrition && reader.add(image, time).frames == 3);  // kam während des Lesens
		NutritionReader wrong;
		written[19].text = "73,5 g";  // in jedem Bild derselbe Lesefehler beim Eiweiß
		for (int i = 0; i < 6; ++i) CHECK(!wrong.add(image, time += 500000).nutrition);
		// Nussmus von der Seite: Die Werte laufen enger zusammen als die Beschriftungen, Kommas und Buchstaben fehlen
		std::vector<TextBox> spread;
		const auto row = [&](float line, const char* label, const char* text) {
			if (*label) spread.push_back(box(label, 100, 100 + 60 * line, 200));
			if (*text) spread.push_back(box(text, 650, 130 + 52 * line, 80));
		};
		row(0, "ENERGIE", "2270 kJ / 544 kcal"), row(1, "FETI", "32 g"), row(2, "DAVON GESATTIGTE", ""), row(2.5f, "", "57g"), row(3, "FETTSAUREN", ""), row(4, "KOHLENHYORATE", "54 g"), row(5, "DAVON ZUCKER", "5Tg"),
		    row(6, "BALASTSTOFFE", "36g"), row(7, "EWISS", "81g"), row(8, "SALZ", "012 g");
		written = spread;
		NutritionReader side;
		side.add(image, time += 500000), side.add(image, time += 500000);
		const auto cream = side.add(image, time += 500000);
		CHECK(cream.nutrition && cream.nutrition->kcal == 544 && cream.nutrition->protein == 8.1 && cream.rows[std::size_t(Nutrient::Fat)].value == 32 && cream.rows[std::size_t(Nutrient::Sugar)].value == 51 &&
		      cream.rows[std::size_t(Nutrient::Salt)].value == .12);
		// Kaugummi: mehrwertige Alkohole haben weniger Kalorien
		spread.clear();
		row(0, "ENERGIE", "644 kJ/155 kcal"), row(1, "FETT", "0 g"), row(2, "KOHLENHYDRATE", "62 g"), row(3, "DAVON - ZUCKER", "0 g"), row(4, "- MEHRWERTIGE ALKOHOLE", "62 g"), row(5, "EIWEISS", "0 g"), row(6, "SALZ", "0,04 g");
		written = spread;
		NutritionReader gum;
		gum.add(image, time += 500000), gum.add(image, time += 500000);
		const auto chewed = gum.add(image, time += 500000);
		CHECK(chewed.nutrition && chewed.nutrition->kcal == 155 && chewed.nutrition->protein == 0);
		wrong.end();
		CHECK(wrong.add(image, time += 500000).frames == 6);
	}

	std::filesystem::remove_all(dir);
	std::printf(failures ? "%d Fehler\n" : "Alle Tests bestanden\n", failures);
	return failures != 0;
}
