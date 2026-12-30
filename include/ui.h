#pragma once

#include "platform.h"
#include "download.h"
#include "core.h"
#include "recipes.h"
#include "lidl.h"
#include "mensa.h"
#include "nutrition.h"
#include "pictures.h"
#include "receipt.h"

#include <array>
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <imgui.h>
#include <set>
#include <tuple>
#include <span>

namespace tagwerk
{
    struct Fonts
    {
        ImFont* regular = nullptr;
        ImFont* bold = nullptr;
    };

    enum class Page
    {
        Heute,
        Training,
        Messen,
        Einstellungen,
        Lebensmittel,
        Auswertung,
        Sport,
        Mahlzeiten
    };

    class Ui
    {
    public:
        // Lädt ein Bild als Textur hoch und benutzt dabei eine alte weiter, falls angegeben.
        using Upload = std::function<ImTextureID(const Frame&, ImTextureID old)>;
        Ui(Store& store, Fonts fonts, std::string message, std::shared_ptr<Platform> platform, Upload upload = {});
        void showCamera() { m_cameraOpen = true; }
        void showReceipt() { m_receiptOpen = m_receiptScanning = true; }
        void draw();
        void show(Page page, int exercise = -1)
        {
            m_wanted = page;
            m_exercise = exercise;
        }
        void showRecipe(int index);
        void useCloud(CloudHooks hooks) { m_cloud = std::make_unique<CloudSync>(m_store, std::move(hooks)); }
        void finishCloud()
        {
            if (m_cloud)
                m_cloud->finish(5);
        }
        void onSound(std::function<void(Sound)> play) { m_play = std::move(play); }
        // Animation oder Pausenuhr läuft: häufiger neu zeichnen.
        bool animating() const { return m_animating; }

    private:
        void header();
        void sameQuestion();
        void pageToday();
        void meals();
        void addForm();
        void pageFoods();
        void pageReceipt();
        void receiptRow(const ReceiptItem& item, const std::vector<Food>& foods);
        void finishPending(const std::string& food);
        void applyLookup(ProductLookup::Result& found);
        void chooseFood(const Food& food);
        void pagePhoto();
        void openCamera(bool photoOnly, bool foodOnly = false);

