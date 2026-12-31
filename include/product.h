#pragma once

#include "core.h"

// Produkte von Open Food Facts. Ohne Netz, damit es testbar bleibt.
namespace tagwerk {
	struct Product {
		std::string name;
		std::optional<Nutrition> per100;
		double portion = 100;
		std::string imageUrl;
	};
	// Antwort von Open Food Facts; leer, wenn das Produkt dort fehlt
	std::optional<Product> parseProduct(const std::string& body);
	// Suche nach dem Namen. Nur Treffer mit Nährwerten; ob es dasselbe Produkt ist, muss ein Mensch entscheiden.
	std::string productSearchUrl(const std::string& name);
	std::string productUrl(const std::string& barcode);
	std::vector<Product> parseProductSearch(const std::string& body, const std::string& name = {});
	bool plausible(Nutrition n);
}  // namespace tagwerk
