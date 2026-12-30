#pragma once

#include <array>
#include <chrono>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Plan, Lebensmittel, Tagebuch und Auswertung. Ohne Oberfläche, damit es testbar bleibt.
namespace tagwerk
{
    using Date = std::chrono::sys_days;
    using std::chrono::days;
    Date todayLocal();
    int minuteNow();
    long long unixNow();
    // Unix-Zeitstempel in Sekunden, umgerechnet mit der Zeitzone des Rechners
    long long stampOf(Date date, int minute);
    std::pair<Date, int> fromStamp(long long stamp); // Tag und Minute seit Mitternacht
    std::string timeText(int minute);                 // 07:05
    std::optional<int> parseTime(const std::string& text);
    int weekday(Date date); // 1 = Montag ... 7 = Sonntag
    std::string isoDate(Date date);
    std::optional<Date> parseDate(const std::string& text);
    std::string longDate(Date date);                    // Montag, 28. Dezember 2026
    std::string number(double value, int decimals = 0); // 2.350 oder 82,4

    struct Nutrition
    {
        double kcal = 0;
        double protein = 0;
        Nutrition& operator+=(const Nutrition& o)
        {
            kcal += o.kcal;
            protein += o.protein;
            return *this;
        }
    };

    // Woran Geräte einen Eintrag wiedererkennen, auch wenn er umbenannt wurde
    struct Ids
    {
        std::string uuid;
        std::vector<std::string> former = {}; // mit diesen wurde er zusammengelegt
        std::vector<std::string> maybe = {};  // ähnlich benannt, beim Abgleich dazugekommen: Ist das dasselbe?
    };

    // Daraus wird die UUID älterer Einträge berechnet, kind: "lebensmittel", "uebung" ...
    std::string entryKey(const std::string& kind, const std::string& name);

    // Nährwerte je 100 g; portion ist die übliche Menge in Gramm.
    struct Food
    {
        std::string name;
        double kcal100 = 0;
        double protein100 = 0;
        double portion = 100;
        std::string portionName;
        std::string barcode = {}; // von der Kamera, spart beim nächsten Mal die Abfrage
        // Mehrere Nummern jeweils durch Leerzeichen getrennt
        std::string article = {}; // Artikelnummer
        std::string plu = {};     // Nummer für loses Obst, Gemüse und Backwaren, meist 4 bis 5 Ziffern
        std::string image = {};   // Dateiname im Bilderordner
        Ids ids = {};
        Nutrition forGrams(double grams) const { return {kcal100 * grams / 100, protein100 * grams / 100}; }
    };

    struct RecipePart
    {
        std::string name;        // Lebensmittel, oder freier Name wie "Salz"
        double grams = 0;        // nur bei Lebensmitteln
        std::string amount = {}; // nur bei freien Zutaten: "1 TL"
        bool food = true;
        int into = -1; // Schritt, in den die Zutat kommt, -1: direkt auf den Teller
        int also = -1; // zweiter Schritt, wenn sie aufgeteilt wird
    };

    struct RecipeStep
    {
        std::string text;
        int minutes = 1;
        int into = -1; // Schritt danach (immer ein späterer), -1: Teller
    };

    struct RecipeData
    {
        std::string name;
        double portions = 1;
        std::string note = {};
        std::vector<RecipePart> parts = {};
        std::vector<RecipeStep> steps = {};
        Ids ids = {};
        void removeStep(int index); // was hineinkam, kommt in den Schritt danach
    };

    struct ExerciseStep
    {
        std::string text;
        double seconds = 0; // 0: ohne Zeit
    };

    struct Exercise
    {
        std::string name;
        int sets = 3;
        std::string reps;
        std::vector<std::string> cues = {}; // worauf man achtet
        std::string note = {};
        double kg = 0;
        std::string animation = {}; // Name der eingebauten Übung mit passender Animation
        std::vector<ExerciseStep> steps = {}; // Ablauf, der Reihe nach
        bool oneSided = false; // erst links, dann rechts, beides zusammen ist ein Satz
        std::string how = {};  // z. B. "beide Hände gleichzeitig"
        Ids ids = {};
    };
    bool timed(const Exercise& e);     // auf Zeit statt mit Wiederholungen
    int setSeconds(const Exercise& e); // geplante Dauer eines Satzes, bei einseitigen je Seite
    std::string sideText(const Exercise& e);             // "beidseitig, beide Hände gleichzeitig"
    std::string sideName(const Exercise& e, bool right); // "Linkes Bein", "Rechter Arm", "Linke Seite"