        struct Picture
        {
            std::vector<std::uint8_t> bytes; // noch nicht gespeichertes Bild
            ImTextureID texture = 0;
            float width = 0, height = 0;
            int version = 0;
        };
        void setPicture(Picture& picture, std::vector<std::uint8_t> bytes);
        const Picture& savedPicture(const std::string& image);
        // Zeichnet das Bild oder ersatzweise den Anfangsbuchstaben.
        void drawPicture(const Picture& picture, const std::string& name, ImVec2 pos, float size);
        std::optional<RecipePart> searchPart(const std::vector<Food>& foods, bool plain); // Suchfeld mit Trefferliste
        void editEntry(size_t index);
        void entryForm();
        void recipeFilters();
        bool foodLine(const Food& food); // Zeile mit Bild zum Anklicken
        void drawFoodPicture(const Food& food, ImVec2 pos, float size);
        // Schreibt ein neues Bild auf die Platte und gibt den Namen für das Lebensmittel zurück.
        std::string storePicture(Picture& picture, const std::string& previous, const std::string& food);
        void editFood(const Food& food);
        void pageMensa();
        void mensaMenu(const std::vector<MensaDish>& dishes);
        void mensaPlate(const std::vector<MensaDish>& dishes);
        void mensaReceipt();
        void loadMensa(const std::string& week);
        void addToPlate(const MensaDish& dish, double grams = 0);
        // Bilder und Daten eines laufenden Scans, werden unter data/scans abgelegt
        struct ScanLog
        {
            ScanRecord record;
            std::vector<std::vector<std::uint8_t>> images;
            size_t items = 0; // so viel war auf dem letzten Bild erkannt
            double taken = 0;
        };
        void keepFrame(ScanLog& log, size_t items);
        void storeReceipt(); // Lidl-Zettel samt Zuordnung
        void saveScan(ScanLog& log);
        void scanHistory();
        void receiptCamera(); // Vorschau mit Texterkennung für Kassenzettel
        void pageRecipes();
        void pageRecipe(const RecipeData& recipe);
        void recipeEditor();
        void editRecipe(const RecipeData& recipe, const std::string& oldName);
        // Auswahlfenster mit Suche, vorher ImGui::OpenPopup(id)
        std::optional<Food> pickFood(const char* id);
        void eatTime();                    // Eingabe, wann gegessen wurde
        std::optional<int> eatMinute() const; // leer: Uhrzeit stimmt nicht
        void openRecipe(const std::string& name);
        void pageCamera();
        void onLookup(ProductLookup::Result& r);
        void onScan(const Scan& scan, const Frame& picture);
        void useFood(const Food& food, const std::string& status);
        void resetScan();
        void pageTraining();
        void pageExercises();
        void exerciseForm();
        void pageExercise(const Exercise& e);
        void editExercise(const Exercise& e, const std::string& oldName);
        void exerciseSteps(const Exercise& e);
        void exerciseThumb(const Exercise& e, float width, bool moving);
        bool exerciseLine(const Exercise& e); // Zeile mit Figur zum Anklicken
        void editSession(const Session& s, const std::string& oldName);
        void sessionList();
        void sessionForm();
        void endSession();
        void clockFields();
        std::vector<Exercise> sessionExercises(const Session& session) const;
        const Session* openSession() const;
        void runSession();
        void soundBox();
        void play(Sound sound);
        bool setFields(const SessionRun::Key& key);
        void timeline(const std::vector<Exercise>& list, int pause);
        void pageSession();
        void showExercise(const Exercise& exercise);
        void pageMeasure();
        void pageReview();
        void loadWeight();
        void loadBelly();
        enum class FormAction
        {
            None,
            Save,
            Remove,
            Cancel
        };
        FormAction measurementButtons(const char* save, bool editing, bool valid);
        struct Moment
        {
            Date date;
            int minute; // -1: unbekannt
        };
        // editing: eine vorhandene Messung wird geändert, noTime: sie hat keine Uhrzeit und darf so bleiben
        std::optional<Moment> momentForm(bool editing, bool noTime, bool allowFuture, const char* scope);
        void leavePage();
        void pageSport();
        void sportForm();
        void sportKinds();
        void editMoment(Date date, int minute);
        void weightForm(const std::optional<Moment>& when);
        void bellyForm(const std::optional<Moment>& when);
        struct ChartPoint
        {
            Date date;
            size_t index; // Nummer der Messung an diesem Tag
            int minute;
            double value;
            std::string note;
        };
        // Gibt den angeklickten Punkt zurück.
        std::optional<ChartPoint> chart(const char* title, const char* unit, std::vector<ChartPoint> pts, double goal,
                                        const std::optional<std::pair<Date, size_t>>& selected);
        void pageSettings();
        void cloudSettings();
        void updateCloud();
        bool formOpen() const;

        void heading(const char* text, float size = 20);
        void hint(const std::string& text);
        void meter(const char* label, const char* unit, double value, double target, bool limit, float width);
        void add(Entry entry);
        void changed();
        void loadMeasurements();

        std::shared_ptr<Platform> m_platform;
        Http m_http;
        std::unique_ptr<Camera> m_camera;
        Store& m_store;
        Fonts m_fonts;
        std::string m_message;
        bool m_saveFailed = false;
        Date m_today;
        Date m_date;
        std::optional<Page> m_wanted;
        bool m_smallBefore = false; // im letzten Bild gab es Knöpfe statt Reiter
        bool m_animating = false;

