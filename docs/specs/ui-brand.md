# UI-Brand und Gestaltungssystem (B-160)

Stand: 2026-11-18. Quelle: Brand Kit von <https://bass-forge-records.com/>.

Dieses Dokument beschreibt, **woher** Farben, Schriften und Formen kommen und
**wie** sie im Plugin angewendet werden. Wer eine neue Oberflaeche baut, findet
hier die Regeln; die Zahlen stehen in `src/ui/UiTheme.h`.

---

## 1 · Herkunft der Werte

Die Website liefert zwei Farbsysteme:

| Quelle | Rolle | Werte |
|---|---|---|
| `landing.css` (`bass-forge-industrial-forge`) | **das aktive Design** | `--bg #0b0908`, `--surface #151110`, `--ink #ede8e4`, `--ink-dim #a89f9a`, `--accent #c4362a`, `--accent-text #d75246`, `--accent-dim #5c1512`, `--hairline #2a1f1d`, `--radius 2px` |
| WordPress-Theme-Variablen (Stackable-Defaults) | nur Plugin-Vorgaben, im Design nicht sichtbar | `#0b0c10`, `#45a29e`, `#66fcf1` |

**Entscheidung:** Das Plugin folgt dem aktiven Landing-Design (warmes Schwarz +
Crimson), nicht den ungenutzten Stackable-Vorgaben. Das passt auch zum Logo, das
rot/schwarz ist.

Schriften: **Archivo** (Fliesstext, 400/500/600/700) und **Bebas Neue**
(Auszeichnung/Zahlen). Beide OFL, heruntergeladen von Google Fonts, Lizenztexte
liegen in `resources/fonts/ofl_*.txt` und werden mit eingebettet.

---

## 2 · Tokens (`src/ui/UiTheme.h`)

Flaechen (warm, nie blau-grau):

| Name | Wert | Verwendung |
|---|---|---|
| `background` | `#0b0908` | Fenstergrund |
| `surface` | `#151110` | Karten, Panels |
| `surfaceAlt` | `#1c1614` | Leisten, Knoepfe |
| `surfaceRaised` | `#241b19` | Menues, aktive Zeile |
| `surfaceDeep` | `#080706` | Einfassungen, Wellenform |
| `hairline` | `#2a1f1d` | 1-px-Rahmen |
| `hairlineBright` | `#3d2c29` | Hover-Rahmen |

Text: `ink #ede8e4`, `inkDim #a89f9a`, `inkFaint #6b625e`.
Akzent: `accent #c4362a` (Flaechen), `accentText #d75246` (kleiner Text),
`accentDeep #5c1512` (tiefe Flaechen), `onAccent #ffffff`.
Status: `ok #5aa86e`, `warn #d9a441`, `error #e0503c`.

**Rollenfarben** (zwoelf Slots muessen unterscheidbar bleiben, ohne Regenbogen):
eine gedaempfte Ember-Rampe `rolePunch #d1483a`, `rolePunchEnh #e2705a`,
`roleCrunch #d98a3f`, `roleRumble #3f7f8c`, `roleRumbleEnh #55a2b4`,
`roleClick #d9b04a`, `roleTop #7d9e63`, `roleSchranzEnh #a7607a`.

Formen: **Radius 2 px** (hart, industriell). Keine Schatten, keine Glows;
Tiefe entsteht durch 1-px-Haarlinien und minimale vertikale Verlaeufe
(`paintRaised`, `paintWell`).

Typografie: Abschnitts-Labels sind Grossbuchstaben mit Sperrsatz 0.14 em
(`sectionFont()`, `microFont()`), Zahlen stehen in Bebas (`numberFont()`),
Fliesstext in Archivo 11–12,5 px.

**Lokaler Display-Override:** Fuer die Sichtpruefung laedt `BrandFonts`
optional `AbsolutRed-BlackItalic.ttf` aus `<Programmordner>/fonts/` oder
`resources/fonts/local/` und benutzt sie als Display-Schrift (statt Bebas).
Die Datei ist nur fuer Privatgebrauch lizenziert, bleibt git-ignoriert und
geht in kein Release-Paket; ohne Datei gilt unveraendert Bebas.

> **Fallstrick, der Zeit gekostet hat:** `juce::Colour` hat keinen
> constexpr-Konstruktor. Eine Farbe darf **nie** aus einer anderen `Colour`
> initialisiert werden (`inline const Colour textDim = inkDim;`) - die
> Reihenfolge der dynamischen Initialisierung ist nicht garantiert, und der
> Alias kam in einer Uebersetzungseinheit als `0x00000000` an (drei Knoepfe ohne
> Schrift). Deshalb: Rohwerte in `theme::tone` als `constexpr uint32`, jede
> `Colour` direkt daraus.

---

## 3 · Logo

`resources/brand/README.md` beschreibt Herkunft und Varianten. Kurz:

