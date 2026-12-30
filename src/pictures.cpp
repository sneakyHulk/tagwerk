#include "pictures.h"
#include "nutrition.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <format>

using nlohmann::json;

namespace tagwerk
{
    namespace
    {
        constexpr size_t kMost = 8; // je Anbieter

        std::string text(const json& o, const char* key)
        {
            return o.is_object() && o.contains(key) && o[key].is_string() ? o[key].get<std::string>() : std::string();
        }

        void add(std::vector<PictureHit>& out, PictureSource from, std::string name, const std::string& url)
        {
            if (!url.empty() && out.size() < kMost &&
                std::none_of(out.begin(), out.end(), [&](const PictureHit& h) { return h.url == url; }))
                out.push_back({std::move(name), url, from});
        }

        std::vector<PictureHit> best(const std::vector<PictureHit>& all, const std::string& name)
        {
            std::vector<std::string> names;
            for (const PictureHit& h : all)
                names.push_back(h.name);
            std::vector<PictureHit> out;
            for (const size_t i : rankNames(names, name, kMost * 2))
                add(out, all[i].from, all[i].name, all[i].url);
            return out;
        }
    }

    std::vector<PictureHit> lidlPictures(const LidlIndex& index, const std::string& name)
    {
        std::vector<PictureHit> all;
        for (const auto& [number, entry] : index)
            if (entry.image.starts_with("https://"))
                all.push_back({entry.name, entry.image, PictureSource::LidlSwiss});
        return best(all, name);
    }

    std::vector<PictureHit> lidlPictures(const GermanIndex& index, const std::string& name)
    {
        std::vector<PictureHit> all;
        for (const GermanArticle& a : index.articles)
            if (a.image.starts_with("https://"))
                all.push_back({a.name, a.image, PictureSource::LidlGermany});
        return best(all, name);
    }

    bool isPlaceholder(const std::vector<std::uint8_t>& bytes)
    {
        if (bytes.size() != 18652)
            return false;
        std::uint64_t hash = 0xcbf29ce484222325; // FNV-1a
        for (const std::uint8_t b : bytes)
            hash = (hash ^ b) * 0x100000001b3;
        return hash == 0x3ae492a29b75f77a;
    }

    std::string pictureSearchUrl(PictureSource source, const std::string& name)
    {
        std::string query;
        for (const char c : name)
        {
            const auto byte = static_cast<unsigned char>(c);
            query += byte >= 128 ? std::format("%{:02X}", byte) : std::isalnum(byte) ? std::string(1, c) : "%20";
        }
        switch (source)
        {
        case PictureSource::OpenFoodFacts:
            return "https://search.openfoodfacts.org/search?page_size=40&langs=de&fields=product_name,product_name_de,brands,"
                   "image_front_url&q=" + query;
        case PictureSource::Wikipedia:
            return "https://de.wikipedia.org/w/api.php?action=query&format=json&generator=search&gsrlimit=8&prop=pageimages"
                   "&piprop=thumbnail&pithumbsize=400&gsrsearch=" + query;
        case PictureSource::Openverse:
            return "https://api.openverse.org/v1/images/?page_size=8&q=" + query;
        default:
            return {};
        }
    }

    std::vector<PictureHit> parsePictures(PictureSource source, const std::string& body)
    {
        std::vector<PictureHit> out;
        const json root = json::parse(body, nullptr, false);
        if (!root.is_object())
            return out;
        if (source == PictureSource::OpenFoodFacts && root.contains("hits") && root["hits"].is_array())
            for (const json& hit : root["hits"])
            {
                std::string name = text(hit, "product_name_de");
                if (name.empty())
                    name = text(hit, "product_name");
                std::string brand;
                if (hit.is_object() && hit.contains("brands") && hit["brands"].is_array() && !hit["brands"].empty() &&
                    hit["brands"][0].is_string())
                    brand = hit["brands"][0].get<std::string>();
                if (brand.starts_with("xx:"))
                    brand = brand.substr(3);
                if (!brand.empty() && foldText(name).find(foldText(brand)) == std::string::npos)
                    name += (name.empty() ? "" : ", ") + brand;
                if (const std::string url = text(hit, "image_front_url"); url.starts_with("https://images.openfoodfacts.org/"))
                    add(out, source, name, url);
            }
        if (source == PictureSource::Wikipedia && root.contains("query") && root["query"].is_object() &&
            root["query"].contains("pages") && root["query"]["pages"].is_object())
        {
            std::vector<std::pair<int, const json*>> pages; // Reihenfolge der Suche steht in "index"
            for (const auto& [id, page] : root["query"]["pages"].items())
                if (page.is_object() && page.contains("index") && page["index"].is_number_integer() && page.contains("thumbnail"))
                    pages.emplace_back(page["index"].get<int>(), &page);
            std::sort(pages.begin(), pages.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (const auto& [index, page] : pages)
                if (const std::string url = text((*page)["thumbnail"], "source");
                    url.starts_with("https://upload.wikimedia.org/") || url.starts_with("https://thumb.wikimedia.org/"))
                    add(out, source, text(*page, "title"), url);
        }
        if (source == PictureSource::Openverse && root.contains("results") && root["results"].is_array())
            for (const json& hit : root["results"])
                if (const std::string url = text(hit, "thumbnail"); url.starts_with("https://api.openverse.org/"))
                    add(out, source, text(hit, "title"), url);
        return out;
    }
}