        // Eingabefelder
        char m_eatTime[6] = "";
        bool m_eatEdited = false; // sonst läuft die aktuelle Uhrzeit mit
        char m_filter[64] = "";
        std::string m_food;
        double m_grams = 250;
        double m_count = 1;
        bool m_byPiece = false;
        std::string m_newUnit = "Portion";
        bool m_unitChosen = false; // selbst gewählt, dann nichts mehr vorschlagen
        std::string m_scanUnit = "Portion";
        std::string m_scanArticle, m_scanPlu;
        double m_scanCount = 1, m_scanPiece = 100;
        bool m_scanByPiece = false;
        char m_foodFilter[64] = "";
        std::string m_editing;    // Name des Lebensmittels, das gerade geändert wird
        char m_newArticle[64] = "", m_newPlu[64] = "";
        char m_newBarcode[32] = "";
        std::string m_newImage; // schon gespeichertes Bild
        Picture m_newPicture, m_scanPicture;
        std::string m_scanImage;
        std::map<std::string, Picture> m_pictures;
        ProductLookup m_formLookup;

        // Suche zur Artikelnummer. Nährwerte: Produktseite Schweiz, sonst Barcode aus Deutschland, sonst Vorschläge.
        struct ArticleSearch
        {
            enum class Stage { Idle, Index, Swiss, German, Barcode, Image, Names } stage = Stage::Idle;
            int number = 0;
            std::string food; // gespeichertes Lebensmittel, das ergänzt wird; leer: das Formular
            std::string name, plu, picture;
            double grams = 0; // Gewicht eines Stücks, 0: unbekannt
            std::optional<Nutrition> per100;
            std::string source;                // woher die Nährwerte sind
            std::vector<std::string> barcodes; // noch zu fragen, der letzte zuerst
            std::string barcode;               // gerade gefragt, danach der passende
            int failed = 0;                    // so oft hat Open Food Facts nicht geantwortet
            std::vector<std::uint8_t> image;
        };
        void startArticle(int number, const std::string& food);
        void startNames(const std::string& name);
        void askSwiss();
        void askBarcode();
        void askImage();
        void updateGerman(); // neue Artikel aus Deutschland nach und nach einlesen
        void updateArticle();
        void finishArticle();
        void fillSavedFoods(); // gespeicherte Lebensmittel mit Artikelnummer, aber ohne Nährwerte
        ArticleSearch m_article;
        Download m_articleDownload;
        LidlIndex m_lidl;
        GermanIndex m_german;
        bool m_germanLoaded = false, m_germanChecked = false, m_germanSitemap = false;
        Download m_germanDownload;
        std::vector<std::string> m_germanQueue; // Seiten, die noch fehlen
        double m_germanAt = 0;                  // frühestens dann die nächste Seite
        bool m_lidlFresh = false;    // in dieser Sitzung schon neu geladen oder versucht
        double m_articleAt = 0;      // Zeitpunkt, ab dem die eingetippte Nummer gesucht wird, 0: nichts zu tun
        std::set<int> m_articleTried; // im Hintergrund schon gesucht
        // Treffer der Namenssuche von allen Anbietern, der Mensch wählt aus
        enum class Provider { OpenFoodFacts, Germany, Switzerland };
        static constexpr int kProviders = 3;
        struct Suggestion : Product
        {
            Provider from = Provider::OpenFoodFacts;
        };
        std::vector<Suggestion> m_suggestions;
        std::string m_searchName;                          // danach wurde gesucht, leer: keine Suche
        std::array<std::string, kProviders> m_searchState; // leer: fertig, sonst was gerade ist
        int m_provider = -1;                               // nur diesen zeigen, -1: alle
        std::string m_taken;                               // übernommener Treffer
        FoodTable m_german100, m_swiss100;
        Download m_swissDownload, m_blsDownload;
        std::string m_swissKcal; // erste der beiden Antworten
        std::string m_blsFile;   // Name der Zip-Datei, die gerade geladen wird
        // Das Einlesen der großen Tabelle dauert etwas und läuft deshalb nebenher.
        struct Reading
        {
            FoodTable table;
            std::string file, original; // frisch geladen: noch zu speichern
        };
        std::future<Reading> m_blsReading;
        void addTable(Provider from);
        void updateTables();
        void loadBls();
        void updateBls();
        void clearSearch();
        void suggestionList();
        // Knöpfe "Alle (7)", "Schweiz (2)" ...; selected -1: alle
        void providerChips(const char* id, int& selected, std::span<const char* const> names, std::span<const char* const> tips,
                           const std::vector<int>& counts);