* `logo_ink.png` – warme Silhouette (`#EDE8E4`), fuer die Kopfleiste.
* `logo_accent.png` – Crimson-Silhouette, fuer Wasserzeichen/Leerzustaende.
* `logo_natural.png` – Originalfarben (dunkelrot/schwarz); **nur auf heller
  Flaeche** benutzen, auf dem Plugin-Grund verschwindet es.

Eingebettet per `juce_add_binary_data(BFKA_Assets ...)`, geladen in
`src/ui/UiPainting.cpp`.

Platzierung: Kopfleiste links in einer 44-px-Kachel (46 px, 5 px Innenabstand),
daneben die Wortmarke „BASS FORGE" (Bebas) mit „KICK ARCHITECT" (Archivo 600,
Sperrsatz). Das Logo erscheint ausserdem als Wasserzeichen in den Leerzustaenden
von Visualiser und FX-Seite.

---

## 4 · LookAndFeel (`src/ui/BrandLookAndFeel.h`)

Ein prozessweiter LookAndFeel zeichnet alle Standardkomponenten: Knoepfe,
Regler, Comboboxen, Menues, Scrollbars, Tooltips, Textfelder.

Regeln:

* **Geometrie, Schrift und Rahmen kommen vom LookAndFeel.** Die vom Aufrufer
  gesetzten `Colour`-IDs bleiben wirksam - so kann eine Stelle weiterhin „MUTE
  rot, SOLO gruen" faerben, ohne die Form zu veraendern.
* `IconButton::Style::filled` = Hauptaktion (gefuellt in der Akzentfarbe),
  `outline` = gleichrangige Aktion, `bare` = Karten-Flag oder Pfeil.
* Icons sind Vektorpfade (`src/ui/Icons.h`, 16x16-Raster). Keine Unicode-
  Symbole und keine Emoji: die haengen von der installierten Schrift ab.

---

## 5 · Seitenlayout

**Kopfleiste (64 px):** Logo + Wortmarke, Seiten-Tabs (KICK/FX), Preset-Leiste
mit Zurueck/Weiter, gleichbleibende Ziele (LIBRARY, PRESETS, SETUP).
Die Preset-Leiste ist der Orientierungspunkt: sie zeigt immer, woran man
gerade arbeitet, und bleibt an derselben Stelle.

**Fusszeile (26 px):** Markenzeile links, Version und letzte MIDI-Note rechts.

**KICK-Seite:** Transportzeile (PLAY, LOOP, DEMO, KEY, BPM, MASTER, Sicht,
Export), darunter links die Style-Leiste (RANDOMIZE, CHAOS, Styles, ADD STYLE)
und rechts der grosse Visualiser ueber dem Raster aus 6x2 Slot-Karten mit
Statuszeile. Der KEY-Chip ist an KEY TRACK angebunden: Linksklick schaltet
AUTO -> FIX -> X, Rechtsklick oeffnet das Grundton-Menue (C..B) fuer FIX.

**Slot-Karte (174 px):** Rollenband mit Rollenfarbe, Seiten-Schalter und
Rollenname; Namenszeile mit Dauer; drei Regler (VOL/PITCH/STRETCH) auf Seite 1,
vier Detailregler (TRIM/FADES) auf Seite 2; Fahnenzeile (LOCK, MUTE, SOLO,
KEY-TRACK, Loeschen). Sieben gleich gewichtete Regler waren der Hauptgrund fuer
die Unuebersichtlichkeit - die drei haeufig benutzten stehen jetzt allein.

**FX-Seite:** Werkzeugleiste (Kette bearbeiten links, hoeren/vergleichen
rechts), links die Kettenliste mit `+ ADD MODULE` als Auswahlmenue (statt zwoelf
gestapelter Einzelknoepfe), rechts die Modulkarten.

---

## 6 · Bilder

`docs/ui-preview/` enthaelt Aufnahmen der gebauten Oberflaeche (Release-Build,
1280x840): `kick-seite.png`, `slot-detailseite.png`, `fx-seite.png`,
`library-overlay.png`. Sie sind aus dem Standalone mit geladenem DEMO-KICK
aufgenommen.

---

## 7 · Was noch nicht auf diesem Stand ist

Ehrlich benannt, damit es nicht als „fertig" gilt:

* **Overlays** (Library, Presets, Setup, Add Part) erben LookAndFeel und Tokens,
  sind aber noch nicht neu aufgebaut - sie wirken gebrandet, nicht gestaltet.
* **Modul-Editoren** (EQ-Kurven, Convolver, Multiband, Mid/Side) benutzen die
  Tokens, haben aber keine eigene Gestaltungsrunde bekommen.
* **Kein Zoom-Regler:** Das Fenster ist frei skalierbar (1.100x700 bis
  2.400x1.600). `UiScaler` bleibt ungenutzt im Baum (seine Tests laufen weiter);
  Modell: Wurzel behaelt Entwurfsgroesse 1280x840 plus Transformation, das
  Host-Fenster ist Entwurfsgroesse * Faktor, `isReadable` prueft gegen das
  Editor-Minimum 1100x700.
