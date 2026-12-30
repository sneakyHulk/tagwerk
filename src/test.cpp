#include "uuid.h"
#include "versions.h"
#include "platform.h"
#include "download.h"
#include "zip.h"
#include "lidl.h"
#include "nutrition.h"
#include "pictures.h"
#include "log.h"
#include "mensa.h"
#include "recipes.h"
#include "receipt.h"
#include "scan.h"
#include "sync.h"

#include <nlohmann/json.hpp>

#include <thread>
#include <chrono>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>

using namespace tagwerk;

static int failures = 0;
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            std::printf("FEHLER Zeile %d: %s\n", __LINE__, #x);                                                        \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (false)

// Beispiele nur für die Tests, die App selbst kennt keine eingebauten Lebensmittel
static const std::vector<Food>& builtinFoods()
{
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
        // Häufiges vom Einkauf, damit der Kassenzettel mehr erkennt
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

static const Food& builtinFood(const std::string& name)
{
    for (const Food& f : builtinFoods())
        if (f.name == name)
            return f;
    throw std::logic_error("Unbekanntes Lebensmittel: " + name);
}

int main()
{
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
    for (const RecipeData& recipe : store.recipes())
    {
        std::vector<std::string> missing;
        const Nutrition n = nutritionOf(recipe, builtinFoods(), &missing);
        CHECK(missing.empty() && n.kcal > 400 && n.kcal < 1000 && n.protein >= 25);
        const Flow flow = flowOf(recipe, builtinFoods());
        CHECK(flow.nodes.size() == recipe.parts.size() + recipe.steps.size() + 1);
        std::vector<int> used(flow.nodes.size(), 0);
        for (size_t i = 0; i < flow.nodes.size(); ++i)
        {
            const FlowNode& node = flow.nodes[i];
            CHECK(node.start >= 0 && !node.text.empty() && (!node.ingredient() || (!node.amount.empty() && node.inputs.empty())));
            for (const int in : node.inputs)
            {
                CHECK(in < int(i));
                ++used[size_t(in)];
                CHECK(flow.nodes[size_t(in)].start + flow.nodes[size_t(in)].minutes == node.start);
            }
            for (const int in : node.shared)
                CHECK(in < int(i) && flow.nodes[size_t(in)].ingredient() && node.text.find("½ EL Öl") != std::string::npos);
        }
        for (size_t i = 0; i + 1 < used.size(); ++i)
            CHECK(used[i] == 1);
        std::printf("Mahlzeit %-40s %2d Min., %4.0f kcal, %2.0f g\n", recipe.name.c_str(), flow.minutes, n.kcal, n.protein);
    }
    CHECK(amountText(builtinFood("Vollkornbrot"), 150) == "3 Scheiben" && amountText(builtinFood("Skyr"), 150) == "150 g");
    {
        // Eigenes Rezept auf Basis eines eigenen Lebensmittels
        RecipeData own{"Testbrei", 2, "warm", {{"Haferzeug", 100, "", true, 0}, {"Salz", 0, "etwas", false, 1}},
                       {{"Mischen", 2, 1}, {"Kochen", 5, 2}, {"Ruhen", 3}}};
        own.parts[1].also = 0;
        store.addFood({"Haferzeug", 400, 10, 50, "EL"});
        store.setRecipe("", own);
        CHECK(std::abs(nutritionOf(own, store.foods()).kcal - 400) < 1e-9 && flowOf(own, store.foods()).minutes == 10);
        store.removeFood("Haferzeug");
        store.addFood({"Haferflocken fein", 400, 10, 50, "EL"});
        store.renameFood("Haferzeug", "Haferflocken fein");
        store.removeFood("Haferflocken fein");
        own.removeStep(1); // Salz und Mischen rücken zum Ruhen weiter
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
    store.edit(monday).addBelly({425, 94.5}); // nichts wird ersetzt
    CHECK(sportText(store.day(monday)) == "Kraftübungen" && sportText(store.day(monday + days(1))).empty());
    store.setSport("", {"Badminton", 75, "Halle"});
    store.edit(monday + days(1)).addSport({"Badminton", 80, 18 * 60});
    store.edit(monday + days(1)).addSport({"Schwimmen", 40, 7 * 60});
    store.setSport("Badminton", {"Federball", 75, "Halle"});
    store.settings.targetKcal = 2200;
    CHECK(store.save());
    Store loaded(path, monday + days(30));
    CHECK(loaded.load().empty());
    CHECK(std::abs(*loaded.day(monday).weight() - 83.475) < 1e-9 && loaded.day(monday).setsDone.at("Push-ups").mask == 5 &&
          loaded.day(monday).setsDone.at("Push-ups").kg == 7.5);
    CHECK(lastWorkout(loaded, "Push-ups", monday + days(3))->second.count() == 2 && !lastWorkout(loaded, "Push-ups", monday));
    CHECK(loaded.training().size() == 6 && loaded.training()[4].name == "Unterarmstütz" && loaded.training()[4].kg == 2.5 &&
          loaded.training()[4].steps.size() == 2 && loaded.training()[4].steps[1].seconds == 60 && loaded.training()[4].cues[0] == "atmen");
    CHECK(loaded.recipes().size() == 11);
    CHECK(loaded.sessions().size() == 2 && loaded.sessions()[0].exercises[1] == "Push-ups" &&
          loaded.sessions()[0].exercises[5] == "Unterarmstütz" && loaded.sessions()[1].pause == 90);
    loaded.removeExercise("Push-ups");
    CHECK(loaded.sessions()[0].exercises.size() == 5 && loaded.sessions()[1].exercises.empty());
    for (const RecipeData& r : loaded.recipes())
        if (r.name == "Testbrei")
            CHECK(r.portions == 2 && r.parts[0].name == "Haferflocken fein" && r.parts[1].also == 0 && r.parts[1].into == 1 &&
                  r.steps[0].into == 1 && r.steps[2].into == -1 && r.note == "warm");
    CHECK(loaded.day(monday).belly() == 95 && loaded.day(monday).bellies.size() == 2 && loaded.day(monday).bellies[0].minute == 425);
    CHECK(sportText(loaded.day(monday + days(1))) == "Schwimmen 40 Min., Federball 80 Min.");
    CHECK(loaded.day(monday + days(1)).sports[1].start == 1080 && loaded.sports().size() == 5 &&
          loaded.sports()[0].name == "Federball" && loaded.sports()[0].note == "Halle");
    CHECK(loaded.day(monday).entries[0].minute == 750 && loaded.day(monday).entries[0].name == "Suppe");
    CHECK(loaded.day(monday).weighings.size() == 2 && loaded.day(monday).weighings[1].worn == "Hose, T-Shirt, Hoodie");
    CHECK(std::abs(loaded.day(monday).weighings[1].net() - 83.55) < 1e-9 && loaded.settings.clothes[2] == 0.75);
    {
        std::ifstream file(path + "/v2/gewicht.json");
        const std::string text(std::istreambuf_iterator<char>(file), {});
        CHECK(text.find("\"hose\": true") != std::string::npos && text.find("\"hoodie\": false") != std::string::npos);
        CHECK(text.find("kleidung") == std::string::npos);
        loaded.settings.clothes = {1, 1, 1}; // neue Einstellung gilt für alle Messungen
        loaded.updateClothes();
        CHECK(std::abs(loaded.day(monday).weighings[1].net() - 82.1) < 1e-9 && std::abs(*loaded.day(monday).weight() - 82.75) < 1e-9);
    }
    CHECK(parseTime("07:05") == 425 && timeText(425) == "07:05" && !parseTime("24:00") && !parseTime("7") &&
          !parseTime("12:60"));
    CHECK(loaded.day(monday).entries.size() == 1 && loaded.settings.targetKcal == 2200);
    CHECK(loaded.foods().size() == 1);

    // Dateien der ersten Version mit nur einem Gewicht pro Tag
    const auto writeOld = [](const std::string& folder, const std::string& text)
    {
        std::filesystem::create_directories(folder);
        std::ofstream(folder + "/daten.json") << text;
    };
    writeOld(path + "-alt", R"({"settings":{"targetKcal":2100},"foods":[],"receiptNames":{"xy":""},"days":{"2026-12-28":
        {"weight":82.5,"belly":95,"work":false,"sets":{"1":3},"entries":[{"slot":3,"name":"A","kcal":5,"protein":1}]}}})");
    for (int start = 0; start < 2; ++start) // erst aufteilen, dann aus den einzelnen Dateien lesen
    {
        Store old(path + "-alt", monday + days(start));
        CHECK(old.load().empty() && old.day(monday).weight() == 82.5 && old.day(monday).belly() == 95 && old.day(monday).bellies[0].minute == -1);
        CHECK(old.settings.targetKcal == 2100 && old.receiptFood("XY") == "");
        CHECK(old.day(monday).setsDone.at("Liegestütze").mask == 3);
        CHECK(old.day(monday).entries.at(0).minute == -1);
        CHECK(!std::filesystem::exists(path + "-alt/daten.json") && std::filesystem::exists(path + "-alt/daten.json.alt"));
        CHECK(std::filesystem::exists(path + "-alt/v2/gewicht.json") && std::filesystem::exists(path + "-alt/v2/bauchumfang.json"));
    }

    // Nährwerttabelle: Beschriftung und Zahl getrennt, zweite Spalte ist die Portion
    const std::vector<TextBox> label{{"Nährwerte je 100 g", .1f, .1f, .4f, .03f}, {"Portion 30 g", .7f, .1f, .2f, .03f},
                                     {"Energie", .1f, .2f, .2f, .03f},           {"1560 kJ / 370 kcal", .4f, .2f, .2f, .03f},
                                     {"468 kJ / 111 kcal", .7f, .2f, .2f, .03f}, {"Fett", .1f, .3f, .1f, .03f},
                                     {"7,0 g", .4f, .3f, .1f, .03f},             {"4,1 g", .7f, .41f, .1f, .03f},
                                     {"13,5 g", .4f, .4f, .1f, .03f},            {"Eiweiß", .1f, .4f, .1f, .03f}};
    const auto read = readLabel(label);
    CHECK(read && read->kcal == 370 && std::abs(read->protein - 13.5) < 1e-9);
    const auto slash = readLabel({{"Brennwert (kJ/kcal)", .1f, .2f, .2f, .03f}, {"264/63", .5f, .2f, .1f, .03f},
                                  {"Eiweiß 11 g", .1f, .3f, .2f, .03f}});
    CHECK(slash && slash->kcal == 63 && slash->protein == 11);
    CHECK(!readLabel({{"Energie 63 kcal", 0, .2f, .2f, .03f}}));                                      // Eiweiß fehlt
    CHECK(!readLabel({{"Energie 63 kcal", 0, .2f, .2f, .03f}, {"Eiweiß 77 g", 0, .3f, .2f, .03f}})); // unmöglich
    CHECK(foodForLabels({"food", "fruit", "banana"}) == "Banane" && foodForLabels({"people"}).empty());

    CHECK(readHeadline({{"1548 kJ", 0, 0, .3f, .2f}, {"Nährwerte", 0, 0, .3f, .15f}, {"Hafer", 0, 0, .3f, .1f}}) ==
          "Hafer");

    const auto product = parseProduct(R"({"product":{"product_name":"Skyr Natur","brands":"Muster, X",
        "serving_quantity":"150","nutriments":{"energy_100g":264,"proteins_100g":"11"}}})");
    CHECK(product && product->name == "Muster Skyr Natur" && product->portion == 150 && product->per100);
    CHECK(product && product->per100 && std::abs(product->per100->kcal - 63.1) < .1 && product->per100->protein == 11);
    CHECK(!parseProduct("{\"status\":0}") && !parseProduct("<html>"));
    const auto bare = parseProduct(R"({"product":{"product_name":"Ohne Werte"}})");
    CHECK(bare && !bare->per100);
    for (const char* id : {"banana", "tuna", "rice", "pasta", "salad", "grilled_chicken", "yogurt", "bread"})
        builtinFood(foodForLabels({id})); // wirft bei unbekanntem Namen

    // Stück oder Gramm am Namen erkennen
    const auto unit = [](const char* name)
    {
        const auto g = guessUnit(name);
        return g ? g->unit : std::string();
    };
    CHECK(unit("Grafschafter Weizenbrötchen") == "Stück" && unit("6 Eier, Bodenhaltung") == "Stück");
    CHECK(unit("Äpfel") == "Stück" && unit("Vollkorn-Wraps") == "Stück" && unit("BRÖTCHEN") == "Stück");
    CHECK(unit("Vollkornbrot") == "Scheibe" && unit("Buttertoast") == "Scheibe");
    CHECK(guessUnit("Knäckebrot")->grams == 10);
    for (const char* name : {"Milbona Skyr Apfel", "Bananenchips", "Apfelsaft", "Apfelmus", "Basmati Reis", "Hähnchenbrust",
                             "Leipziger Allerlei", "Eiersalat", "Brotaufstrich Paprika", "Haferflocken", ""})
        CHECK(!guessUnit(name));

    CHECK(unit("Bürger Gemüse-Maultaschen") == "Stück" && unit("Rote Zwiebeln") == "Stück" && guessUnit("Zwiebel")->grams == 80 && unit("Knoblauch") == "Zehe" && unit("Zitrone") == "Stück");
    for (const char* name : {"Passierte Tomaten", "Röstzwiebeln", "Knoblauch Granulat", "Zwiebelpulver", "Paprikapulver", "Zitronensaft", "Geschälte Tomaten"})
        CHECK(!guessUnit(name));
    CHECK(amountText({"Rote Zwiebeln", 43, 1.3, 80, "Stück"}, 80) == "1 Stück" && amountText({"Rote Zwiebeln", 43, 1.3, 80, "Stück"}, 90) == "90 g");
    CHECK(unitName("Zehe", 2) == "Zehen");

    // Abhaken: 0 und 1 kommen in 2, 2 und 3 in 4, 1 zur Hälfte auch in 5, alles in 6
    {
        Flow f;
        f.nodes = {{"A"}, {"B"}, {"S1", "", true, 1, {0, 1}}, {"C"}, {"S2", "", true, 1, {2, 3}}, {"S3", "", true, 1, {}, {1}}, {"Fertig", "", true, 0, {4, 5}}};
        std::set<int> done;
        toggleDone(f, done, 4);
        CHECK((done == std::set<int>{0, 1, 2, 3, 4}));
        toggleDone(f, done, 0); // ohne A sind S1, S2 und Fertig auch nicht erledigt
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
                                          {"B", 2, "", {{"Nudeln", 200}, {"Olivenöl", 10}, {"Bad Reichenhaller Salz", 1}, {"Oregano", 0, "1 TL", false}}, {{"Kochen", 30, -1}}},
                                          {"C", 1, "", {{"Fehlt", 100}}}};
        const auto names = [&](const RecipeFilter& x) { std::string out; for (const auto& r : findRecipes(all, f, x)) out += r.name; return out; };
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
        CHECK(r.plan(l, sets, 30, 1060)[1] == plan[1]); // Plan bleibt, solange nichts abweicht
        CHECK(r.advance(l, sets, 30, 5000) && r.finished == 1220 && sets["Plank"].at[0] == 1220); // alles nachgeholt
        r.back(l, sets, 5000);
        CHECK(r.finished == 0 && r.at == 1 && sets["Plank"].mask == 0 && r.openCount(l[1], sets) == 1);
        r.skip(l, sets, 5005);
        CHECK(r.finished == 5005 && sets["Plank"].mask == 0);

        sets.clear();
        r.start(l, sets, 0);
        r.choose(1, 3); // andere Reihenfolge
        CHECK(r.advance(l, sets, 30, 73) && sets["Plank"].mask == 1 && r.at == 0);
        r.until += 30; // länger Pause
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
        e.oneSided = true; // einarmig, selbst geändert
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
        w.at[2] = 1798512000; // Satz 1 ohne Zeit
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
        c.setStart(590, ten + 1200); // 10 Minuten zu spät gedrückt
        CHECK(c.seconds(ten + 1200) == 1500);
        c.finish(ten + 1800);
        CHECK(c.seconds(ten + 9999) == 2100 && c.breakSince == 0);
        c.setEnd(620, ten + 9999); // schon um 10:20 fertig
        CHECK(c.seconds(ten + 9999) == 1500);
        c.setEnd(1000, ten + 1800); // Zukunft geht nicht
        CHECK(c.end == ten + 1800);
        const long long night = stampOf(day, 20); // nach Mitternacht, Start war gestern um 23:40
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
            for (const int minute : {0, 203, 720, 1439})
                CHECK(fromStamp(stampOf(*parseDate(day), minute)) == std::pair(*parseDate(day), minute));
        CHECK(stampOf(*parseDate("2026-12-29"), 61) - stampOf(*parseDate("2026-12-29"), 0) == 3660);
        const std::string folder = path + "-stempel";
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        std::ofstream(folder + "/bauchumfang.json") << R"([{"datum":"2026-12-29","uhrzeit":"03:24","umfang_cm":96.0},{"datum":"2026-12-29","uhrzeit":"","umfang_cm":95}])";
        const Date day = *parseDate("2026-12-29");
        for (int round = 0; round < 2; ++round)
        {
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
        const Entry e = entryOf(r, f, 0.5); // halbe von zwei Portionen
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
        CHECK(read.size() == 2 && read[0].portions == 0.5 && read[0].parts.size() == 2 && read[0].parts[1].food == "Brot" &&
              read[0].parts[0].kcal100 == 156 && read[1].parts.empty() && read[1].portions == 1);
    }

    // Name aus den Zutaten
    {
        const std::vector<Food> f{{"Vollkornnudeln", 348, 15.6}, {"Golden Sun Rote Linsen", 339, 25.8}, {"Passierte Tomaten", 29, 1.2},
                                  {"Milbona SKYR NATUR", 62.4, 11}, {"Bertolli Olivenöl Cucina neutral", 821, 0},
                                  {"ORYZA Basmati & Wildreis im Glad", 356, 9.7}, {"Bürger Gemüse-Maultaschen", 178, 6.9}};
        const auto name = [&](std::vector<RecipePart> parts) { return nameFromParts({"", 1, "", std::move(parts)}, f); };
        CHECK(name({{"Passierte Tomaten", 250}, {"Golden Sun Rote Linsen", 60}, {"Vollkornnudeln", 80}, {"Bertolli Olivenöl Cucina neutral", 10},
                    {"Salz", 0, "etwas", false}}) == "Vollkornnudeln, Rote Linsen und Passierte Tomaten");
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
    CHECK(store.foods().empty()); // nichts, was nicht selbst angelegt ist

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
        CHECK(pics.saveImage({4}, "Käse & Öl 3,5 %", image) == image && pics.loadImage(image).size() == 1); // ersetzt
        CHECK(pics.imageVersion() != version && pics.saveImage({5}, "Käse-Öl 3.5") == "kaese-oel-3-5-2.jpg"); // nie überschreiben
        pics.removeImage("kaese-oel-3-5-2.jpg");
        pics.removeImage(image);
        CHECK(pics.loadImage(image).empty() && pics.saveImage({1}, "???") == "lebensmittel.jpg");
        pics.removeImage("lebensmittel.jpg");
        const auto good = parseProduct(R"({"product":{"image_front_small_url":"https://images.openfoodfacts.org/a.jpg"}})");
        const auto bad = parseProduct(R"({"product":{"image_front_small_url":"https://example.org/a.jpg"}})");
        CHECK(good && !good->imageUrl.empty() && bad && bad->imageUrl.empty());
    }

    // Kassenzettel, leicht schief: Preise stehen rechts tiefer als die Namen
    {
        std::vector<TextBox> slip;
        const auto row = [&](float y, const char* left, const char* right)
        {
            const float tilt = .05f;
            if (*left)
                slip.push_back({left, .2f, y, .3f, .02f + tilt * .3f, tilt});
            if (*right)
                slip.push_back({right, .7f, y + tilt * .5f, .1f, .02f + tilt * .1f, tilt});
        };
        row(.05f, "LIDL", "");
        row(.10f, "", "EUR");
        row(.15f, "Skyr Natur 500g", "0,99 A");
        row(.18f, "Bio Bananen", "1,02 A");
        row(.21f, "0,854 kg x 1,19 EUR/kg", "");
        row(.24f, "Eier Bodenh. 10er 1,99 x2", "3,98 А"); // kyrillisches A, so liest es macOS manchmal
        row(.27f, "Lidl Plus Rabatt", "-0,30");
        row(.30f, "Pfand 0,25 EM", "0,25 B");
        row(.33f, "Käse-Laugenstange", "0, 59 A");
        row(.36f, "Vol1milch 3,5%", "2.49 A");
        row(.40f, "zu zahlen", "9,07");
        row(.43f, "Kreditkarte", "9,07");
        const auto items = readReceipt(slip);
        std::vector<std::string> names;
        for (const auto& i : items)
            names.push_back(i.name);
        CHECK(names == std::vector<std::string>({"Skyr Natur 500g", "Bio Bananen", "Eier Bodenh. 10er",
                                                 "Käse-Laugenstange", "Vollmilch 3,5%"}));
        CHECK(items.size() == 5 && items[2].price == 3.98 && items[3].price == 0.59);

        // Zwei Ausschnitte eines langen Zettels, dazu einzelne Lesefehler
        ReceiptCollector all;
        for (int i = 0; i < 3; ++i)
            all.add({{"Skyr Natur 500g", .99}, {"Bio Bananen", 1.02}});
        all.add({{"Skyr Natun 500g", .99}, {"Blubb", 7.77}});
        for (int i = 0; i < 3; ++i)
            all.add({{"Bio Bananen", 1.02}, {"Toastbrot", 1.29}});
        const auto merged = all.items();
        CHECK(merged.size() == 3 && merged[0].name == "Skyr Natur 500g" && merged[2].name == "Toastbrot");

        const auto foods = builtinFoods();
        CHECK(suggestFood("Bio Bananen", foods) == "Banane" && suggestFood("Eier Bodenh. 10er", foods) == "Ei");
        CHECK(suggestFood("Passierte Tomaten", foods) == "Passierte Tomaten");
        CHECK(suggestFood("RISPENTOMATEN", foods) == "Tomaten" && suggestFood("Apfelsaft", foods).empty());
        CHECK(suggestFood("Weizenbrötchen", foods) == "Brötchen" && suggestFood("Cola 3,5l", foods).empty());
        CHECK(suggestFood("Vollmilch 3,5%", foods) == "Vollmilch 3,5 %");
        CHECK(suggestFood("Skyr Natur", {{"Milbona Skyr Natur"}, {"Skyr"}}) == "Milbona Skyr Natur");
        CHECK(suggestFood("Küchenrolle 4x64", foods).empty());

        Store shop(path + ".zettel", monday);
        shop.addFood({"Banane", 90, 1.1, 120, "Stück"});
        shop.assignReceipt("Bio Bananen", "Banane");
        shop.assignReceipt("Küchenrolle", "");
        shop.addFood({"Mein Skyr", 62, 11, 200, "Portion"});
        shop.assignReceipt("Skyr Natur 500g", "Mein Skyr");
        shop.renameFood("Mein Skyr", "Lidl Skyr");
        CHECK(shop.receiptFood("Skyr Natur 500g") == "Lidl Skyr" && shop.ownFoods().size() == 2); // Verweise ziehen mit um
        shop.addFood({"Lidl Skyr", 62, 11, 200, "Portion"});
        CHECK(shop.save());
        Store again(path + ".zettel", monday);
        CHECK(again.load().empty());
        CHECK(again.receiptFood("BIO BANANEN") == "Banane" && again.receiptFood("Küchenrolle") == "");
        CHECK(again.receiptFood("Skyr Natun 500g") == "Lidl Skyr" && !again.receiptFood("Skyr Natur 400g"));
        CHECK(!again.receiptFood("Milch 1,5%"));
        again.forgetReceipt("Bio Bananen");
        CHECK(!again.receiptFood("Bio Bananen"));
        // Eigenes Lebensmittel mit eingebautem Namen erscheint nur einmal
        again.addFood({"Tomaten", 20, 1, 80, "Stück"});
        CHECK(again.foods().size() == again.ownFoods().size());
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
        for (const MensaDish& d : dishes)
            CHECK(guessMensa(d).kcal100 > 100 && guessMensa(d).grams > 100);
        CHECK(guessMensa({"Gemüse", "Beilage"}).kcal100 == 45 && guessMensa({"Tomatensuppe", "Tagessupe, Brot, Obst"}).kcal100 < 80);
        std::vector<MensaPortion> plate{{dishes[1], 200}, {mensaSides()[0], 100}};
        CHECK(scaleToPrice(plate, 4.60, 0) && std::abs(plate[0].grams - 267) < 1 && std::abs(plate[1].grams - 133) < 1);
        CHECK(!scaleToPrice(plate, 0.5, 0)); // weniger als der feste Anteil

        const auto rows = [](std::initializer_list<std::pair<const char*, const char*>> all)
        {
            std::vector<TextBox> out;
            float y = .1f;
            for (const auto& [left, right] : all)
            {
                out.push_back({left, .1f, y, .4f, .03f});
                if (*right)
                    out.push_back({right, .7f, y, .1f, .03f});
                y += .05f;
            }
            return out;
        };
        const auto a = readMensaReceipt(rows({{"Studierendenwerk München", ""}, {"Mensa Garching", ""}, {"Pasta", "3,42 €"},
                                              {"Dessert (Glas)", "1,35 €"}, {"Summe", "4,77 €"}, {"Guthaben", "12,10 €"}}));
        CHECK(a.items.size() == 2 && a.items[0].price == 3.42 && std::abs(a.total - 4.77) < 1e-9);
        const auto b = readMensaReceipt(rows({{"Putensteak Paprika", ""}, {"0,385 kg x 9,00 EUR/kg", "3,47"},
                                              {"Reis 150 g", "1,35"}, {"Gesamt EUR", "4,82"}}));
        CHECK(b.items.size() == 2 && b.items[0].name == "Putensteak Paprika" && b.items[0].grams == 385);
        CHECK(b.items.size() == 2 && b.items[1].grams == 150 && b.items[1].name == "Reis");
        const auto c = readMensaReceipt(rows({{"Pasta", "3,42 €"}, {"Putensteak", ""}, {"0,385 kg", ""}, {"9,00 EUR/kg", "4,47 €"}}));
        CHECK(c.items.size() == 2 && c.items[0].grams == 0 && c.items[1].grams == 385 && c.items[1].price == 4.47);
        CHECK(suggestMensa("Pasta", dishes) == 0 && suggestMensa("Putenst. Paprikas.", dishes) == 1);
        CHECK(suggestMensa("Kaffee", dishes) == -1 && suggestMensa("Grill", dishes) == 1);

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

        const std::string page = "<title>High Protein Br&#xF6;tli mit Skyr  | Lidl Schweiz</title><p> PLU: 20920 </p><p> Artikelnr.: 176789 </p>"
            "<div id=\"pdp-base-price\">pro 80g | 100g = 1.11 CHF</div><p>Weizen 12%. N&auml;hr. Nährwerte ø/100g: Energie 1169 kJ/280 kcal, "
            "Fett 13,0 g, davon gesättigte Fettsäuren 1,7 g, Kohlenhydrate 12,0 g, Eiweiss 24,5 g, Salz 0,98 g.</p>";
        const auto a = parseLidlPage(page);
        CHECK(a && a->number == 176789 && a->name == "High Protein Brötli mit Skyr" && a->plu == "20920" && a->grams == 80 && a->piece());
        CHECK(a->per100 && a->per100->kcal == 280 && std::abs(a->per100->protein - 24.5) < 1e-9);
        const auto b = parseLidlPage("<title>Plätzli | Lidl</title>Artikelnr.: 5112462<div id=\"pdp-base-price\">pro 100g, ca. 200-400g</div>");
        CHECK(b && !b->per100 && b->grams == 0 && b->plu.empty() && !b->piece());
        CHECK(!parseLidlPage("<html>Wartung</html>") && !parseLidlPage(""));
        CHECK(lidlNumber(" 176789") == 176789 && lidlNumber("4011 176789") == 176789 && !lidlNumber("abc") && !lidlNumber("123") &&
              !lidlNumber("8001505005707"));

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
        std::ofstream(folder + "/essen.json")
            << R"([{"datum":"2026-12-28","mahlzeit":"Mittagessen","name":"Alt","kcal":500,"eiweiss_g":20}])";
        Store s(folder, monday);
        CHECK(s.load().empty() && s.recipes().size() == 1 && s.recipes()[0].steps.empty() && s.recipes()[0].parts[0].into == -1);
        CHECK(!fs::exists(folder + "/rezepte.json") && fs::exists(folder + "/v1/mahlzeiten.json"));
        CHECK(s.loadImage("bild-1.jpg").size() == 4 && s.loadImage("bild-2.jpg").size() == 5 && fs::exists(folder + "/bilder/bild-2.jpg"));
        const Date day = *parseDate("2026-12-28");
        CHECK(s.day(day).entries.size() == 1 && s.day(day).entries[0].minute == -1); // früher ohne Uhrzeit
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
        Store again(folder, monday); // steht auch so in der Datei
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
            {"product_name":"Ei","nutriments":{"energy-kcal_100g":156,"proteins_100g":13}}]})", "ei");
        CHECK(sorted.size() == 2 && sorted[0].name == "Ei"); // gleicher Name zuerst
        CHECK(hits.size() == 1 && hits[0].per100->kcal == 153); // ohne Werte und doppelte weg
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
        const auto first = [&](const char* name) { const auto h = searchTable(t, name); return h.empty() ? std::string() : h[0].name; };
        CHECK(first("Ei") == "Hühnerei, ganz, roh" && first("Eier") == "Hühnerei, ganz, roh" && first("kartoffeln") == "Kartoffel, geschält, roh");
        CHECK(first("Hähnchenbrust") == "Poulet, Brust, ohne Haut, roh" && first("Vollkornnudeln") == "Teigwaren ohne Ei, Vollkorn, trocken");
        CHECK(first("Süßkartoffel") == "Süsskartoffel, roh" && first("Schraube").empty() && first("").empty() && first(" ,").empty());
        CHECK(searchTable(t, "Teigwaren", 1).size() == 1 && searchTable(t, "Teigwaren").size() == 2 && searchTable(t, "Ei").size() == 1);
        const FoodTable de{{"Linse rot reif", 334, 26}, {"Kartoffeln geschält, roh gebraten", 222, 2.9}, {"Kartoffel geschält, roh", 83, 1.9},
                           {"Apfelkuchen (Quark-Öl-Teig)", 177, 3.4}, {"Rapsöl", 899, 0}, {"Gemüsemischung Kaisergemüse, roh", 37, 2},
                           {"Käse-Auflauf", 260, 15}, {"Hartkäse", 400, 28}};
        const auto top = [&](const char* name) { const auto h = searchTable(de, name); return h.empty() ? std::string() : h[0].name; };
        CHECK(top("Rote Linsen") == "Linse rot reif" && top("Kartoffeln") == "Kartoffel geschält, roh" && top("Öl") == "Rapsöl");
        CHECK(searchTable(de, "Öl").size() == 1 && top("Gemischtes Gemüse") == "Gemüsemischung Kaisergemüse, roh" && top("Käse") == "Hartkäse");
        CHECK(parseSwissTable("kaputt", "[]").empty());

        // Deutschland: Link finden, Zip in Zip auspacken, Tabelle lesen
        CHECK(blsFileUrl(R"(<a href="/x"></a><a href="&#47;assets&#47;BLS&#95;4&#95;DE&#46;zip?token=A-1&amp;b=2">)") == "https://blsdb.de/assets/BLS_4_DE.zip?token=A-1&b=2");
        CHECK(blsFileUrl(R"(<a href="https://example.org/BLS_4_DE.zip">)").empty() && blsFileUrl(R"(<a href="//x.org/BLS_4_DE.zip">)").empty());
        CHECK(blsFileName("https://blsdb.de/a/BLS_4_DE.zip?t=/x") == "BLS_4_DE.zip" && blsFileName("https://blsdb.de/..").empty());
        const auto pack = [](const std::vector<std::pair<std::string, std::string>>& files)
        {
            const auto n = [](size_t v, int bytes) { std::string s; for (int i = 0; i < bytes; ++i) s += i < 8 ? char(v >> (8 * i) & 255) : char(0); return s; };
            std::string out, list;
            for (const auto& [name, body] : files)
            {
                const std::string sizes = n(0, 4) + n(body.size(), 4) + n(body.size(), 4) + n(name.size(), 2) + n(0, 2);
                list += "PK\x01\x02" + n(0, 6) + n(0, 2) + n(0, 4) + sizes + n(0, 10) + n(out.size(), 4) + name;
                out += "PK\x03\x04" + n(0, 4) + n(0, 2) + n(0, 4) + sizes + name + body;
            }
            return out + list + "PK\x05\x06" + n(0, 6) + n(files.size(), 2) + n(list.size(), 4) + n(out.size(), 4) + n(0, 2);
        };
        const std::string strings = "<sst><si><t>Lebensmittelbezeichnung</t></si><si><t>ENERCC Energie [kcal/100g]</t></si><si><t>PROT625 Protein [g/100g]</t></si>"
                                    "<si><r><t>Käse </t></r><r><t xml:space=\"preserve\">&lt; 10 %</t></r></si><si><t>Kokosöl</t></si><si><t>TR</t></si></sst>";
        const std::string sheet = "<row r=\"1\"><c r=\"B1\" t=\"s\"><v>0</v></c><c r=\"G1\" t=\"s\"><v>1</v></c><c r=\"M1\" t=\"s\"><v>2</v></c></row>"
                                  "<row r=\"2\"><c r=\"A2\"/><c r=\"B2\" s=\"1\" t=\"s\"><v>3</v></c><c r=\"G2\"><v>64</v></c><c r=\"M2\"><v>10.25</v></c></row>"
                                  "<row r=\"3\"><c r=\"B3\" t=\"s\"><v>4</v></c><c r=\"G3\"><v>900</v></c><c r=\"M3\" t=\"s\"><v>5</v></c></row>"
                                  "<row r=\"4\"><c r=\"B4\" t=\"s\"><v>99</v></c><c r=\"G4\"/></row>";
        const auto none = [](std::string_view) { return std::string(); };
        const std::string zip = pack({{"x/Info.pdf", "?"}, {"x/BLS_Daten.xlsx", pack({{"xl/sharedStrings.xml", strings}, {"xl/worksheets/sheet1.xml", sheet}})}});
        const FoodTable bls = parseBls(zip, none);
        CHECK(bls.size() == 2 && bls[0].name == "Käse < 10 %" && bls[0].protein100 == 10.25 && bls[1].protein100 == 0 && bls[1].kcal100 == 900);
        for (size_t cut = 0; cut + 22 < zip.size(); cut += 7) // abgeschnittene Datei darf nie abstürzen
            CHECK(parseBls(zip.substr(0, cut), none).empty());
        Store original(path + "-original", monday);
        original.saveOriginal("BLS_4_DE.zip", std::string("a\0b", 3));
        std::ifstream in(original.originalPath("BLS_"), std::ios::binary);
        CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == std::string("a\0b", 3) && original.originalPath("X").empty());
    }

    // Bildersuche
    {
        const LidlIndex swiss{{1, {"Broccoli", "", "https://l/1.jpg"}}, {2, {"Pouletbrust", "", "https://l/2.jpg"}}, {3, {"Eier Freilandhaltung", "", "https://l/3.jpg"}},
                              {4, {"Broccoli ohne Bild", "", ""}}, {5, {"Bio Broccoli", "", "https://l/1.jpg"}}};
        const auto hits = lidlPictures(swiss, "Brokkoli");
        CHECK(hits.size() == 1 && hits[0].url == "https://l/1.jpg"); // gleiches Bild nur einmal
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
        for (int i = 0; i < 5; ++i)
            logLine("Zeile\n" + std::to_string(i));
        const auto lines = lastLogLines(3);
        CHECK(lines.size() == 3 && lines[2].ends_with("  Zeile 4") && lines[2].starts_with("20"));
        std::ofstream(file, std::ios::app) << std::string(1'000'000, 'x') << "\n";
        logLine("neu");
        CHECK(lastLogLines(9).size() == 1 && std::filesystem::exists(path + "-log/log-alt.txt"));
    }

    // Übungsablauf und Scans
    {
        for (const Exercise& e : exercises())
            CHECK(e.steps.size() >= 3 && e.cues.size() == 3 && e.animation == e.name);
        const std::string folder = path + "-neu";
        Store fresh(folder, monday);
        CHECK(fresh.load().empty() && fresh.save(true));
        CHECK(std::filesystem::exists(folder + "/v2/uebungsablauf.json") && std::filesystem::exists(folder + "/v2/mahlzeiten.json"));
        std::filesystem::remove(folder + "/v2/uebungsablauf.json"); // Daten von vorher
        Store before(folder, monday);
        CHECK(before.load().empty() && before.training()[5].name == "Plank" && before.training()[5].steps.size() == 3);

        ScanRecord receipt{"lidl", "", "", 2.01, "", {{"Skyr Natur", 0.99, 0, "Skyr"}, {"Bananen", 1.02}}};
        CHECK(fresh.saveScan(receipt, {{1, 2}, {3}}) && receipt.folder.starts_with("lidl/20"));
        ScanRecord second{"lidl"}; // gleiche Sekunde, eigener Ordner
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
            if (r.folder == first)
                CHECK(r.lines.size() == 2 && r.lines[1].food == "Banane" && r.images.size() == 2 && r.total == 2.01);
        CHECK(std::filesystem::file_size(folder + "/scans/" + first + "/bild-1.jpg") == 2);
        for (const char* bad : {"..", "lidl", "", "../bilder", "/tmp/x", "lidl/.."})
            fresh.removeScan({"lidl", bad});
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
    const auto adviceFor = [&](double start, double perWeek, double bellyDrop = 0, double target = 2350)
    {
        Store s(path, monday);
        s.settings.targetKcal = target;
        for (int i = 0; i <= 20; i += 2)
            s.edit(monday + days(i)).addWeighing({420, start + perWeek * i / 7});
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
        const auto merged = [](const char* file, std::optional<std::string> base, const char* mine, const char* theirs, const std::string& expected)
        {
            const auto r = mergeFile(file, base, mine, theirs);
            const bool ok = r && sameJson(*r, expected);
            if (!ok)
                std::printf("  ist: %s\n", r ? r->c_str() : "nichts");
            return ok;
        };
        const char* base = R"([{"zeitstempel":10,"name":"A","kcal":1},{"zeitstempel":20,"name":"B","kcal":2}])";
        CHECK(merged("essen.json", base, R"([{"zeitstempel":10,"name":"A","kcal":1},{"zeitstempel":20,"name":"B","kcal":2},{"zeitstempel":40,"name":"D","kcal":4}])",
                     R"([{"zeitstempel":10,"name":"A","kcal":1},{"zeitstempel":20,"name":"B","kcal":2},{"zeitstempel":30,"name":"C","kcal":3}])",
                     R"([{"zeitstempel":10,"name":"A","kcal":1},{"zeitstempel":20,"name":"B","kcal":2},{"zeitstempel":30,"name":"C","kcal":3},{"zeitstempel":40,"name":"D","kcal":4}])"));
        // Hier gelöscht, dort geändert: A weg, B neu
        CHECK(merged("essen.json", base, R"([{"zeitstempel":20,"name":"B","kcal":2}])", R"([{"zeitstempel":10,"name":"A","kcal":1},{"zeitstempel":20,"name":"B","kcal":9}])",
                     R"([{"zeitstempel":20,"name":"B","kcal":9}])"));
        // Geändert schlägt gelöscht
        CHECK(merged("essen.json", base, R"([{"zeitstempel":20,"name":"B","kcal":2}])", R"([{"zeitstempel":10,"name":"A","kcal":7},{"zeitstempel":20,"name":"B","kcal":2}])",
                     R"([{"zeitstempel":10,"name":"A","kcal":7},{"zeitstempel":20,"name":"B","kcal":2}])"));
        // Zweimal dasselbe zur selben Zeit bleibt zweimal
        CHECK(merged("essen.json", "[]", R"([{"zeitstempel":10,"name":"A"},{"zeitstempel":10,"name":"A"}])", R"([{"zeitstempel":5,"name":"X"}])",
                     R"([{"zeitstempel":5,"name":"X"},{"zeitstempel":10,"name":"A"},{"zeitstempel":10,"name":"A"}])"));
        // Verschiedene Felder desselben Lebensmittels
        CHECK(merged("lebensmittel.json", R"([{"name":"Ei","kcal":1,"plu":""}])", R"([{"name":"Ei","kcal":2,"plu":""}])", R"([{"name":"Ei","kcal":1,"plu":"7"}])",
                     R"([{"name":"Ei","kcal":2,"plu":"7"}])"));
        CHECK(merged("einstellungen.json", R"({"a":1,"k":{"x":1,"y":1}})", R"({"a":2,"k":{"x":2,"y":1}})", R"({"a":1,"k":{"x":1,"y":3}})", R"({"a":2,"k":{"x":2,"y":3}})"));
        CHECK(merged("einstellungen.json", std::nullopt, R"({"a":1})", R"({"a":5})", R"({"a":5})"));
        CHECK(merged("einstellungen.json", R"({"a":0})", R"({"a":1})", R"({"a":5})", R"({"a":1})"));
        // Sätze vom selben Training auf zwei Geräten
        CHECK(merged("training.json", R"([{"datum":"2026-12-29","uebung":"P","erledigte_saetze":[1],"gewicht_kg":0,"zeitstempel":[5]}])",
                     R"([{"datum":"2026-12-29","uebung":"P","erledigte_saetze":[1,3],"gewicht_kg":0,"zeitstempel":[5,9],"geschafft":[0,6]}])",
                     R"([{"datum":"2026-12-29","uebung":"P","erledigte_saetze":[1,2],"gewicht_kg":0,"zeitstempel":[5,7]}])",
                     R"([{"datum":"2026-12-29","uebung":"P","erledigte_saetze":[1,2,3],"gewicht_kg":0,"zeitstempel":[5,7,9],"geschafft":[0,0,6]}])"));
        // Reihenfolge der Übungen: wer sie geändert hat, gewinnt
        CHECK(merged("uebungen.json", R"([{"uuid":"1","name":"A"},{"uuid":"2","name":"B"}])", R"([{"uuid":"2","name":"B"},{"uuid":"1","name":"A"}])",
                     R"([{"uuid":"1","name":"A"},{"uuid":"2","name":"B"},{"uuid":"3","name":"C"}])",
                     R"([{"uuid":"2","name":"B"},{"uuid":"1","name":"A"},{"uuid":"3","name":"C"}])"));
        CHECK(!mergeFile("essen.json", std::nullopt, "[]", "<html>") && !mergeFile("essen.json", std::nullopt, "[]", "{}"));

        CHECK(serverAddress(" tagwerk.example.de/_/ ") == "https://tagwerk.example.de");
        CHECK(serverAddress("https://example.de/nextcloud/") == "https://example.de/nextcloud" && serverAddress("http://localhost:8080/") == "http://localhost:8080");
        CHECK(serverAddress("http://cloud.example.de").empty() && serverAddress("https://ich@boese.de").empty() && serverAddress("http://localhost.boese.de").empty());
        CHECK(urlPart("a b/ü") == "a%20b%2F%C3%BC");
    }

    // Datenversionen: umwandeln, das Original bleibt gleich
    const auto put = [](const std::string& file, const std::string& text)
    {
        std::filesystem::create_directories(std::filesystem::path(file).parent_path());
        std::ofstream(file, std::ios::binary) << text;
    };
    const auto get = [](const std::string& file)
    {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    {
        namespace fs = std::filesystem;
        CHECK(dataVersion() == 2 && versionOf("v2") == 2 && versionOf("v12") == 12);
        for (const char* no : {"", "v", "v0", "v02", "v2.neu", "vx", "bilder", "v99999999999"})
            CHECK(versionOf(no) == 0);
        const std::string folder = path + "-version";
        fs::remove_all(folder);
        const std::string foods = R"([ {"name":"Quark","kcal_je_100g":67,"eiweiss_g_je_100g":12,"gramm_je_einheit":100} ])";
        const std::string meals = R"([{"name":"Schale","zutaten":[{"lebensmittel":"Quark","gramm":200},{"lebensmittel":"Weg","gramm":1},{"zutat":"Salz"}]}])";
        const std::string sessions = R"([{"name":"Kurz","uebungen":["Plank"]}])", moves = R"([{"name":"Plank","saetze":2,"wiederholungen":"20 Sek."}])";
        const std::map<std::string, std::string> first{{"lebensmittel.json", foods}, {"mahlzeiten.json", meals}, {"sessions.json", sessions}, {"uebungen.json", moves}};
        // Ein Teil liegt nach einem Abbruch schon in v1, dazu ein halber neuer Ordner
        put(folder + "/v1/lebensmittel.json", foods);
        for (const char* name : {"mahlzeiten.json", "sessions.json", "uebungen.json"})
            put(folder + "/" + name, first.at(name));
        put(folder + "/v2.neu/lebensmittel.json", "[");
        const auto original = [&]
        {
            return std::all_of(first.begin(), first.end(), [&](const auto& f) { return get(folder + "/v1/" + f.first) == f.second && !fs::exists(folder + "/" + f.first); });
        };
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

    // Zwei Geräte und ein nachgemachter Server
    {
        using json = nlohmann::json;
        struct Doc
        {
            json content;
            int rev = 0, seq = 0;
            bool deleted = false;
            std::string image = {};
        };
        std::map<std::string, Doc> server; // nachgemachter Server
        int last = 0, puts = 0, status = 0, loaded = 0;
        std::function<void()> beforePut;
        const auto revOf = [](const Doc& d) { return std::to_string(d.rev) + "-x"; };
        const auto on = [&](const std::string& id) { return server.contains(id) && !server[id].deleted; };
        const auto place = [&](const std::string& id, const json& content) { server[id] = {content, server[id].rev + 1, ++last, false, {}}; };
        const auto drop = [&](const std::string& id) { server[id] = {{}, server[id].rev + 1, ++last, true, {}}; };
        const auto count = [&](const std::string& start) { return std::count_if(server.begin(), server.end(), [&](const auto& d) { return d.first.starts_with(start) && !d.second.deleted; }); };
        const std::string base = "https://c.de/api/tagwerk/", users = "https://c.de/api/collections/users/";
        std::string password = "geheim-geheim", token = "t1";
        const Http http = [&](const HttpRequest& r, const std::atomic<bool>&) -> HttpAnswer
        {
            if (status)
                return {status};
            if (r.url == base + "info")
                return {200, R"({"app":"tagwerk"})"};
            const json sent = json::parse(r.body, nullptr, false);
            const auto signedIn = [&] { return HttpAnswer{200, json{{"token", token}, {"record", {{"id", "k1"}}}}.dump()}; };
            if (r.url == base + "konto")
                return sent.at("code") != "code" ? HttpAnswer{403} : (password = sent.at("passwort"), HttpAnswer{200});
            if (r.url == users + "auth-with-password")
                return sent.at("identity") == "ich@c.de" && sent.at("password") == password ? signedIn() : HttpAnswer{400};
            const auto head = [&](const std::string& name)
            {
                for (const auto& [n, v] : r.headers)
                    if (n == name)
                        return v;
                return std::string();
            };
            if (head("Authorization") != token)
                return {401};
            if (r.url == users + "auth-refresh")
                return signedIn();
            if (r.url == users + "records/k1" && r.method == "PATCH")
            {
                if (sent.at("oldPassword") != password)
                    return {400};
                password = sent.at("password");
                token += "x"; // alle alten sind damit ungültig
                return {200};
            }
            if (!r.url.starts_with(base))
                return {403};
            const std::string path = r.url.substr(base.size());
            if (path.starts_with("aenderungen?seit="))
            {
                const int since = std::stoi(path.substr(17));
                std::map<int, std::string> order;
                for (const auto& [id, d] : server)
                    if (d.seq > since || since > last)
                        order[d.seq] = id;
                json out{{"bis", last}, {"weiter", false}, {"alles", since > last}, {"eintraege", json::array()}};
                for (const auto& [seq, id] : order)
                {
                    if (out["eintraege"].size() == 3) // kleine Seiten, damit auch das Blättern geprüft wird
                    {
                        out["weiter"] = true;
                        break;
                    }
                    const Doc& d = server[id];
                    json entry = d.deleted ? json::object() : d.content;
                    entry["id"] = id;
                    entry["stand"] = revOf(d);
                    entry["geloescht"] = d.deleted;
                    out["eintraege"].push_back(entry);
                    out["bis"] = seq;
                    ++loaded;
                }
                return {200, out.dump()};
            }
            if (path == "aenderungen" && r.method == "POST")
            {
                if (beforePut)
                    std::exchange(beforePut, nullptr)();
                ++puts;
                for (const json& x : sent.at("eintraege"))
                    if (const std::string id = x.at("id"); (on(id) ? revOf(server[id]) : "") != x.at("stand").get<std::string>())
                        return {409};
                json states = json::array();
                for (json x : sent.at("eintraege"))
                {
                    const std::string id = x.at("id");
                    const bool gone = x.value("geloescht", false);
                    x.erase("id");
                    x.erase("stand");
                    gone ? drop(id) : place(id, x);
                    states.push_back(revOf(server[id]));
                }
                return {200, json{{"staende", states}}.dump()};
            }
            if (!path.starts_with("bilder/"))
                return {404};
            const std::string id = "bild:" + path.substr(7, path.find('?') - 7);
            if (r.method == "GET")
                return on(id) ? HttpAnswer{200, server[id].image} : HttpAnswer{404};
            if ((on(id) ? revOf(server[id]) : "") != head("X-Stand"))
                return {409};
            ++puts;
            place(id, json::object());
            server[id].image = r.body;
            return {200, json{{"stand", revOf(server[id])}}.dump()};
        };
        const std::string one = path + "-geraet1", two = path + "-geraet2";
        std::filesystem::remove_all(one);
        std::filesystem::remove_all(two);
        Store a(one, monday), b(two, monday);
        const auto account = [](const std::string& folder)
        {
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
        const auto sync = [&](Store& s) // wie ein Neustart der App: der gemeinsame Stand kommt von der Platte
        {
            CloudSync c(s, hooks);
            const bool on = c.connected();
            c.touch();
            c.finish(20);
            if (!c.error().empty())
                std::printf("  Abgleich: %s\n", c.error().c_str());
            return on && c.error().empty();
        };
        a.addFood({"Skyr", 60, 11, 125});
        Food skyr = a.ownFoods()[0];
        skyr.image = a.saveImage({1, 2, 3}, "Skyr");
        a.addFood(skyr);
        a.edit(monday).entries.push_back({600, "Skyr", {60, 11}});
        a.setExercise("Plank", {"Plank", 5, "20 Sek."});
        CHECK(sync(a) && on("v2:essen") && count("v2:essen:") == 1 && on("bild:skyr.jpg"));
        // Ein neues Gerät mit den Startübungen übernimmt den Server, statt ihn zu überschreiben
        CHECK(sync(b) && b.day(monday).entries.size() == 1 && b.ownFoods().size() == 1 && b.loadImage("skyr.jpg").size() == 3);
        CHECK(std::any_of(b.training().begin(), b.training().end(), [](const Exercise& e) { return e.name == "Plank" && e.sets == 5; }));
        puts = 0;
        CHECK(sync(a) && sync(b) && puts == 0); // nichts Neues, nichts geschickt

        // Beide tragen gleichzeitig ein, eins löscht
        a.edit(monday).entries.push_back({700, "Ei", {80, 7}});
        b.edit(monday).entries.erase(b.edit(monday).entries.begin());
        b.edit(monday).entries.push_back({800, "Brot", {200, 8}});
        b.edit(monday).addWeighing({420, 83});
        CHECK(sync(a) && sync(b) && sync(a));
        for (const Store* s : {&a, &b})
        {
            const auto& e = s->day(monday).entries;
            CHECK(e.size() == 2 && e[0].name == "Ei" && e[1].name == "Brot" && s->day(monday).weighings.size() == 1);
        }
        // Ein anderes Gerät schreibt genau dazwischen: etwas Neues und eine Änderung am selben Eintrag
        const std::string egg = "v2:essen:" + std::to_string(stampOf(monday, 700)) + "|Ei";
        CHECK(on(egg));
        a.edit(monday).entries[0].n.protein = 8;
        a.edit(monday).entries.push_back({900, "Apfel", {50, 0}});
        beforePut = [&]
        {
            place("v2:essen:tee", {{"position", 99}, {"daten", {{"zeitstempel", stampOf(monday, 1000)}, {"name", "Tee"}, {"kcal", 1}, {"eiweiss_g", 0}}}});
            json changed = server[egg].content;
            changed["daten"]["kcal"] = 90;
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
        place("v2:essen:kaputt", {{"position", 100}, {"daten", {{"zeitstempel", 1}}}});
        CHECK(!mergeFile("x", std::nullopt, "[]", "kaputt"));
        std::printf("  (ein Fehler ist hier gewollt)\n");
        CHECK(!sync(a) && a.day(monday).entries.size() == 4 && server["v2:essen:kaputt"].content["daten"].size() == 1);
        for (auto& [id, d] : server) // fehlt dort ganz: kommt von hier wieder hoch
            if (id.starts_with("v2:essen"))
                drop(id);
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
        const auto food = [](Store& s, const std::string& name) -> const Food*
        {
            for (const Food& f : s.ownFoods())
                if (f.name == name)
                    return &f;
            return nullptr;
        };
        const auto edit = [&](Store& s, const std::string& name, const auto& change)
        {
            Food f = *food(s, name);
            change(f);
            s.addFood(f);
        };
        const auto same = [&] // beide Geräte haben am Ende genau dieselben Dateien
        {
            for (int i = 0; i < 3; ++i)
                if (!sync(a) || !sync(b))
                    return false;
            const auto x = a.texts(), y = b.texts();
            for (const auto& [name, text] : x)
                if (!y.contains(name) || !sameJson(text, y.at(name)))
                {
                    std::printf("  verschieden: %s\n", name.c_str());
                    return false;
                }
            const int before = puts;
            return sync(a) && sync(b) && puts == before; // und es ist Ruhe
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
            for (Store* s : {&a, &b})
            {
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
        CHECK(a.question()->first.starts_with("Reis") && a.question()->second.starts_with("Reis")); // nicht "Ei" und "Reis"
        edit(b, "Reis Basmati", [](Food& f) { f.plu = "77"; }); // währenddessen dort noch geändert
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
        const auto food1 = [](const std::string& name, int kcal, const std::string& plu)
        {
            return "{\"name\":\"" + name + "\",\"kcal_je_100g\":" + std::to_string(kcal) + R"(,"eiweiss_g_je_100g":1,"einheit":"g","gramm_je_einheit":100,"barcode":"","artikelnummer":"","plu":")" + plu + R"(","bild":""})";
        };
        const std::string common = "[" + food1("Butter", 700, "") + "," + food1("Quark", 60, "") + "]";
        const std::string onServer = "[" + food1("Butter", 700, "") + "," + food1("Milch", 47, "") + "," + food1("Quark", 60, "") + "]";
        place("v1:lebensmittel", json::object());
        for (int i = 0; const json& f : json::parse(onServer))
            place("v1:lebensmittel:" + f.at("name").get<std::string>(), {{"position", ++i}, {"daten", f}});
        std::map<std::string, std::string> original;
        for (const auto& [id, d] : server)
            original[id] = d.content.dump() + revOf(d);
        const auto device = [&](const std::string& folder, const std::string& local)
        {
            std::filesystem::remove_all(folder);
            account(folder);
            put(folder + "/lebensmittel.json", local);
            put(folder + "/abgleich/stand.json", R"({"dateien":{"lebensmittel.json":"\"1\""},"bilder":{}})");
            put(folder + "/abgleich/stand/lebensmittel.json", common);
        };
        const std::string three = path + "-geraet3", four = path + "-geraet4", five = path + "-geraet5";
        device(three, "[" + food1("Quark", 67, "") + "]");                                                                // Butter gelöscht
        device(four, "[" + food1("Butter", 700, "") + "," + food1("Quark", 60, "7") + "," + food1("Reis", 350, "") + "]"); // Reis neu
        std::filesystem::remove_all(five);
        account(five);
        Store c(three, monday), d(four, monday), e(five, monday);
        CHECK(c.load().empty() && d.load().empty() && e.load().empty());
        CHECK(sync(c) && sync(d) && sync(e) && sync(c) && sync(d));
        for (Store* s : {&c, &d, &e})
        {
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
            h.saveSecret = [&](const std::string& k, const std::string& v) { safe[k] = v; return true; };
            h.loadSecret = [&](const std::string& k) { return safe.contains(k) ? std::optional(safe[k]) : std::nullopt; };
            h.removeSecret = [&](const std::string& k) { safe.erase(k); };
            const std::string six = path + "-geraet6";
            std::filesystem::remove_all(six);
            Store x(six, monday);
            CloudSync c1(x, h);
            const auto wait = [&](const auto& until)
            {
                for (int i = 0; i < 1000 && !until(); ++i, std::this_thread::sleep_for(std::chrono::milliseconds(5)))
                    c1.update(true);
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
            CHECK(wait([&] { return food(x, "Hafer") != nullptr; }) && loaded == 1); // nur der eine neue Eintrag
            c1.changePassword("falsch", "noch-ein-passwort");
            CHECK(wait([&] { return !c1.loggingIn(); }) && c1.connected() && c1.error().starts_with("Das alte Passwort") && safe.begin()->second == "t1");
            c1.changePassword("ganz-neues-passwort", "noch-ein-passwort");
            CHECK(wait([&] { return !c1.loggingIn(); }) && c1.connected() && c1.error().empty() && safe.begin()->second == "t1x" && password == "noch-ein-passwort");
            c.addFood({"Dinkel", 340, 12, 50, "g"});
            std::printf("  (ein Fehler ist hier gewollt)\n");
            CHECK(!sync(c)); // die anderen Geräte müssen sich neu anmelden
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
        for (int i = 0; i < 200; ++i)
            plain += "fett ";
        const std::string raw = std::string("\x4b\x4b\x2d\x29\x51\x48\x1b\x25\x46\x89\x51\x62\x38\x13\x00", 15);
        const std::string gzip = std::string("\x1f\x8b\x08\x08\x00\x00\x00\x00\x02\xff\x6e\x61\x6d\x65\x2e\x74\x78\x74\x00\x4b\x4b\x2d\x29\x51" "\x48\x1b\x25\x46\x89\x51\x62\x38\x13\x00\xe3\xf1\x1b\x07\xe8\x03\x00\x00", 42);
        CHECK(inflateRaw(raw) == plain && unpackGzip(gzip) == plain);
        CHECK(inflateRaw(raw.substr(0, raw.size() - 4)).empty() && unpackGzip(gzip.substr(0, 12)).empty());
        CHECK(inflateRaw("").empty() && unpackGzip("kein gzip").empty());
    }

    // ---- Downloads und Barcode-Abfrage mit nachgemachtem Netzwerk
    {
        const auto wait = [](auto& job)
        {
            for (int i = 0; i < 500 && job.busy(); ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            return job.take();
        };
        std::atomic<int> cancelled = 0;
        const Http http = [&](const HttpRequest& r, const std::atomic<bool>& cancel) -> HttpAnswer
        {
            if (r.url.ends_with("/langsam"))
            {
                while (!cancel)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                ++cancelled;
                return {0, "", "", "abgebrochen"};
            }
            if (!r.follow || !r.user.empty())
                return {500};
            if (r.url.find("/product/111") != std::string::npos)
                return {200, R"({"status":1,"product":{"product_name":"Skyr","image_front_small_url":"https://images.openfoodfacts.org/s.jpg","nutriments":{"energy-kcal_100g":62,"proteins_100g":11}}})"};
            if (r.url.find("/product/222") != std::string::npos)
                return {503};
            return r.url.ends_with("/s.jpg") ? HttpAnswer{200, "bild"} : r.url.ends_with("/a") ? HttpAnswer{200, "A"} : HttpAnswer{404};
        };
        Download d;
        CHECK(!d.busy() && !d.take());
        d.start(http, "https://x.de/a");
        auto r = wait(d);
        CHECK(r && r->status == 200 && r->text == "A" && !d.take() && !d.busy());
        d.start(http, "https://x.de/langsam"); // eine neue Anfrage verdrängt die alte
        CHECK(d.busy() && !d.take());
        d.start(http, "https://x.de/a");
        r = wait(d);
        CHECK(r && r->text == "A");
        d.start(http, "https://x.de/langsam");
        d.cancel();
        CHECK(!d.busy() && !d.take());
        {
            std::vector<Download> many(5); // wie die Vorschaubilder: Schließen wartet nicht
            for (Download& x : many)
                x.start(http, "https://x.de/langsam");
            many.erase(many.begin());
            CHECK(many[0].busy());
        }
        finishDownloads();
        CHECK(cancelled == 7);
        d.start({}, "https://x.de/a"); // System ohne Netzwerk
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

    // ---- Plattform: Ersatz für alles, was ein System nicht hat
    {
        struct Half : Platform
        {
            int width = 0;
            std::uint8_t first = 0;
            std::vector<std::uint8_t> encodeJpeg(const Frame& f, int) override
            {
                width = f.width;
                first = f.bgra[0];
                return {1};
            }
        };
        const auto half = std::make_shared<Half>();
        CHECK(!half->http() && !half->camera()->available() && half->camera()->devices().empty() && !half->playSound(Sound::Go));
        CHECK(half->decodeImage({1, 2}, 10).width == 0 && !half->saveSecret("a", "b") && !cloudHooks(half, "Test").http);
        Frame f{4, 2, std::vector<std::uint8_t>(32)};
        f.bgra[4] = 7; // zweites Bild der ersten Zeile: linker Rand des Quadrats
        CHECK(half->encodeSquare(f).size() == 1 && half->width == 2 && half->first == 7);
        CHECK(half->encodeFrame(f).size() == 1 && half->width == 4);
        f.bgra.resize(10);
        CHECK(half->encodeSquare(f).empty() && half->encodeFrame(f).empty() && half->encodeSquare({}).empty());
    }

    std::filesystem::remove_all(dir);
    std::printf(failures ? "%d Fehler\n" : "Alle Tests bestanden\n", failures);
    return failures != 0;
}