        // Bildersuche
        struct PictureChoice : PictureHit
        {
            Picture thumb;
            Download download;
            enum class State { Waiting, Loading, Ready, Failed, Useless } state = State::Waiting;
        };
        std::vector<PictureChoice> m_choices;
        std::array<Download, kPictureSources> m_pictureSearch;
        std::array<std::string, kPictureSources> m_pictureState; // leer: fertig, sonst was gerade ist
        std::vector<ImTextureID> m_freeTextures;                 // von alten Vorschaubildern
        bool m_picturesOpen = false;
        char m_pictureName[128]{};
        int m_pictureSource = -1; // nur diesen Anbieter zeigen, -1: alle
        std::string m_pictureTaken;
        void startPictures(const std::string& name);
        void addPictures(std::vector<PictureHit> hits);
        void updatePictures();
        void closePictures();
        void pictureList();
        bool m_photoOnly = false;
        bool m_foodOnly = false; // Kamera legt nur das Lebensmittel an, ohne es zu essen

        // Kassenzettel
        bool m_receiptOpen = false;
        bool m_receiptScanning = false;
        ReceiptCollector m_receipt;
        ScanLog m_receiptLog, m_mensaLog;
        ScanLog m_foodLog;                       // aktueller Barcode, wird sofort gespeichert
        std::vector<std::uint8_t> m_barcodeShot; // Ausschnitt davon, falls es kein Produktbild gibt
        bool m_labelRead = false;                // Werte stammen aus der Nährwerttabelle, ein Barcode darf noch ergänzen
        int m_lookupTries = 0;
        double m_lookupAgain = 0; // Zeitpunkt für den nächsten Versuch, 0: keiner
        std::string m_loggedMessage;
        std::vector<std::string> m_logLines;
        double m_logRead = 0;
        std::vector<std::uint8_t> m_foodShot; // Kamerabild, auf dem die Packung erkannt wurde
        std::optional<std::vector<ScanRecord>> m_scans; // für die Anzeige, leer: neu lesen
        std::string m_pendingReceipt; // Zettelname, für den gerade ein Lebensmittel angelegt wird
        char m_receiptFilter[64] = "";
        std::string m_foodStatus;
        char m_newName[96] = "";
        double m_newKcal = 0, m_newProtein = 0, m_newPortion = 100;
        char m_freeName[64] = "";
        double m_freeKcal = 0, m_freeProtein = 0;
        double m_weight = 0, m_belly = 0;
        static constexpr std::array<bool, 3> kUsuallyWorn{true, true, false}; // Hose und T-Shirt
        std::array<bool, 3> m_worn = kUsuallyWorn;
        // Im Graphen ausgewählte Messungen, die gerade geändert werden
        std::optional<std::pair<Date, size_t>> m_editWeighing;
        std::optional<std::pair<Date, size_t>> m_editBelly;

