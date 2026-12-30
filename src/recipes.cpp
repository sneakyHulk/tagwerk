#include "recipes.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <sstream>
#include <stdexcept>

namespace tagwerk
{
    namespace
    {
        std::string lower(std::string s)
        {
            for (char& c : s)
                if (c >= 'A' && c <= 'Z')
                    c += 'a' - 'A';
            return s;
        }

        // "Milbona SKYR NATUR" -> "Skyr", "REWE Beste Wahl Kidney Bohnen in Chilisauce" -> "Kidney Bohnen"
        std::string plainName(const std::string& name)
        {
            static const std::vector<std::string> brands{
                "rewe beste wahl", "rewe bio", "rewe", "ja!", "golden sun", "rigoni di asiago", "maribel bio", "maribel", "milbona",
                "nautica", "bürger", "crownfield", "bertolli", "oryza", "barilla", "combino", "baresa", "freshona", "dulano",
                "vemondo", "kania", "gut bio", "gutbio", "edeka", "k-classic", "block house", "bad reichenhaller"};
            std::string rest = name;
            for (const std::string& b : brands)
                if (lower(rest).starts_with(b + " "))
                {
                    rest.erase(0, b.size() + 1);
                    break;
                }
            std::string out;
            std::istringstream words(rest);
            for (std::string w; words >> w;)
            {
                const std::string key = lower(w);
                if (!out.empty() && (key == "im" || key == "in" || key == "aus" || key == "mit" || w[0] == '('))
                    break;
                if (key == "natur" || key == "original" || key == "neutral")
                    continue;
                if (w.size() > 2 && std::all_of(w.begin(), w.end(), [](char c) { return c >= 'A' && c <= 'Z'; }))
                    w = w[0] + key.substr(1);
                out += (out.empty() ? "" : " ") + w;
            }
            return out.empty() ? name : out;
        }
    }