    struct Session
    {
        std::string name;
        int pause = 75;                          // Sekunden zwischen den Sätzen
        std::vector<std::string> exercises = {}; // in dieser Reihenfolge
        Ids ids = {};
    };

    struct Workout
    {
        int mask = 0;  // Bitmaske der erledigten Sätze
        double kg = 0; // Gewicht an dem Tag
        std::map<int, int> reps = {};     // Satz -> geschaffte Wiederholungen oder Sekunden, nur wenn anders als geplant
        std::map<int, long long> at = {}; // Satz (ab 0) -> wann er fertig war, Unix-Zeitstempel
        int count() const;
    };


    // Läuft durch eine Session, wie sie geplant ist, und hakt jeden Satz selbst ab. Zeiten als Unix-Zeitstempel.
    struct SessionRun
    {
        enum class Phase { Ready, Work, Pause };
        using Sets = std::map<std::string, Workout>;
        using Key = std::pair<std::string, int>; // Übung und Satz (ab 0)
        static constexpr int kReady = 10, kSwitch = 5; // Sekunden zum Einrichten und für den Seitenwechsel

        Phase phase = Phase::Ready;
        long long until = 0;    // dann kommt die nächste Phase
        long long finished = 0; // nichts mehr offen, seit
        size_t at = 0;          // Übung, die dran ist
        bool right = false;     // einseitig: links ist schon fertig
        std::set<Key> done, skipped; // aus diesem Training
        std::vector<Key> history;    // zuletzt abgehakt oder ausgelassen

        // Erster offener Satz einer Übung, -1: keiner
        int openSet(const Exercise& e, const Sets& sets) const;
        int openCount(const Exercise& e, const Sets& sets) const;
        std::optional<size_t> next(const std::vector<Exercise>& list, const Sets& sets, size_t from) const;
        void start(const std::vector<Exercise>& list, const Sets& sets, long long now);
        // Holt alles bis jetzt nach, true: ein Satz wurde abgehakt
        bool advance(const std::vector<Exercise>& list, Sets& sets, int pause, long long now);
        // Beendet die laufende Phase, true: ein Satz wurde abgehakt
        bool complete(const std::vector<Exercise>& list, Sets& sets, int pause, long long now);
        void choose(size_t exercise, long long now);
        void skip(const std::vector<Exercise>& list, const Sets& sets, long long now);
        void back(const std::vector<Exercise>& list, Sets& sets, long long now); // letzten Satz nochmal
        void remove(const Key& key, Sets& sets); // doch nicht gemacht
        // Wann welche Übung noch dran ist, {0, 0}: nicht mehr
        std::vector<std::pair<long long, long long>> plan(const std::vector<Exercise>& list, const Sets& sets, int pause, long long now) const;
    };
    // Lebensmittel in einem Eintrag, mit den Nährwerten von damals
    struct EntryPart
    {
        std::string food;
        double grams = 0, kcal100 = 0, protein100 = 0;
    };

    struct Entry
    {
        int minute = -1; // Uhrzeit, -1: unbekannt
        std::string name;
        Nutrition n;
        double portions = 1;               // schon in n und parts eingerechnet
        std::vector<EntryPart> parts = {}; // leer: nur Kalorien und Eiweiß bekannt
        std::string title() const;         // "0,5 × Nudeln"
        void sum();                        // n aus den Zutaten berechnen
    };

    inline constexpr std::array<const char*, 3> kClothes{"Hose", "T-Shirt", "Hoodie"};

    struct Weighing
    {
        int minute = -1;  // Uhrzeit in Minuten seit Mitternacht, -1: unbekannt
        double scale = 0; // was die Waage zeigt
        double clothes = 0; // aus worn und den Einstellungen berechnet, steht nicht in der Datei
        std::string worn = {};
        double net() const { return scale - clothes; }
    };

