#pragma once

#include <cstddef>

// Alle Regeln und Grenzwerte des Scanners an einem Ort. Wer etwas verstellt, misst danach mit
//   tagwerk_test_serien
// ob alle Serien in data/scantest noch richtig gelesen werden.
//
// Begriffe:
//   Einheit      Breite des schmalsten Streifens. Eine Ziffer ist immer 7 Einheiten breit.
//   Linie        eine Zeile quer durch den Code. Je Bild werden viele gelesen.
//   klares Bild  die Nummer war darin direkt zu lesen
//   unscharf     es gibt nur Wahrscheinlichkeiten je Ziffer, die über mehrere Bilder zusammengezählt werden
//   kurz         EAN-8 mit 8 Ziffern, lang: EAN-13 mit 13 Ziffern
namespace tagwerk::rules {
	// ---- 1. Wann gilt eine Nummer als erkannt? ----
	namespace accept {
		// Vorsprung vor der zweitbesten Nummer
		constexpr float kLead = 7;          // wenn mindestens ein klares Bild dabei ist
		constexpr float kLeadBlurred = 12;  // nur unscharfe Bilder, oder ein kurzer Code

		// Punkte je Bild. Ein klares Bild oder zwei unscharfe reichen also nie allein.
		constexpr int kPointsClear = 4, kPointsBlurred = 2, kPointsBlurredShort = 1;
		constexpr int kPointsStrong = 8;     // zweites klares Bild, in dem sich sehr viele Linien einig sind
		constexpr int kStrongLines = 16;     // so viele sind "sehr viele", gilt nur für lange Codes
		constexpr double kApart = .12;       // Sekunden. Bilder in kürzerem Abstand sind fast gleich und zählen zusammen nur einmal
		constexpr int kPoints = 8;           // so viele Punkte braucht es
		constexpr int kPointsFewLines = 12;  // und so viele, wenn weniger als kManyLines die Nummer zeigen
		constexpr int kManyLines = 12;

		// Linien, auf denen die Nummer schon ganz steht
		constexpr int kLines = 8;         // so viele in den besten Bildern
		constexpr int kBestPictures = 3;  // so viele beste Bilder zählen dafür
		constexpr int kAgainst = 4;       // so viel mal öfter als jede andere Nummer

		// Was nach allen bisherigen Bildern für eine Nummer spricht
		struct Evidence {
			bool shortCode = false;
			bool clear = false;  // mindestens ein klares Bild
			float lead = 0;      // Vorsprung vor der zweitbesten Nummer
			int points = 0;
			int lines = 0;       // in den kBestPictures besten Bildern
			int allLines = 0;    // in allen Bildern
			int otherLines = 0;  // für die häufigste andere Nummer
		};
		constexpr float neededLead(const Evidence& e) { return e.shortCode || !e.clear ? kLeadBlurred : kLead; }

		// Die Entscheidung. Alles muss stimmen:
		constexpr bool recognised(const Evidence& e) {
			return e.lead >= neededLead(e)                                            // klar vor jeder anderen Nummer
			       && e.points >= (e.lines < kManyLines ? kPointsFewLines : kPoints)  // genug verschiedene Bilder
			       && (e.clear || !e.shortCode)                                       // kurze Codes nie nur aus unscharfen Bildern
			       && e.lines >= kLines                                               // auf genug Linien ganz zu lesen
			       && e.allLines >= kAgainst * e.otherLines;                          // und die Linien sind sich einig
		}
	}  // namespace accept

	// ---- 2. Ein einzelnes Foto ohne weitere Bilder ----
	namespace photo {
		constexpr float kLead = 3, kLeadShort = 6;  // Vorsprung
		constexpr int kLines = 4, kLinesShort = 6;  // Linien mit dieser Nummer
		constexpr int kAgainst = 3;                 // so viel mal öfter als jede andere
	}  // namespace photo

	// ---- 3. Wann ist die Nummer in einem Bild klar zu lesen? ----
	namespace clear {
		constexpr int kLinesWithoutBars = 6;        // zxing allein, wo keine Streifen zu messen sind: Bei winzigen Codes liest es sonst falsch
		constexpr int kLines = 2, kLinesShort = 4;  // eigener Leser
		constexpr int kAgainst = 3;                 // so viel mal öfter als jede andere Nummer
	}  // namespace clear

