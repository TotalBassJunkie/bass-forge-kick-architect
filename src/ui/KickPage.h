#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>
#include <vector>

#include "core/KickState.h"
#include "engine/KeyState.h"
#include "ui/IconButton.h"
#include "ui/KeyChip.h"
#include "ui/SlotCard.h"
#include "ui/StyleSidebar.h"

namespace bfka
{

class PluginProcessor;

/**
 * Draggable Wertanzeige (BPM, MASTER) fuer die Transportzeile.
 *
 * Zeichnet Beschriftung, Wert und einen duennen Fortschrittsbalken selbst -
 * kein JUCE-Textfeld, keine gerundeten Standardregler. Ziehen aendert den Wert
 * (juce::Slider mit LinearBar-Semantik), Doppelklick setzt ihn zurueck.
 */
class ValueBar final : public juce::Slider
{
public:
    ValueBar();

    /** Kleine Beschriftung ueber dem Wert ("BPM", "MASTER"). */
    void setCaption (const juce::String& captionText);
    juce::String caption() const { return captionText; }

    void paint (juce::Graphics& g) override;

private:
    juce::String captionText;
};

/**
 * Wellenform-Anzeige der KICK-Seite (Ticket B-84, neu gestaltet in B-160).
 *
 * Zwei Sichten wie im Referenzprodukt:
 *  - **PARTS**: eine Zeile je belegtem Slot, Farbe nach Rolle.
 *  - **SUM**: Summe der Slots mit Lautstaerke, Position und Trims.
 *
 * Der Visualiser ist das Zentrum der Seite: er bekommt die groesste Flaeche und
 * zeigt Kick-Laenge, Beat-Raster und Pegel gleichzeitig. Die Huellen kommen aus
 * `KickAssembler`; hier wird nur gezeichnet, nie gerechnet oder geladen.
 */
class KickVisualizer final : public juce::Component
{
public:
    enum class ViewMode { parts, sum };

    /** Stuetzpunkte der Summen-Kurve (feste Groesse: kein Allokieren im Paint). */
    static constexpr int kSumBuckets = 512;

    explicit KickVisualizer (PluginProcessor& processor);
    ~KickVisualizer() override = default;

    void paint (juce::Graphics& g) override;

    /**
     * Liest Huellen und Laengen neu (Message-Thread). Den Zustand liest der
     * Visualiser nur, wenn sich `PluginProcessor::getStateVersion()` seit seinem
     * letzten Lesen geaendert hat (er braucht daraus nur die Rollen).
     */
    void refresh();

    /** Wie `refresh()`, mit einem vom Aufrufer bereits gelesenen Zustand (kein zweites `captureState()`). */
    void refresh (const KickState& knownState, std::uint32_t knownVersion);

    /**
     * Der billige Timer-Tick ohne neue Zustandsversion: liest Laengen (und bei
     * Bedarf den Zustand) und zeichnet nur neu, wenn sich etwas Sichtbares
     * geaendert hat - Zustand, Kick-/Beat-Laenge oder die laufende Ablaufanzeige
     * (auch einmal beim Ende, damit die Nadel verschwindet).
     */
    void refreshIfChanged();

    /** Anzahl der bisherigen `refresh()`-Aufrufe (Diagnose/Test, M18). */
    int refreshCount() const noexcept { return refreshCounter; }

    /** Zeichnet den Visualiser neu und zaehlt die Anforderung (Diagnose/Test). */
    void requestRepaint();

    /** Anzahl der Neuzeichnen-Anforderungen dieses Visualisers (Diagnose/Test). */
    int repaintRequestCount() const noexcept { return repaintRequests; }

    void     setViewMode (ViewMode newMode);
    ViewMode viewMode() const noexcept { return mode; }

    /** Laenge des dargestellten Fensters in Sekunden (Kick-Laenge). */
    double windowSeconds() const noexcept { return kickLength; }

    /**
     * Startet die Ablaufanzeige: die Nadel wandert einmal ueber die Kick-Laenge.
     * Wird vom Transport (PLAY, LOOP, Trigger) aufgerufen.
     */
    void flashFromNow();

    /** true, solange die Ablaufanzeige laeuft (Timer darf neu zeichnen). */
    bool isAnimating() const;

    /** Position der Ablaufanzeige 0..1, oder < 0 wenn sie ruht. */
    float playheadPosition() const;

private:
    void paintHeader (juce::Graphics& g, juce::Rectangle<int> area) const;
    void paintParts (juce::Graphics& g, juce::Rectangle<int> area,
                     juce::Rectangle<int> gutter) const;
    void paintSum (juce::Graphics& g, juce::Rectangle<int> area);
    /** Summenstreifen ueber den Parts-Lanes: die Gesamtform in einer Zeile. */
    void paintSumBand (juce::Graphics& g, juce::Rectangle<int> area,
                       juce::Rectangle<int> gutter);
    void paintSumLine (juce::Graphics& g, juce::Rectangle<int> area, float alpha,
                       float thickness);
    void paintGrid (juce::Graphics& g, juce::Rectangle<int> area) const;
    void paintEmpty (juce::Graphics& g, juce::Rectangle<int> area) const;
    void paintPlayhead (juce::Graphics& g, juce::Rectangle<int> area) const;
    void paintScale (juce::Graphics& g, juce::Rectangle<int> area) const;