    struct SportEntry
    {
        std::string name;
        double minutes = 60;
        int start = -1; // Uhrzeit wie bei Weighing
        int effort = 0; // wie schwer es war, 1 bis 10, 0: nicht angegeben
        std::string session = {}; // beim Krafttraining die Session
        double breaks = 0;        // Minuten Unterbrechung, in minutes nicht enthalten
    };

    // Uhr für ein laufendes Training, alle Zeiten als Unix-Zeitstempel
    struct TrainingClock
    {
        long long start = 0;
        long long end = 0;        // 0: läuft noch
        long long breaks = 0;     // Sekunden Unterbrechung, die schon vorbei sind
        long long breakSince = 0; // 0: gerade keine Unterbrechung
        long long breakSeconds(long long now) const;
        long long seconds(long long now) const; // Trainingszeit ohne Unterbrechungen
        void pause(long long now);
        void resume(long long now);
        void finish(long long now);
        // Uhrzeit nachträglich ändern. Was in der Zukunft läge, war gestern (Start) oder gilt als jetzt (Ende).
        void setStart(int minute, long long now);
        void setEnd(int minute, long long now);
    };
    std::string clockText(long long seconds); // "12:05" oder "1:02:05"
    std::string effortText(int effort); // "7 von 10, schwer"

    struct BellyMeasure
    {
        int minute = -1; // Uhrzeit wie bei Weighing
        double cm = 0;
    };

    struct Day
    {
        std::vector<Entry> entries;
        std::vector<Weighing> weighings; // nach Uhrzeit
        void addWeighing(const Weighing& w);
        std::vector<BellyMeasure> bellies; // nach Uhrzeit
        void addBelly(const BellyMeasure& b);
        // Nur für die Kalorien-Empfehlung: ein Wert je Tag, der Durchschnitt. Angezeigt werden die einzelnen Messungen.
        std::optional<double> weight() const;
        std::optional<double> belly() const;
        std::vector<SportEntry> sports; // nach Uhrzeit
        void addSport(const SportEntry& s);
        std::map<std::string, Workout> setsDone; // Übung -> erledigte Sätze
    };

    struct Settings
    {
        double targetKcal = 2350;
        double targetProtein = 130;
        bool sound = true; // Töne beim Training
        std::array<double, 3> clothes{0.6, 0.2, 0.6}; // kg, Reihenfolge wie kClothes
        int mensaGroup = 0;   // Preisgruppe, Reihenfolge wie kMensaGroups
        Date targetChanged{}; // ältere Messwerte zählen für die Anpassung nicht mehr
    };

    // Eigene Sportart mit üblicher Dauer
    struct Sport
    {
        std::string name;
        double minutes = 60;
        std::string note = {};
        Ids ids = {};
    };

    struct UnitGuess
    {
        std::string unit;
        double grams; // übliches Gewicht
    };
    // Erkennt am Namen, ob man etwas eher zählt: "Weizenbrötchen" -> Stück. Leer: lieber wiegen.
    std::optional<UnitGuess> guessUnit(const std::string& name);
    // "Scheibe", 2 -> "Scheiben"
    std::string unitName(const std::string& unit, double count);
    // "2 Scheiben Vollkornbrot", "1,5 Stück Brötchen"
    std::string piecesText(const Food& food, double count);
    const std::vector<Exercise>& exercises(); // eingebaute, mit Animation
    std::vector<RecipeData> starterRecipes();
    // Für das ganze Rezept. Fehlende Lebensmittel zählen nicht und landen in missing.
    Nutrition nutritionOf(const RecipeData& recipe, const std::vector<Food>& foods, std::vector<std::string>* missing = nullptr);
    // "3 Scheiben", "200 g"
    std::string amountText(const Food& food, double grams);
    // Kleinbuchstaben, Umlaute wie Grundbuchstaben: "Äpfel" -> "apfel"
    std::string foldText(const std::string& text);
    // Alle Wörter müssen vorkommen, Reihenfolge, Großschreibung und Umlautpunkte sind egal.
    bool matchesSearch(const std::string& name, const std::string& query);
    // Wie oben, Zahlen treffen zusätzlich den Anfang von Artikelnummer, PLU oder Barcode ("PLU 4011").
    bool matchesFood(const Food& food, const std::string& query);

