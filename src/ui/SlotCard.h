#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

#include "core/KickState.h"
#include "core/ParameterRegistry.h"
#include "ui/IconButton.h"

namespace bfka
{

class PluginProcessor;

/**
 * Karte eines Kick-Slots (Ticket B-86, neu gestaltet in B-160).
 *
 * Aufbau von oben nach unten:
 *  - **Rollenband**: Rollenname, Pegel in dB, dezente Huellkurve im Hintergrund
 *    und ein Schalter fuer die zweite Seite.
 *  - **Namenszeile**: Sample-Name, LOAD- und Loeschen-Knopf.
 *  - **Reglerflaeche**: Seite 1 zeigt VOL / PITCH / STRETCH, Seite 2 zeigt
 *    TRIM START / TRIM END / FADE IN / FADE OUT.
 *  - **Fahnenzeile**: LOCK, MUTE, SOLO, KEY-TRACK, LOESCHEN als Icon-Knoepfe.
 *
 * Warum zwei Seiten: sieben gleich gewichtete Regler auf einer 165 px breiten
 * Karte waren der Hauptgrund fuer die Unuebersichtlichkeit. Die drei Regler,
 * die man beim Bauen staendig anfasst, stehen jetzt allein; die Feinarbeit
 * (Trims, Fades) liegt eine Ebene tiefer und ist ueber den Schalter im
 * Rollenband erreichbar.
 *
 * Die Karte ist keine zweite Wahrheit: Parameter liegen im APVTS, Rolle/Sperre/
 * KEY-TRACK und der Sample-Verweis im `extraState` des Prozessors. `refresh()`
 * liest beides; jede Aenderung geht sofort an den Prozessor.
 *
 * Threading: nur Message-Thread.
 */
class SlotCard final : public juce::Component
{
public:
    /** Rueckmeldungen an die Seite. */
    class Listener
    {
    public:
        virtual ~Listener() = default;

        /** "LOAD" gedrueckt: Datei-Dialog oeffnen. */
        virtual void slotCardLoadRequested (int slot) = 0;

        /** "X" gedrueckt: Slot leeren. */
        virtual void slotCardClearRequested (int slot) = 0;

        /** Der Slot hat sich geaendert (Statuszeile/Visualiser nachziehen). */
        virtual void slotCardChanged (int slot) = 0;
    };

    SlotCard (PluginProcessor& processor, int slot, Listener& owner);
    ~SlotCard() override;

    /** Hoehe, die `resized()` erwartet. */
    static constexpr int kPreferredHeight = 174;

    void paint (juce::Graphics& g) override;
    void resized() override;

    /** Liest Rolle, Sample-Name, Sperren und Parameter aus dem Zustand. */
    void refresh (const KickState& state);

    int  slotIndex() const noexcept { return slotIndex_; }
    bool hasSample() const noexcept { return stateHasSample; }

    // --- Seiten (Reglerflaeche) -------------------------------------------
    int  pageCount() const noexcept { return 2; }
    int  currentPage() const noexcept { return page; }
    void setPage (int newPage);

private:
    void buildControls();
    void refreshFlags (const KickState& state);
    void refreshKnobs();
    void writeParam (const ParamDesc& desc, double normalised);

    /** Ende eines Reglerzugs: einmal voll uebernehmen (Pre-Render) und Undo-Schritt schliessen. */
    void finishDrag();

    void paintBand (juce::Graphics& g, juce::Rectangle<int> area) const;
    void paintKnobs (juce::Graphics& g) const;

    /** "PUNCH", "RUMBLE", ... oder "SLOT 3" fuer einen leeren Slot. */
    juce::String bandLabel() const;

    /** Eine Regler-Zelle: Slider, Beschreibung und die zuletzt gemalte Flaeche. */
    struct Knob
    {
        std::unique_ptr<juce::Slider> slider;
        const ParamDesc* desc = nullptr;
        juce::Rectangle<int> area;
        bool primary = true;      ///< grosse Reihe (Seite 1) oder Detailreihe
    };

    PluginProcessor& proc;
    Listener&        cardOwner;
    int              slotIndex_ = 0;

    // --- Anzeige-Zustand (aus refresh()) ----------------------------------
    bool         stateHasSample = false;
    juce::String sampleName;
    Role         role = Role::none;
    bool         locked = false;
    bool         keyTracked = false;
    bool         muted = false;
    bool         soloed = false;
    double       sampleLength = 0.0;
    juce::String detailText;

    /** Anzeige-Wert des Pegels (dB) und normiert fuer die Huellkurve. */
    float volumeDb = 0.0f;

    juce::Rectangle<int> bandArea;
    juce::Rectangle<int> nameArea;
    juce::Rectangle<int> knobArea;
    juce::Rectangle<int> flagsArea;

    ui::IconButton pageButton { ui::icons::Glyph::chevronDown };
    ui::IconButton loadButton { ui::icons::Glyph::folder };
    ui::IconButton clearButton { ui::icons::Glyph::trash };

    ui::IconButton lockFlag  { ui::icons::Glyph::lock, {}, ui::IconButton::Style::bare };
    ui::IconButton muteFlag  { ui::icons::Glyph::power, {}, ui::IconButton::Style::bare };
    ui::IconButton soloFlag  { ui::icons::Glyph::headphones, {}, ui::IconButton::Style::bare };
    ui::IconButton keyFlag   { ui::icons::Glyph::keyboard, {}, ui::IconButton::Style::bare };

    std::vector<Knob> knobs;

    /** 0 = VOL/PITCH/STRETCH, 1 = TRIM/FADE. */
    int page = 0;

    // --- Reglerzug (H1/M18) ------------------------------------------------
    bool dragging = false;          ///< ein Slider ist gerade gegriffen
    bool preRenderPending = false;  ///< im Zug wurde ohne Vorab-Rendering geschrieben
    bool undoEditOpen = false;      ///< `beginStateEdit()` ist offen

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SlotCard)
};

} // namespace bfka