    /** Summenhuelle ueber das Fenster [0, kickLength] in `sumCurve`. */
    void buildSumCurve();

    /** Gemeinsamer Kern von `refresh()` (force) und `refreshIfChanged()`. */
    void refreshImpl (bool force);

    PluginProcessor& proc;
    ViewMode mode = ViewMode::parts;

    /** Zwischengespeicherter Zustand (nicht bei jedem Repaint neu lesen). */
    KickState snapshot;

    /** Zustandsversion, zu der `snapshot` gehoert (nur gueltig, wenn `haveSnapshot`). */
    std::uint32_t snapshotVersion = 0;
    bool          haveSnapshot    = false;

    double    kickLength = 1.0;
    double    beatLength = 0.4;

    /** Arbeitspuffer der Summen-Kurve. */
    std::array<float, (size_t) kSumBuckets> sumCurve {};

    /** Startzeit der Ablaufanzeige (0 = ruht). */
    double flashStartMs = 0.0;

    int refreshCounter  = 0;
    int repaintRequests = 0;

    /** War die Ablaufanzeige beim letzten Refresh aktiv? (Ende einmal zeichnen) */
    bool wasAnimating = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KickVisualizer)
};

/**
 * Die KICK-Seite (Tickets B-83/B-84/B-86, Runde P8, neu gestaltet in B-160).
 *
 * Aufbau von oben nach unten: Transportzeile (PLAY, LOOP, DEMO, BPM, MASTER,
 * KEY, Sicht, EXPORT), darunter links die Style-Leiste und rechts der grosse
 * Visualiser mit dem Raster aus zwoelf Slot-Karten und einer Statuszeile.
 *
 * Die Seite liest den Zustand beim Anzeigen und im Timer; sie ist keine zweite
 * Wahrheit fuer Slots, Parameter oder BPM.
 */