    struct ScanLine
    {
        std::string name;
        double price = 0, grams = 0;
        std::string food = {}; // zugeordnetes Lebensmittel oder Gericht
        double kcal = 0, protein = 0;
    };

    // Ein Scan mit eigenem Ordner: Bilder und was daraus gelesen wurde
    struct ScanRecord
    {
        std::string kind;        // "lidl", "mensa" oder "lebensmittel"
        std::string folder = {}; // unter "scans", z. B. "lidl/2026-12-29_12-30-05"
        std::string time = {};   // "2026-12-29 12:30"
        double total = 0;
        std::string barcode = {};
        std::vector<ScanLine> lines = {};
        std::vector<std::string> images = {}; // Dateinamen
        std::string result = {}; // was die Suche nach dem Barcode ergab
    };

    class Store
    {
    public:
        // Datenordner. Darin je Version ein Ordner mit einer JSON-Datei je Thema: v2/gewicht.json, v2/essen.json ...
        explicit Store(std::string folder, Date today);

        // Leerer String: alles gut. Sonst eine Meldung für die Person vor dem Bildschirm.
        std::string load();
        // onlyMissing: nur Dateien anlegen, die es noch nicht gibt
        bool save(bool onlyMissing = false) const;
        // Nach dem Laden und wenn sich das Gewicht der Kleidung in den Einstellungen ändert
        void updateClothes();

        const Day& day(Date date) const;
        Day& edit(Date date) { return m_days[date]; }
        const std::map<Date, Day>& allDays() const { return m_days; }
        std::vector<Food> foods() const; // die eigenen, nach Namen sortiert
        const std::vector<Food>& ownFoods() const { return m_ownFoods; }
        void addFood(const Food& food); // ersetzt ein eigenes Lebensmittel mit gleichem Namen
        void removeFood(const std::string& name);
        // Bilder liegen im Unterordner "bilder/lebensmittel". Gibt den Dateinamen zurück, leer bei Fehler.
        // Die Datei heißt wie das Lebensmittel: "skyr-natur.jpg". previous: Bild, das ersetzt werden darf
        std::string saveImage(const std::vector<unsigned char>& bytes, const std::string& food,
                              const std::string& previous = {});
        int imageVersion() const { return m_imageVersion; } // ändert sich mit jedem Bild
        std::vector<unsigned char> loadImage(const std::string& name) const;
        void removeImage(const std::string& name);
        // Namen vom Kassenzettel: welches Lebensmittel gemeint ist. Leerer Name: kein Lebensmittel.
        void assignReceipt(const std::string& receiptName, const std::string& food);
        void forgetReceipt(const std::string& receiptName);
        std::optional<std::string> receiptFood(const std::string& receiptName) const;
        void renameFood(const std::string& from, const std::string& to); // auch auf Kassenzetteln und in Rezepten
        const std::vector<RecipeData>& recipes() const { return m_recipes; }
        void setRecipe(const std::string& oldName, const RecipeData& recipe);
        void removeRecipe(const std::string& name);
        const std::vector<Exercise>& training() const { return m_exercises; }
        void setExercise(const std::string& oldName, const Exercise& exercise); // neuer Name gilt auch für alte Tage
        void removeExercise(const std::string& name);
        void moveExerciseUp(size_t index);
        const std::vector<Session>& sessions() const { return m_sessions; }
        void setSession(const std::string& oldName, const Session& session);
        void removeSession(const std::string& name);
        const std::vector<Sport>& sports() const { return m_sports; }
        // Neu anlegen oder ändern. Ein neuer Name gilt auch für alte Einträge.
        void setSport(const std::string& oldName, const Sport& sport);
        void removeSport(const std::string& name);
        // Selbst eingetragene Nährwerte für Mensagerichte, je 100 g
        void setMensaValue(const std::string& dish, const Nutrition& n) { m_mensa[dish] = n; }
        std::optional<Nutrition> mensaValue(const std::string& dish) const;
        // Zuletzt geladene Speisepläne, damit es auch ohne Internet geht
        void saveMenu(const std::string& week, const std::string& text) const;
        std::string loadMenu(const std::string& week) const;
        void saveLidlIndex(const std::string& text) const;
        std::string loadLidlIndex() const;
        void saveGermanIndex(const std::string& text) const;
        std::string loadGermanIndex() const;
        // Originaldateien der Nährwerttabellen in data/naehrwerte
        void saveOriginal(const std::string& file, const std::string& bytes) const; // unverändert wie geladen
        std::string originalPath(const std::string& start) const; // Datei, die so anfängt, leer: gibt es nicht
        int lidlIndexAge() const; // in Tagen, -1: noch nie geladen
        // Legt beim ersten Mal den Ordner an und trägt ihn in record ein, danach wird er aktualisiert.
        bool saveScan(ScanRecord& record, const std::vector<std::vector<unsigned char>>& images) const;
        std::vector<ScanRecord> scans() const; // neueste zuerst
        void removeScan(const ScanRecord& record) const;
        std::string path() const { return m_path; }
        const std::string& versionPath() const { return m_files; } // z. B. "data/v2", hier wird gespeichert