    std::vector<RecipeData> findRecipes(const std::vector<RecipeData>& recipes, const std::vector<Food>& foods,
                                        const RecipeFilter& filter)
    {
        struct Hit
        {
            const RecipeData* recipe;
            Nutrition n;
            int minutes;
            bool complete;
        };
        std::vector<Hit> hits;
        for (const RecipeData& r : recipes)
        {
            std::string text = r.name + " " + r.note;
            for (const RecipePart& p : r.parts)
            {
                text += " " + p.name;
                for (const Food& f : foods)
                    if (p.food && f.name == p.name)
                        text += " " + f.article + " " + f.plu;
            }
            // Kurze Wörter nur am Anfang oder Ende eines Worts: "ei" meint nicht Reichenhaller, "öl" aber Olivenöl
            const auto contains = [&](const std::string& word)
            {
                if (std::count_if(word.begin(), word.end(), [](char c) { return (c & 0xC0) != 0x80; }) > 2)
                    return matchesSearch(text, word);
                std::string spaced = text;
                std::replace(spaced.begin(), spaced.end(), '-', ' ');
                std::istringstream words(spaced);
                for (std::string w; words >> w;)
                    if (w.size() >= word.size() && (matchesSearch(w.substr(0, word.size()), word) ||
                                                    matchesSearch(w.substr(w.size() - word.size()), word)))
                        return true;
                return false;
            };
            std::istringstream query(filter.text);
            bool fits = true;
            for (std::string word; fits && query >> word;)
                fits = contains(word);
            for (const std::string& food : filter.foods)
                fits = fits && std::any_of(r.parts.begin(), r.parts.end(), [&](const RecipePart& p) { return p.food && p.name == food; });
            std::vector<std::string> missing;
            Hit h{&r, nutritionOf(r, foods, &missing), r.steps.empty() ? 0 : flowOf(r, foods).minutes, true};
            h.complete = missing.empty();
            h.n = {h.n.kcal / r.portions, h.n.protein / r.portions};
            // Fehlen Lebensmittel, sind die Werte zu klein und taugen nicht zum Filtern
            if ((filter.maxKcal > 0 && (!h.complete || h.n.kcal > filter.maxKcal)) ||
                (filter.minProtein > 0 && (!h.complete || h.n.protein < filter.minProtein)) ||
                (filter.maxMinutes > 0 && h.minutes > filter.maxMinutes))
                fits = false;
            if (fits)
                hits.push_back(h);
        }
        using Sort = RecipeFilter::Sort;
        if (filter.sort != Sort::Name) // nach Namen sind sie schon sortiert
            std::stable_sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b)
            {
                if (filter.sort == Sort::Minutes)
                    return a.minutes < b.minutes;
                if (a.complete != b.complete)
                    return a.complete;
                return filter.sort == Sort::Kcal ? a.n.kcal < b.n.kcal : a.n.protein > b.n.protein;
            });
        std::vector<RecipeData> out;
        for (const Hit& h : hits)
            out.push_back(*h.recipe);
        return out;
    }

    Entry entryOf(const RecipeData& recipe, const std::vector<Food>& foods, double portions)
    {
        Entry e{-1, recipe.name, {}, portions};
        for (const RecipePart& p : recipe.parts)
            for (const Food& f : foods)
                if (p.food && f.name == p.name)
                {
                    e.parts.push_back({f.name, p.grams * portions / recipe.portions, f.kcal100, f.protein100});
                    break;
                }
        e.sum();
        return e;
    }

    Entry entryOf(const Food& food, double grams)
    {
        Entry e{-1, amountText(food, grams) + " " + food.name, {}, 1, {{food.name, grams, food.kcal100, food.protein100}}};
        e.sum();
        return e;
    }

    void fillParts(Entry& entry, const std::vector<RecipeData>& recipes, const std::vector<Food>& foods)
    {
        if (!entry.parts.empty())
            return;
        for (const RecipeData& r : recipes)
        {
            const Nutrition all = nutritionOf(r, foods);
            if (!entry.name.ends_with(r.name) || all.kcal <= 0)
                continue;
            const double portions = std::round(entry.n.kcal / all.kcal * r.portions * 100) / 100;
            Entry e = entryOf(r, foods, portions);
            if (portions <= 0 || std::abs(e.n.kcal - entry.n.kcal) > 1 || std::abs(e.n.protein - entry.n.protein) > 1 ||
                (entry.name != r.name && !entry.name.ends_with(" × " + r.name)))
                continue;
            e.minute = entry.minute;
            entry = std::move(e);
            return;
        }
    }

    void toggleDone(const Flow& flow, std::set<int>& done, int node)
    {
        const auto& nodes = flow.nodes;
        if (node < 0 || node >= int(nodes.size()))
            return;
        const bool check = !done.contains(node);
        std::set<int> seen;
        const std::function<void(int)> visit = [&](int at)
        {
            if (!seen.insert(at).second)
                return;
            if (check)
                done.insert(at);
            else
                done.erase(at);
            if (check)
                for (const auto* before : {&nodes[size_t(at)].inputs, &nodes[size_t(at)].shared})
                    for (const int in : *before)
                        visit(in);
            else
                for (size_t i = 0; i < nodes.size(); ++i)
                    for (const auto* before : {&nodes[i].inputs, &nodes[i].shared})
                        if (std::find(before->begin(), before->end(), at) != before->end())
                            visit(int(i));
        };
        visit(node);
    }

    std::string nameFromParts(const RecipeData& recipe, const std::vector<Food>& foods)
    {
        std::vector<std::pair<double, std::string>> parts; // Kalorien, Name
        for (const bool all : {false, true}) // erst ohne Öl, Salz und andere kleine Mengen
        {
            for (const RecipePart& p : recipe.parts)
            {
                if (p.name.empty() || (!all && (!p.food || p.grams < 20)))
                    continue;
                const auto food = std::find_if(foods.begin(), foods.end(), [&](const Food& f) { return f.name == p.name; });
                const std::string name = p.food ? plainName(p.name) : p.name;
                if (std::none_of(parts.begin(), parts.end(), [&](const auto& o) { return o.second == name; }))
                    parts.push_back({p.food && food != foods.end() ? food->forGrams(p.grams).kcal : 0, name});
            }
            if (!parts.empty())
                break;
        }
        std::stable_sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        if (parts.size() > 3)
            parts.resize(3);
        std::string out;
        for (size_t i = 0; i < parts.size(); ++i)
            out += (i == 0 ? "" : i + 1 == parts.size() ? " und " : ", ") + parts[i].second;
        return out;
    }

    Flow flowOf(const RecipeData& recipe, const std::vector<Food>& foods)
    {
        Flow flow;
        auto& n = flow.nodes;
        std::vector<int> partNode(recipe.parts.size(), -1), stepNode(recipe.steps.size(), -1);
        // Erst alles, was in den Schritt hineinkommt, dann der Schritt selbst. -1 ist der Teller.
        const std::function<int(int)> build = [&](int step)
        {
            // Endzustand: Hier kommt alles zusammen, was keinen weiteren Schritt hat, ob Schritt oder Lebensmittel.
            FlowNode node{"Fertig: " + recipe.name, "", true, 0};
            if (step >= 0)
            {
                const RecipeStep& s = recipe.steps[size_t(step)];
                node.text = s.text.empty() ? "Schritt " + std::to_string(step + 1) : s.text;
                node.minutes = s.minutes;
            }
            for (size_t i = 0; i < recipe.steps.size(); ++i)
                if (recipe.steps[i].into == step && int(i) != step)
                    node.inputs.push_back(build(int(i)));
            for (size_t i = 0; i < recipe.parts.size(); ++i)
            {
                const RecipePart& p = recipe.parts[i];
                if (p.into != step)
                    continue;
                const auto food = std::find_if(foods.begin(), foods.end(),
                                               [&](const Food& f) { return p.food && f.name == p.name; });
                n.push_back({p.name, !p.food               ? p.amount
                                     : food == foods.end() ? number(p.grams) + " g"
                                                           : amountText(*food, p.grams)});
                partNode[i] = int(n.size()) - 1;
                node.inputs.push_back(partNode[i]);
            }
            n.push_back(std::move(node));
            if (step >= 0)
                stepNode[size_t(step)] = int(n.size()) - 1;
            return int(n.size()) - 1;
        };
        build(-1);
        for (size_t i = 0; i < recipe.parts.size(); ++i)
            if (const int also = recipe.parts[i].also; also >= 0 && partNode[i] >= 0)
                n[size_t(stepNode[size_t(also)])].shared.push_back(partNode[i]);

        std::vector<int> end(n.size(), 0);
        for (size_t i = 0; i < n.size(); ++i)
        {
            int ready = 0;
            for (const int in : n[i].inputs)
                ready = std::max(ready, end[size_t(in)]);
            end[i] = ready + n[i].minutes;
        }
        flow.minutes = end.back();
        // Vom fertigen Teller zurückrechnen: so spät wie möglich anfangen, dann wird nichts kalt.
        n.back().start = flow.minutes - n.back().minutes;
        for (size_t i = n.size(); i-- > 0;)
            for (const int in : n[i].inputs)
                n[size_t(in)].start = n[i].start - n[size_t(in)].minutes;
        return flow;
    }

    namespace
    {
        struct Dish
        {
            std::string name;
            std::vector<std::pair<std::string, double>> parts; // Lebensmittel, Gramm
            std::string hint;
        };

        // Schreibt ein Rezept von den Zutaten her auf. Zutaten sind Nummern ab 1000, Schritte ab 0.
        class Builder
        {
        public:
            explicit Builder(const Dish& dish) : m_dish(dish)
            {
                m_recipe.name = dish.name;
                m_recipe.note = dish.hint;
            }
            int food(const std::string& name)
            {
                for (const auto& [food, grams] : m_dish.parts)
                    if (food == name)
                        return part({name, grams});
                throw std::logic_error(m_dish.name + " enthält nicht: " + name);
            }
            int extra(const std::string& name, const std::string& amount = "etwas")
            {
                return part({name, 0, amount, false});
            }
            int step(const std::string& text, int minutes, const std::vector<int>& inputs, const std::vector<int>& shared = {})
            {
                m_recipe.steps.push_back({text, minutes});
                const int index = int(m_recipe.steps.size()) - 1;
                for (const int in : inputs)
                    (in >= kPart ? m_recipe.parts[size_t(in - kPart)].into : m_recipe.steps[size_t(in)].into) = index;
                for (const int in : shared)
                    m_recipe.parts[size_t(in - kPart)].also = index;
                return index;
            }
            RecipeData finish(const std::vector<int>&) { return m_recipe; } // ohne Ziel: auf den Teller

            // Beilagensalat; teilt sich das Öl mit der Pfanne, wenn es dort schon steht.
            int salad(const std::string& sour, int sharedOil = -1)
            {
                std::vector<int> dressing;
                if (sharedOil < 0)
                    dressing.push_back(food("Öl"));
                dressing.push_back(extra(sour, sour == "Zitrone" ? "1 EL Saft" : "1 EL"));
                dressing.push_back(extra("Pfeffer"));
                const int mixed = step(sharedOil < 0 ? "Dressing rühren" : "Dressing mit ½ EL Öl rühren", 2, dressing,
                                       sharedOil < 0 ? std::vector<int>{} : std::vector{sharedOil});
                const int washed = step("Salat waschen, zupfen", 3, {food("Salat")});
                return step("Salat mischen", 1, {mixed, washed});
            }

        private:
            static constexpr int kPart = 1000;
            int part(RecipePart p)
            {
                m_recipe.parts.push_back(std::move(p));
                return kPart + int(m_recipe.parts.size()) - 1;
            }
            const Dish& m_dish;
            RecipeData m_recipe;
        };

        constexpr const char* kBread = "Vollkornbrot";

        RecipeData turkeyBread(Builder& b)
        {
            const int boiled = b.step("Eier kochen", 9, {b.food("Ei")});
            const int peeled = b.step("Abschrecken, schälen, schneiden", 3, {boiled});
            const int toast = b.step("Brot toasten", 3, {b.food("Vollkornbrot")});
            const int turkey = b.food("Putenaufschnitt");
            const int salt = b.extra("Salz");
            const int topped = b.step("Brote belegen und salzen", 2, {peeled, toast, turkey, salt});
            return b.finish({topped, b.salad("Zitrone")});
        }

        RecipeData salmonBread(Builder& b)
        {
            const int toast = b.step("Brot toasten", 3, {b.food("Vollkornbrot")});
            const int salmon = b.food("Räucherlachs");
            const int topped = b.step("Brot mit Lachs belegen", 1, {toast, salmon});
            const int eggs = b.food("Ei"), chives = b.extra("Schnittlauch"), salt = b.extra("Salz");
            const int whisked = b.step("Eier verquirlen", 2, {eggs, chives, salt});
            const int oil = b.food("Öl");
            const int scrambled = b.step("In der Pfanne mit ½ EL Öl zu Rührei braten", 4, {whisked, oil});
            return b.finish({topped, scrambled, b.salad("Zitrone", oil)});
        }

        RecipeData maultaschen(Builder& b)
        {
            const int salmon = b.food("Räucherlachs");
            const int eggs = b.food("Ei"), salt = b.extra("Salz");
            const int whisked = b.step("Eier verquirlen", 1, {eggs, salt});
            const int cut = b.step("In Streifen schneiden", 2, {b.food("Gemüsemaultaschen")});
            const int oil = b.food("Öl");
            const int fried = b.step("In der Pfanne mit ½ EL Öl anbraten", 6, {cut, oil});
            const int set = b.step("Ei darübergeben und stocken lassen", 3, {whisked, fried});
            return b.finish({salmon, set, b.salad("Essig", oil)});
        }

        RecipeData chickenPotatoes(Builder& b)
        {
            const int meat = b.food("Hähnchenbrust (roh)"), curry = b.extra("Currypulver");
            const int seasoned = b.step("Hähnchen würzen", 2, {meat, curry});
            const int cut = b.step("Waschen, in Spalten schneiden", 5, {b.food("Kartoffeln")});
            const int paprika = b.extra("Paprikapulver"), salt = b.extra("Salz"), oil = b.food("Öl");
            const int mixed = b.step("Spalten mit Gewürzen und ½ EL Öl mischen", 1, {cut, paprika, salt, oil});
            const int first = b.step("Heißluftfritteuse 180 °C: Kartoffeln vorgaren", 8, {mixed});
            const int done = b.step("Hähnchen dazulegen, zusammen garen, bis es innen 75 °C hat", 17, {seasoned, first});
            return b.finish({done, b.salad("Essig", oil)});
        }

        RecipeData salmonPotatoes(Builder& b)
        {
            const int cut = b.step("Waschen, vierteln", 4, {b.food("Kartoffeln")});
            const int salt = b.extra("Salz");
            const int potatoes = b.step("In Salzwasser kochen", 18, {cut, salt});
            const int florets = b.step("In Röschen schneiden", 3, {b.food("Brokkoli")});
            const int broccoli = b.step("Mit wenig Wasser zugedeckt dünsten", 6, {florets});
            const int fish = b.food("Lachsfilet"), pepper = b.extra("Pfeffer"), dill = b.extra("Dill");
            const int seasoned = b.step("Lachs würzen", 1, {fish, pepper, dill});
            const int salmon = b.step("Heißluftfritteuse 180 °C", 10, {seasoned});
            const int oil = b.food("Öl"), lemon = b.extra("Zitrone", "½");
            const int sauce = b.step("Verrühren, darüberträufeln", 1, {oil, lemon});
            return b.finish({potatoes, broccoli, salmon, sauce});
        }

        RecipeData ricePan(Builder& b)
        {
            const int washed = b.step("Reis waschen", 1, {b.food("Reis (trocken)")});
            const int salt = b.extra("Salz");
            const int rice = b.step("Mit doppelt so viel Wasser zugedeckt kochen", 15, {washed, salt});
            const int strips = b.step("In Streifen schneiden", 3, {b.food("Hähnchenbrust (roh)")});
            const int oil = b.food("Öl"), curry = b.extra("Currypulver");
            const int fried = b.step("In der Pfanne anbraten", 6, {strips, oil, curry});
            const int vegetables =
                b.step("Klein schneiden", 5, {b.food("Gemischtes Gemüse")});
            const int soy = b.extra("Sojasauce", "1 EL");
            const int pan = b.step("Gemüse dazu, braten, bis das Hähnchen durch ist", 6, {fried, vegetables, soy});
            return b.finish({rice, pan});
        }

        RecipeData jacketPotatoes(Builder& b)
        {
            const int washed = b.step("Waschen", 2, {b.food("Kartoffeln")});
            const int salt = b.extra("Salz");
            const int boiled = b.step("Mit Schale in Salzwasser kochen", 22, {washed, salt});
            const int peeled = b.step("Pellen", 3, {boiled});
            const int skyr = b.food("Skyr"), chives = b.extra("Schnittlauch"), lemon = b.extra("Zitrone", "½");
            const int dip = b.step("Dip verrühren", 2, {skyr, chives, lemon});
            const int whisked = b.step("Eier verquirlen", 1, {b.food("Ei")});
            const int oil = b.food("Öl");
            const int eggs = b.step("Mit ½ EL Öl zu Rührei braten", 4, {whisked, oil});
            return b.finish({peeled, dip, eggs, b.salad("Essig", oil)});
        }

        RecipeData lentilBolognese(Builder& b)
        {
            const int noodles = b.food("Vollkornnudeln (trocken)"), salt = b.extra("Salz");
            const int boiled = b.step("In Salzwasser kochen", 10, {noodles, salt});
            const int lentils = b.food("Rote Linsen (trocken)");
            const int tomatoes = b.food("Passierte Tomaten"), oregano = b.extra("Oregano", "1 TL");
            const int onion = b.extra("Zwiebel", "1"), garlic = b.extra("Knoblauch", "1 Zehe");
            const int diced = b.step("Schälen, würfeln", 4, {onion, garlic});
            const int oil = b.food("Öl");
            const int sweated = b.step("Mit ½ EL Öl anschwitzen", 3, {diced, oil});
            const int sauce =
                b.step("Mit 100 ml Wasser köcheln, bis die Linsen weich sind", 14, {lentils, tomatoes, oregano, sweated});
            const int mixed = b.step("Nudeln abgießen, mischen", 1, {boiled, sauce});
            return b.finish({mixed, b.salad("Zitrone", oil)});
        }

        RecipeData wraps(Builder& b)
        {
            const int strips = b.step("In Streifen schneiden", 3, {b.food("Hähnchenbrust (roh)")});
            const int paprika = b.extra("Paprikapulver"), oil = b.food("Öl");
            const int fried = b.step("In der Pfanne braten, bis es innen durch ist", 8, {strips, paprika, oil});
            const int skyr = b.food("Skyr"), garlic = b.extra("Knoblauch", "½ Zehe"), salt = b.extra("Salz");
            const int sauce = b.step("Sauce verrühren", 2, {skyr, garlic, salt});
            const int washed = b.step("Waschen, zupfen", 3, {b.food("Salat")});
            const int warm = b.step("Kurz erwärmen", 1, {b.food("Wrap")});
            return b.finish({b.step("Wraps füllen und einrollen", 3, {fried, sauce, washed, warm})});
        }

        RecipeData tunaSalad(Builder& b)
        {
            const int toast = b.step("Brot toasten", 3, {b.food("Vollkornbrot")});
            const int tuna = b.step("Abtropfen", 1, {b.food("Thunfisch (eigener Saft)")});
            const int beans = b.step("Abspülen", 1, {b.food("Kidneybohnen (Dose)")});
            const int onion = b.step("In Ringe schneiden", 2, {b.extra("Zwiebel", "½")});
            const int washed = b.step("Waschen, zupfen", 3, {b.food("Salat")});
            const int oil = b.food("Öl"), lemon = b.extra("Zitrone", "½"), salt = b.extra("Salz"),
                      pepper = b.extra("Pfeffer");
            const int dressing = b.step("Dressing rühren", 2, {oil, lemon, salt, pepper});
            return b.finish({toast, b.step("Alles mischen", 2, {tuna, beans, onion, washed, dressing})});
        }
    }

    std::vector<RecipeData> starterRecipes()
    {
        static const std::pair<Dish, RecipeData (*)(Builder&)> all[]{
            {{"Brot mit Eiern und Pute",
             {{kBread, 150}, {"Ei", 165}, {"Putenaufschnitt", 80}, {"Salat", 150}, {"Öl", 10}},
             "Eier kochen oder braten, Salat dazu"}, turkeyBread},
            {{"Brot mit Eiern und Räucherlachs",
             {{kBread, 150}, {"Ei", 165}, {"Räucherlachs", 80}, {"Salat", 150}, {"Öl", 10}},
             "Rührei passt gut zum Lachs"}, salmonBread},
            {{"Maultaschen mit Ei und Räucherlachs",
             {{"Gemüsemaultaschen", 250}, {"Ei", 110}, {"Räucherlachs", 80}, {"Salat", 150}, {"Öl", 10}},
             "Maultaschen in Streifen anbraten, Ei darüber"}, maultaschen},
            {{"Hähnchen mit Kartoffelspalten",
             {{"Hähnchenbrust (roh)", 200}, {"Kartoffeln", 400}, {"Salat", 150}, {"Öl", 10}},
             "Heißluftfritteuse: 180 °C, Hähnchen ganz durchgaren"}, chickenPotatoes},
            {{"Lachs mit Kartoffeln und Brokkoli",
             {{"Lachsfilet", 150}, {"Kartoffeln", 300}, {"Brokkoli", 250}, {"Öl", 10}},
             "Lachs in der Heißluftfritteuse: 180 °C, ca. 10 Min."}, salmonPotatoes},
            {{"Hähnchen-Reis-Pfanne",
             {{"Hähnchenbrust (roh)", 180}, {"Reis (trocken)", 80}, {"Gemischtes Gemüse", 250}, {"Öl", 10}},
             "Alles in einer Pfanne, mit Paprikapulver oder Curry"}, ricePan},
            {{"Pellkartoffeln mit Rührei und Skyr-Dip",
             {{"Kartoffeln", 350}, {"Ei", 165}, {"Skyr", 150}, {"Salat", 150}, {"Öl", 10}},
             "Skyr mit Kräutern, Salz und Zitrone verrühren"}, jacketPotatoes},
            {{"Nudeln mit Linsen-Bolognese",
             {{"Vollkornnudeln (trocken)", 80},
              {"Rote Linsen (trocken)", 60},
              {"Passierte Tomaten", 250},
              {"Salat", 150},
              {"Öl", 10}},
             "Linsen ca. 12 Min. in den Tomaten köcheln"}, lentilBolognese},
            {{"Hähnchen-Wraps mit Skyr-Sauce",
             {{"Wrap", 120}, {"Hähnchenbrust (roh)", 180}, {"Salat", 150}, {"Skyr", 50}, {"Öl", 10}},
             "Hähnchen in Streifen braten, Skyr mit Knoblauch"}, wraps},
            {{"Thunfisch-Bohnen-Salat mit Brot",
             {{"Thunfisch (eigener Saft)", 130}, {"Kidneybohnen (Dose)", 200}, {"Salat", 150}, {kBread, 100}, {"Öl", 10}},
             "Ohne Kochen, in 5 Minuten fertig"}, tunaSalad},
        };
        std::vector<RecipeData> out;
        for (const auto& [dish, make] : all)
        {
            Builder builder(dish);
            out.push_back(make(builder));
        }
        return out;
    }
}