class KickPage final : public juce::Component,
                       private juce::Timer,
                       private SlotCard::Listener
{
public:
    explicit KickPage (PluginProcessor& processor);
    ~KickPage() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

    /** Liest Slots, BPM und Status neu - immer, mit genau einem `captureState()` (nach Presetwechsel, Demo-Kick, ...). */
    void syncFromProcessor();

    /**
     * Der Timer-Tick (M18): liest den Zustand nur, wenn sich
     * `PluginProcessor::getStateVersion()` seit dem letzten Lesen geaendert hat
     * (oder die Seite noch nie gelesen hat). Ohne Aenderung bleiben nur die
     * billigen Teile pro Tick (Visualiser-Laengen/Neuzeichnen, MASTER, Host-BPM).
     * Liefert true, wenn der Zustand gelesen wurde.
     */
    bool syncIfChanged();

    /** Statuszeile setzen (`isError` faerbt rot). */
    void setStatus (const juce::String& text, bool isError = false);

    /** Anzahl der gebauten Slot-Karten (Test/Diagnose). */
    int getNumSlotCards() const noexcept { return (int) cards.size(); }

    /** Karte eines Slots (Diagnose/Test); nullptr bei ungueltigem Index. */
    SlotCard* getSlotCard (int slot) const;

    /** Visualiser der Seite (Diagnose/Test). */
    KickVisualizer& visualizer() noexcept { return *vis; }

    /** Style-Sidebar der Seite (Diagnose/Test); nullptr vor dem Aufbau. */
    StyleSidebar* styleSidebar() const noexcept { return sidebar.get(); }

    /** KEY-Chip im Transport (Diagnose/Test); nullptr vor dem Aufbau. */
    KeyChip* keyChipView() const noexcept { return keyChip.get(); }

    /** KEY-Zustand der Seite (Anzeige-Spiegel des Kick-Zustands; Modus, erkannter und fester Grundton). */
    KeyStateHolder& keyState() noexcept { return *keyHolder; }

    /** Schreibt den aktuellen Kick als WAV in den Exports-Ordner (B-110). */
    bool exportKick (juce::String& writtenPath, juce::String& error);

    /** Loopt die Wiedergabe (Demo-Kick alle 1,5 s). */
    void setLoopEnabled (bool shouldLoop);
    bool isLoopEnabled() const noexcept { return loopEnabled; }

    /** Taktzeit des Timers (Hz); Tests koennen sie erhoehen. */
    void setRefreshRateHz (int hz);

    /**
     * M18: arbeitet vorgemerkte Anzeige-Aktualisierungen ab (Visualiser).
     * Regler-Ziehen und BPM setzen nur ein Flag; hoechstens ein
     * `captureState()` je Timer-Tick statt eines je Drag-Ereignis.
     */
    void flushPendingUpdates();

    /** Wartet ein Visualiser-Refresh auf den naechsten Tick? (Diagnose/Test) */
    bool hasPendingVisualizerRefresh() const noexcept { return visualizerDirty; }

    /**
     * Neuzeichnen-Anforderungen der Seite selbst (Diagnose/Test). `full` zaehlt
     * die ganze Seite (nur bei neuer Zustandsversion/erzwungenem Sync), `area`
     * Teilbereiche (Statuszeile, Transport). Kinder, die sich selbst zeichnen,
     * zaehlen nicht mit.
     */
    int fullRepaintRequestCount() const noexcept { return fullRepaintRequests; }
    int areaRepaintRequestCount() const noexcept { return areaRepaintRequests; }

private:
    void timerCallback() override;

    // --- SlotCard::Listener ------------------------------------------------
    void slotCardLoadRequested (int slot) override;
    void slotCardClearRequested (int slot) override;
    void slotCardChanged (int slot) override;

    void buildCards();
    void layoutCards();
    void layoutTransport();
    void chooseSampleForSlot (int slot);
    void toggleLoop();
    void updateToolbarLook();
    void triggerKick();

    /** Uebernimmt einen frischen KEY-Zustand in den Chip (zeichnet nur bei Aenderung neu). */
    void refreshKeyChip (const KeyStateHolder& fresh);

    /** Startet die Ablaufanzeige im Visualiser (bei Trigger/Play). */
    void pulseVisualizer();

    /** Gemeinsamer Kern von `syncFromProcessor()` (force) und `syncIfChanged()`. */
    bool syncImpl (bool force);

    /** Neuzeichnen der ganzen Seite bzw. eines Bereichs (zaehlt fuer die Diagnose). */
    void requestFullRepaint();
    void requestAreaRepaint (juce::Rectangle<int> area);

    /** Text der Statuszeile ohne Meldung: links Belegung, rechts Laenge und Latenz. */
    struct StatusSummary { juce::String left, right; };
    StatusSummary currentSummary() const;

    StatusSummary shownSummary;
    int fullRepaintRequests = 0;
    int areaRepaintRequests = 0;

    /** Zustandsversion beim letzten Lesen (nur gueltig, wenn `hasSynced`) und zuletzt angezeigtes Host-Tempo. */
    std::uint32_t syncedVersion = 0;
    bool          hasSynced     = false;
    double        shownHostBpm  = 0.0;

    juce::Rectangle<int> transportArea;
    juce::Rectangle<int> visualizerArea;
    juce::Rectangle<int> statusArea;
    juce::Rectangle<int> sidebarArea;
    juce::Rectangle<int> gridArea;

    PluginProcessor& proc;

    std::unique_ptr<KickVisualizer> vis;

    juce::Viewport  viewport;
    juce::Component cardHolder;
    std::vector<std::unique_ptr<SlotCard>> cards;

    ui::IconButton playButton  { ui::icons::Glyph::play, "PLAY", ui::IconButton::Style::filled };
    ui::IconButton loopButton  { ui::icons::Glyph::loop, "LOOP", ui::IconButton::Style::outline };
    ui::IconButton demoButton  { ui::icons::Glyph::dice, "DEMO KICK", ui::IconButton::Style::outline };
    ui::IconButton dragButton  { ui::icons::Glyph::download, "EXPORT", ui::IconButton::Style::outline };
    ui::IconButton viewButton  { ui::icons::Glyph::waveform, "PARTS", ui::IconButton::Style::outline };

    /** Linke Style-Sidebar (B-82) und KEY-Chip im Transport (B-122). */
    std::unique_ptr<StyleSidebar>   sidebar;
    std::unique_ptr<KeyStateHolder> keyHolder;
    std::unique_ptr<KeyChip>        keyChip;

    /** Zaehler der ROLL-Aufrufe (Anzeige in der Sidebar). */
    int rollCounter = 0;

    ValueBar bpmBar;
    ValueBar masterBar;

    juce::String statusText;
    bool         statusIsError = false;

    /** Zeitpunkt der letzten Statusmeldung (die Zeile raeumt sich selbst). */
    double statusSetMs = 0.0;

    /** M18: Visualiser neu lesen, sobald der Timer tickt. */
    bool visualizerDirty = false;

    bool   loopEnabled = false;
    double lastTriggerMs = 0.0;
    int    refreshRateHz = 8;

    /** Datei-Dialog (nur einer gleichzeitig; JUCE-Vertrag). */
    std::unique_ptr<juce::FileChooser> chooser;
    int                                pendingLoadSlot = -1;

    /** Feiner Timer nur fuer die Ablaufanzeige des Visualisers. */
    std::unique_ptr<juce::Timer> playheadTimer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KickPage)
};

} // namespace bfka