        // Zwei ähnliche Einträge, auf zwei Geräten angelegt: Die Person entscheidet, ob es dasselbe ist.
        enum class Kind { Food, Recipe, Exercise, Session, Sport };
        struct Question
        {
            Kind kind;
            std::string first, second; // Namen
        };
        std::optional<Question> question() const;
        void combine(Kind kind, const std::string& keep, const std::string& drop); // drop geht in keep auf
        void keepBoth(const Question& q);

        // Für den Abgleich mit anderen Geräten
        static std::vector<std::string> fileNames();
        std::map<std::string, std::string> texts() const; // speichert und gibt jede Datei zurück, gesperrte fehlen
        // Kann load() diesen Inhalt lesen? Probiert es in einem eigenen Unterordner aus.
        static bool readable(const std::string& folder, const std::string& name, const std::string& text);
        // Ersetzt Dateien und lädt alles neu, vorher kommt eine Kopie nach abgleich/vorher. Leer: alles gut.
        std::string adopt(const std::map<std::string, std::string>& files);

        Settings settings;

    private:
        std::string read();
        void giveIds(); // wer noch keine UUID hat
        std::string imagePath(const std::string& name) const;
        std::string loadOld(); // eine gemeinsame daten.json aus früheren Versionen
        std::string m_path;
        std::string m_files; // Ordner der neuesten Datenversion, siehe versions.h
        std::set<std::string> m_locked;                       // nach Lesefehler nicht überschreiben
        mutable std::map<std::string, std::string> m_written; // letzter Stand je Datei
        std::map<Date, Day> m_days;
        std::vector<Food> m_ownFoods;
        bool nameImages(); // Bilder nach ihrem Lebensmittel benennen, true: etwas geändert
        std::string freeImageName(const std::string& food, const std::string& current) const;
        int m_imageVersion = 0;
        void moveOldFiles() const;
        std::vector<Sport> m_sports;
        std::map<std::string, Nutrition> m_mensa;
        std::vector<RecipeData> m_recipes;
        std::vector<Exercise> m_exercises;
        std::vector<Session> m_sessions;
        std::map<std::string, std::string> m_receiptNames; // receiptKey -> Lebensmittel
    };

    // Vergleichsform eines Zettelnamens, nur Buchstaben und Ziffern
    std::string receiptKey(const std::string& name);
    bool similarKeys(const std::string& a, const std::string& b); // verzeiht einzelne Lesefehler

    std::string sportText(const Day& day); // "Schwimmen 35 Min., Krafttraining", leer ohne Sport
    Nutrition eaten(const Day& day);
    // Letztes Training dieser Übung vor dem Tag
    std::optional<std::pair<Date, Workout>> lastWorkout(const Store& store, const std::string& exercise, Date before);

    struct Trend
    {
        double kgPerWeek = 0;
        double weightNow = 0;
    };
    std::optional<Trend> weightTrend(const Store& store, Date today);

    struct Advice
    {
        std::string text;
        int kcalChange = 0;
    };
    Advice advise(const Store& store, Date today);
}