	// ---- 4. Verfolgen über mehrere Bilder ----
	namespace follow {
		constexpr double kForget = 2;          // Sekunden ohne Code, danach von vorn
		constexpr float kFade = 3;             // Sekunden, in denen ein Bild auf ein gutes Drittel verblasst
		constexpr std::size_t kPictures = 60;  // so viele werden einzeln gemerkt
		constexpr double kLookAround = .15;    // Sekunden. So oft im ganzen Bild nachsehen, solange nichts klar zu lesen ist
		constexpr float kBetter = .02f;        // um so viel ähnlicher muss eine andere Stelle sein
		constexpr float kReach = .9f;          // Codelängen rund um die erwartete Stelle, in denen gesucht wird
	}  // namespace follow

	// Der Faktorgraph, der daraus Lage und Bewegung schätzt, siehe motion_graph.h
	namespace motion {
		constexpr double kSeconds = .5;  // Zeitfenster, ältere Bilder fallen heraus
		// In Codelängen: So weit darf eine Messung danebenliegen, wenn die Streifen ausgemessen sind, und wenn nicht
		constexpr double kExact = .004, kRough = .05;
		// Wie unruhig die Hand ist und wie schnell sie sich üblicherweise bewegt, in Codelängen und je Sekunde.
		// Größer heißt: glaubt eher dem letzten Bild als der bisherigen Bewegung
		constexpr double kShake = 1.1, kSpeed = .55;
		constexpr double kShakeSize = 3, kSpeedSize = .17;  // dasselbe für Größe und Richtung des Codes
		constexpr double kOutlier = 5;                      // ab so vielfacher Abweichung zählt eine Messung deutlich weniger
		constexpr int kRounds = 3;                          // so oft wird gelöst und neu bewertet

		// Wann er neu anfängt
		constexpr double kPause = 1;  // Sekunden ohne Code
		// In Codelängen: So weit darf der Code springen, dazu je Sekunde Pause. Weiter weg zählt er erst beim zweiten Mal.
		constexpr double kJump = .5, kJumpPerSecond = 1.5;
		constexpr int kStrangers = 5;  // so viele Messungen hintereinander passen nicht zur Bewegung
	}  // namespace motion

	// ---- 5. Wo im Bild sind Streifen? Grobe Suche in Kacheln ----
	namespace stripes {
		constexpr int kSmallest = 40;            // Bildpunkte, kleinere Bilder und Codes werden nicht gelesen
		constexpr int kTile = 16;                // Bildpunkte
		constexpr float kStrength = 40;          // so kräftig müssen die Kanten in einer Kachel sein
		constexpr float kOneDirection = .7f;     // so viel davon in dieselbe Richtung
		constexpr float kSameDirection = .765f;  // so gleich muss die Richtung von Nachbarn sein, 1: genau gleich
		constexpr std::size_t kTiles = 6;        // so viele Kacheln gehören mindestens zu einer Stelle
		constexpr float kLength = 60;            // Bildpunkte
		constexpr std::size_t kPlaces = 8;       // so viele Stellen werden genau angesehen, die größten zuerst
		constexpr std::size_t kThreads = 4;      // auch auf dem Handy sind so viele schnelle Kerne da
	}  // namespace stripes

