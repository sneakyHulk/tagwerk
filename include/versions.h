#pragma once

#include <map>
#include <set>
#include <string>

// Datenversionen: Jede hat ihren eigenen Ordner, "data/v1", "data/v2" ... Die App arbeitet nur im Ordner der
// neuesten. Fehlt er, wird aus dem jüngsten älteren umgewandelt. Ältere Ordner werden nur gelesen, nie verändert.
//
// Neue Version anlegen: src/versions/v3.cpp mit einem Schritt von 2 nach 3 schreiben, in versions.cpp in die Liste
// eintragen und in CMakeLists.txt aufnehmen. Bestehende Schritte bleiben danach für immer, wie sie sind.
namespace tagwerk
{
    using Files = std::map<std::string, std::string>; // Dateiname -> Inhalt

    int dataVersion(); // die neueste, mit der diese App arbeitet
    std::string versionName(int version);                          // "v2"
    int versionOf(const std::string& folderName);                  // "v2" -> 2, 0: kein Versionsordner
    // Schritt für Schritt bis zur neuesten Version. Nicht lesbare Dateien gehen unverändert durch.
    Files convertFiles(Files files, int from);
    // Sorgt dafür, dass es den Ordner der neuesten Version gibt, falls ältere Daten da sind.
    // Leer: alles gut. Sonst eine Meldung, dann darf nichts gespeichert werden.
    std::string prepareData(const std::string& folder);
}