        // Sport
        Page m_page = Page::Lebensmittel;
        std::string m_sport; // im Formular gewählte Sportart
        double m_sportMinutes = 0;
        int m_sportEffort = 0;
        std::optional<std::pair<Date, size_t>> m_editSport;
        char m_kindName[64] = "", m_kindNote[96] = "";
        double m_kindMinutes = 60;
        std::string m_editKind; // Name der Sportart, die gerade geändert wird
        // Gemeinsam für Gewicht und Bauchumfang
        char m_dateText[11] = "";
        char m_time[6] = "";
        bool m_timeEdited = false; // sonst läuft die aktuelle Uhrzeit mit
        double m_targetKcal = 0, m_targetProtein = 0;
        int m_exercise = -1; // geöffnete Übung, -1: Liste
        std::string m_recipe; // Name des offenen Rezepts, sonst leer
        std::optional<RecipeData> m_draft; // Rezept, das gerade geschrieben wird
        std::string m_draftOld;            // sein bisheriger Name, leer bei einem neuen
        std::set<int> m_draftDone;
        char m_recipeFilter[64] = "";
        RecipeFilter m_recipeNarrow; // Filter und Sortierung, der Text steht in m_recipeFilter
        char m_partFilter[64] = "";
        struct EntryEdit
        {
            size_t index = 0;
            Entry entry;
            char time[6] = "";
            bool single = false; // ein einzelnes Lebensmittel, der Name folgt der Menge
        };
        std::optional<EntryEdit> m_editEntry;
        bool m_partOpen = false; // Trefferliste unter der Suche nach Zutaten
        double m_recipePortions = 1;

        // Mensa
        bool m_mensaOpen = false;
        bool m_mensaScanning = false;
        Download m_download;
        std::string m_loadingWeek;
        std::map<std::string, MensaMenu> m_menus; // geladene Wochen, leer: kein Speiseplan
        std::set<std::string> m_menuOffline;      // Woche ließ sich nicht neu laden
        std::vector<MensaPortion> m_plate;
        double m_mensaPaid = 0;
        std::map<std::string, std::pair<int, MensaReceipt>> m_mensaReads; // Lesart -> Häufigkeit
        std::vector<std::pair<MensaItem, std::string>> m_mensaItems;      // mit zugeordnetem Gericht

        // Krafttraining
        Exercise m_newExercise;
        std::string m_editExercise;
        Session m_plan; // Session im Formular
        std::string m_editPlan;
        bool m_exerciseOpen = false, m_planOpen = false; // Formular offen
        char m_exerciseFilter[64] = "", m_exercisePick[64] = "";
        std::string m_session;                             // geöffnete Session, leer: Liste
        SessionRun m_run; // läuft nach Plan durch
        Date m_runDay{};  // Tag, an dem es angefangen hat
        std::unique_ptr<CloudSync> m_cloud; // leer: gibt es hier nicht
        std::string m_cloudAddress = "tagwerk.heyn.dev", m_cloudName, m_cloudCode;
        std::array<char, 128> m_cloudPassword{}, m_cloudFresh{}; // nur bis zum Absenden
        bool m_cloudCreate = false;
        std::function<void(Sound)> m_play; // leer: ohne Ton
        std::tuple<SessionRun::Phase, bool, size_t> m_heard; // Phase, rechte Seite und Verlauf beim letzten Ton
        long long m_counted = 0; // zuletzt angezählte Sekunde
        SessionRun::Key m_editSet; // Satz im Fenster mit der Abweichung
        double m_axisFrom = 0, m_axisTo = 0; // Zeitstrahl, steht beim Ziehen still
        bool m_axisDrag = false;
        float m_planBy = 0; // so weit ist die geplante Übung gerade gezogen
        std::vector<long long> m_dragFrom; // Zeiten beim Anfassen
        std::optional<TrainingClock> m_clock; // Training läuft
        int m_effort = 0;
        std::set<int> m_recipeDone;

        // Kamera
        Upload m_upload;
        ProductLookup m_lookup;
        std::vector<CameraDevice> m_devices;
        std::string m_device;
        bool m_cameraOpen = false;  // Seite ist gewählt
        bool m_cameraDrawn = false; // Seite wurde in diesem Bild gezeichnet, sonst geht die Kamera aus
        Frame m_frame;
        ImTextureID m_texture = 0;
        std::string m_status;
        std::string m_barcode, m_headline, m_guess;
        std::optional<Nutrition> m_lastLabel;
        int m_labelHits = 0, m_guessHits = 0;
        bool m_scanDone = false;
        char m_scanName[96] = "";
        double m_scanKcal = 0, m_scanProtein = 0, m_scanGrams = 100;
    };
}