	// ---- 6. Sind es wirklich die Streifen eines Codes? Sonst wären auch Schrift, Brille und Haare dabei ----
	namespace bars {
		constexpr float kSamePlace = .5f;                    // Codelängen, um die Messung und zxing auseinanderliegen dürfen
		constexpr float kTurn = .0524f, kTurnFine = .0175f;  // Steigung je Schritt, mit der die Richtung gesucht wird, grob und fein
		// Breite: so weit reicht das Stück, auf dem sich alle Reihen einig sind
		constexpr float kAgree = .6f;    // Anteil der Kanten, die in allen Reihen gleich sind
		constexpr float kEdge = 4;       // mittlere Stärke der Kanten
		constexpr float kWindow = .04f;  // Codelängen, über die gemittelt wird
		constexpr int kWindowLeast = 4;  // Bildpunkte
		constexpr float kHole = .07f;    // Codelängen, so große Löcher werden überbrückt
		constexpr int kHoleLeast = 6;    // Bildpunkte
		// Wechsel zwischen hell und dunkel
		constexpr float kWeakest = .12f;  // Kanten, die schwächer sind als dieser Anteil der stärksten, zählen nicht
		constexpr int kChanges = 16;      // so viele Wechsel mindestens
		constexpr int kChangesGood = 30;  // so viele hat ein gut sichtbarer Code
		constexpr float kGap = .16f;      // größte Lücke, als Anteil der Breite
		// Höhe: so weit nach oben und unten sind die Kanten dieselben
		constexpr float kRowAlike = .5f;                     // ab hier gehört eine Reihe dazu
		constexpr int kRowsMissed = 3;                       // nach so vielen anderen ist Schluss
		constexpr int kRows = 4;                             // so viele gehören mindestens dazu
		constexpr float kHighLeast = 8;                      // Bildpunkte
		constexpr float kRoughLow = .1f, kRoughHigh = 1.1f;  // erste Messung: Höhe als Anteil der Breite
		constexpr float kLow = .17f, kHigh = .9f;            // zweite, genaue Messung
		// Längs der Streifen bleibt die Helligkeit gleich
		constexpr float kAlong = .12f;  // so viel darf sie sich ändern, verglichen mit quer
		constexpr float kAlike = .75f;  // so ähnlich sind sich die Reihen im Mittel
	}  // namespace bars

	// ---- 7. Eine Linie mit scharfen Kanten lesen ----
	namespace sharp {
		constexpr float kContrast = 18;                           // Helligkeitsstufen zwischen hell und dunkel, darunter gilt es als einfarbig
		constexpr float kUnit = .8f;                              // Bildpunkte, schmalere Einheiten sind nicht zu lesen
		constexpr float kThicker = .6f;                           // Einheiten, um die Druck und Unschärfe alle Streifen verändern dürfen
		constexpr float kBorderLeast = .35f, kBorderMost = 1.9f;  // Einheiten, für die Streifen an Rand und Mitte (richtig: 1)
		constexpr float kDigitLeast = 5.3f, kDigitMost = 8.7f;    // Einheiten je Ziffer (richtig: 7)
		constexpr float kWorst = 1.7f;                            // Einheiten, um die eine Ziffer höchstens abweicht
		constexpr float kLead = .25f;                             // so viel besser muss sie passen als die zweitbeste
		constexpr float kMargin = 3;                              // Einheiten, die es vor und nach dem Code hell ist
		constexpr std::size_t kLength = 60;                       // Bildpunkte je Linie

		constexpr float kTurns[]{0, -.07f, .07f};      // Steigung, um die alle Linien zusätzlich gedreht werden
		constexpr float kHalf = .8f;                   // Codelängen von der Mitte bis zum Ende der Linie
		constexpr float kAcross = .35f;                // Codelängen, so weit zur Seite liegen Linien
		constexpr float kEvery = 70, kEveryLeast = 2;  // Abstand der Linien: Codelänge durch 70, aber mindestens 2 Bildpunkte

		// Große, mittlere und kleine Codes. Bei kleinen sind die Streifen kaum breiter als die Unschärfe.
		struct Try {
			int reach;     // Bildpunkte rundherum, aus denen sich die Schwelle zwischen hell und dunkel ergibt
			int far;       // nachschärfen mit so weit entfernten Nachbarn, 0: nicht
			float amount;  // und so stark
		};
		constexpr Try kTries[]{{50, 0, 0}, {20, 0, 0}, {20, 2, 1}, {12, 1, 2}, {8, 2, 2}, {8, 1, 5}};
	}  // namespace sharp

	// ---- 8. Eine verwaschene Linie lesen: Ziffern als Ganzes mit ebenso unscharfen Mustern vergleichen ----
	namespace blurred {
		// Ähnlichkeit, 1 ist genau gleich
		constexpr float kPoor = .8f;     // darunter ist es kein Code
		constexpr float kGood = .92f;    // ab hier zählt eine Linie
		constexpr float kSpread = .01f;  // um so viel schlechtere Linien zählen kaum noch

