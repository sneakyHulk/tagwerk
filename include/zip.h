#pragma once

#include <string>
#include <string_view>

namespace fett
{
    std::string inflateRaw(std::string_view packed);  // reine Deflate-Daten, wie in Zip-Dateien; leer bei Fehler
    std::string unpackGzip(const std::string& bytes); // leer bei Fehler
}
