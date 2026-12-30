#pragma once

#include "core.h"

#include <set>

namespace tagwerk
{
    // Knoten im Ablaufdiagramm: eine Zutat oder ein Arbeitsschritt
    struct FlowNode
    {
        std::string text;
        std::string amount; // nur bei Zutaten
        bool step = false;
        int minutes = 0;              // nur bei Schritten
        std::vector<int> inputs = {}; // bilden zusammen einen Baum, das hält das Diagramm kreuzungsfrei
        std::vector<int> shared = {}; // Zutaten, die schon in einem anderen Strang stehen (z. B. zweiter halber EL Öl)
        int start = 0;                // Minute, in der man anfängt, damit alles gleichzeitig fertig wird
        bool ingredient() const { return !step; }
    };

    struct Flow
    {
        std::vector<FlowNode> nodes; // Eingänge stehen immer vor ihrem Schritt, zuletzt der fertige Teller
        int minutes = 0;
    };

    // Knoten abhaken: alles, was davor kommt, ist dann auch erledigt. Nochmal: auch alles danach ist wieder offen.
    void toggleDone(const Flow& flow, std::set<int>& done, int node);

    // Mahlzeit als Eintrag, mit allen Zutaten für so viele Portionen
    Entry entryOf(const RecipeData& recipe, const std::vector<Food>& foods, double portions);
    Entry entryOf(const Food& food, double grams);
    // Ältere Einträge kennen ihre Zutaten nicht. Passt eine Mahlzeit nach Name und Kalorien, kommen sie von dort.
    void fillParts(Entry& entry, const std::vector<RecipeData>& recipes, const std::vector<Food>& foods);

    struct RecipeFilter
    {
        enum class Sort
        {
            Name,
            Kcal,    // wenig zuerst
            Protein, // viel zuerst
            Minutes  // schnell zuerst
        };
        std::string text;               // Name, Zutat, Artikelnummer oder PLU, alle Wörter müssen passen
        std::vector<std::string> foods; // müssen alle drin sein
        double maxKcal = 0, minProtein = 0; // je Portion, 0: egal
        int maxMinutes = 0;
        Sort sort = Sort::Name;
        bool narrowed() const { return !foods.empty() || maxKcal > 0 || minProtein > 0 || maxMinutes > 0; }
    };
    std::vector<RecipeData> findRecipes(const std::vector<RecipeData>& recipes, const std::vector<Food>& foods,
                                        const RecipeFilter& filter);

    // Name aus den wichtigsten Zutaten, z. B. "Vollkornnudeln, Rote Linsen und Passierte Tomaten". Leer ohne Zutaten.
    std::string nameFromParts(const RecipeData& recipe, const std::vector<Food>& foods);

    Flow flowOf(const RecipeData& recipe, const std::vector<Food>& foods);
}