		constexpr float kBlur[]{.45f, .75f, 1.05f};  // Unschärfe der Muster in Einheiten
		// Um so viel sind alle dunklen Streifen zu breit, durch Druck und Belichtung. Ohne das sieht eine 1 leicht wie eine 7
		// aus und eine 2 wie eine 8, in jedem Bild gleich. Welcher Wert stimmt, zeigt der ganze Code zusammen.
		constexpr float kThick[]{0, .3f, -.3f};
		constexpr int kShifts = 3;      // so viele Schritte nach links und rechts wird jede Ziffer verschoben
		constexpr float kShift = .2f;   // Einheiten je Schritt
		constexpr float kDrift = 1.2f;  // Einheiten, um die gekrümmte Packungen die Ziffern höchstens verschieben

		// Welche Stücke einer Linie überhaupt verglichen werden
		constexpr float kUnitLeast = 1.1f, kUnitMost = 12;  // Bildpunkte je Einheit
		constexpr int kRunsLeast = 24, kRunsMost = 62;      // Streifen
		constexpr float kWidestPart = 10;                   // kein Streifen ist breiter als ein Zehntel des Codes
		constexpr float kWidest = 5.5f;                     // und keiner breiter als so viele Einheiten
		constexpr float kMargin = 4, kMarginShort = 6;      // Einheiten, die es davor und danach hell ist

		// Wie viel ein Bild zählt
		constexpr float kSharp = 130;      // wie stark eine etwas größere Ähnlichkeit zählt
		constexpr float kDoubt = .06f;     // so viel Zweifel bleibt immer, damit keine Stelle alles entscheidet
		constexpr float kGain = .4f;       // Gewicht eines unscharfen Bilds
		constexpr float kClear = 3.8f;     // Gewicht einer klar gelesenen Ziffer
		constexpr int kClearLines = 4;     // auf so vielen Linien, bei weniger entsprechend leichter
		constexpr int kLines = 6;          // nur die besten Linien eines Bilds
		constexpr float kLinesFull = 4;    // mehr gute Linien als diese geben kein größeres Gewicht
		constexpr int kLinesAlone = 16;    // so viele Linien werden einzeln befragt, welche Nummer sie zeigen
		constexpr float kLeadAlone = .3f;  // und mit diesem Vorsprung zählt ihre Antwort
		constexpr float kSupport = .7f;    // so gut muss ein Bild zur Nummer passen, damit es für sie spricht
	}  // namespace blurred

	// ---- 9. Nährwerttabelle ----
	namespace table {
		constexpr float kBeside = .6f;                        // Zeilen, um die ein Wert höchstens neben seiner Beschriftung liegt
		constexpr float kIndent = 5;                          // Texthöhen, um die Beschriftungen eingerückt sein dürfen
		constexpr std::size_t kWordStart = 12;                // so weit vorn steht das Stichwort, zum Beispiel nach "davon"
		constexpr float kTurned = .07f;                       // so viel schräger als die Schrift dürfen die Zeilen laufen
		constexpr float kSpread = .3f;                        // und so viel dürfen sie auseinander laufen
		constexpr float kStraight = 50;                       // wie stark im Zweifel wenig Verzerrung zählt
		constexpr double kRemember = 8;                       // Sekunden, so lange zählt ein Bild
		constexpr int kPictures = 3;                          // so viele Bilder müssen denselben Wert zeigen
		constexpr int kRowsNow = 2;                           // so viele Zeilen davon muss das neueste Bild zeigen, sonst ist die Packung schon weg
		constexpr float kAgree = .5f;                         // und so ein großer Teil von allen, die einen zeigen
		constexpr float kWrongLetters = .34f;                 // Teil eines Worts, der falsch gelesen sein darf
		constexpr double kEnergyPart = .02, kEnergyMore = 2;  // so weit dürfen kJ und kcal auseinander liegen
		// Fett 9 kcal, Kohlenhydrate und Eiweiß 4, mehrwertige Alkohole 2,4, Ballaststoffe 2. Auf der Packung ist alles gerundet.
		constexpr double kSumPart = .1, kSumMore = 8;
	}  // namespace table

	// ---- 10. Aufnehmen ----
	namespace record {
		constexpr double kSeconds = 20;  // so lang wird eine Serie höchstens
		// Mac, bis 1. Verlustfrei wäre 1, das braucht aber 14-mal so viel Platz, und der Leser liest daraus nicht mehr.
		constexpr double kQuality = .8;
		constexpr double kBits = .15;  // Android, Bits je Bildpunkt: etwa 23 MB für 20 Sekunden in Full HD
	}  // namespace record
}  // namespace tagwerk::rules
