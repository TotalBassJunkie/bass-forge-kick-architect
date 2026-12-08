#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

#include "fx/FxModule.h"

namespace bfka
{

class PluginProcessor;
class ModuleStructureView;

/**
 * Eine Karte des FX-Racks (Tickets B-90/B-91).
 *
 * Aufbau von oben nach unten:
 *  - Kopf: Modulname + Typ-String, Power, HOCH/RUNTER, Duplicate, X,
 *  - MIX und OUT GAIN (gehen an die Ketten-Engine **und** in den Zustand),
 *  - optionaler Struktur-Editor (`ModuleStructureView`, Step 3),
 *  - Wellenform vor/nach dem Modul (`FxChainProcessor::displayFor`),
 *  - Parameter-Raster: ein Rotary je `FxParamDesc` in Anzeige-Einheiten.
 *
 * Der Kartenslot ist nur so lange gueltig, wie die Seite die Karten nicht neu
 * baut; bei jeder Struktur-Aenderung (Add/Remove/Move/Duplicate/Preset) baut
 * `FxPage` alle Karten neu.
 */
class ModuleCard final : public juce::Component
{
public:
    /** Rueckrufe der Karte an die Seite (Struktur-Aenderungen). */
    struct Listener
    {
        virtual ~Listener() = default;

        virtual void moduleCardMoveRequested (int slot, int delta) = 0;
        virtual void moduleCardDuplicateRequested (int slot) = 0;
        virtual void moduleCardRemoveRequested (int slot) = 0;
    };

    ModuleCard (PluginProcessor& processor, int slot, Listener& owner);
    ~ModuleCard() override;

    /** Vom Timer der Seite (ca. 15 Hz): Anzeige, Werte, Struktur. */
    void refresh();

    int  preferredHeight() const;
    int  slot() const noexcept { return moduleSlot; }

    /** Regler je Seite (B-151). */
    static constexpr int paramsPerPage = 12;

    /** Anzahl der Regler-Seiten; mindestens 1. */
    int pageCount() const;

    /** Aktuelle Seite (0-basiert). */
    int currentPage() const noexcept { return pageIndex; }

    /** Wechselt die Seite; der Index wird auf [0, pageCount()-1] geklemmt. */
    void setPage (int pageIndex);

    void paint (juce::Graphics& g) override;
    void resized() override;

    /** Mausrad-Ticks innerhalb dieser Zeit sind ein Undo-Schritt (ms). */
    static constexpr int wheelCoalesceMs = 300;

    /** Schliesst einen offenen Rad-Schritt sofort (sonst nach `wheelCoalesceMs`; auch fuer Tests). */
    void finishPendingEdit() { closeEdit(); }

private:
    void buildControls();

    /**
     * Audit H1/M18 (FX-Seite): Ein Reglerzug ist EINE Aenderung. Im Zug gehen
     * Parameter, MIX und OUT GAIN nur live in Modul, Kette und Host-Proxy; die
     * Kette wird einmal am Zugende in den Zustand geschrieben und der Zug ist
     * genau ein Undo-Schritt. Tippen, Mausrad und Tastatur schreiben je Aenderung.
     */
    enum class Edit { param, mix, out };

    /** Slider, der Mausrad-Ticks vor/nach der Basisklasse meldet (Undo-Zusammenfassung). */
    struct FxSlider final : juce::Slider
    {
        void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
        {
            if (onWheelBegin) onWheelBegin();
            juce::Slider::mouseWheelMove (event, wheel);
            if (onWheelEnd) onWheelEnd();
        }

        std::function<void()> onWheelBegin, onWheelEnd;
    };

    struct EditTimer final : juce::Timer
    {
        void timerCallback() override
        {
            stopTimer();

            if (onTimeout)
                onTimeout();
        }

        std::function<void()> onTimeout;
    };

    void writeValue (Edit what, int index, double value);
    void finishDrag();
    /** Schreibt live geaenderte Werte einmal in den Zustand und schliesst den Undo-Schritt. */
    void closeEdit();
    void hookDrag (FxSlider& slider);
    void updatePowerLook();
    void paintDisplay (juce::Graphics& g, juce::Rectangle<int> area);
    void paintKnobLabels (juce::Graphics& g);

    /** Blendet die Regler ein, die zur aktuellen Seite gehoeren (B-151). */
    void applyPageVisibility();

    /** Beschriftet und sperrt die Seitensteuerung passend zur Seite (B-151). */
    void updatePageControls();

    PluginProcessor& proc;
    Listener&        cardOwner;
    int              moduleSlot = 0;

    juce::String cardTitle;
    juce::String typeString;
    std::vector<FxParamDesc> descriptors;

    std::unique_ptr<ModuleStructureView> structureView;

    juce::TextButton powerButton;
    juce::TextButton upButton;
    juce::TextButton downButton;
    juce::TextButton duplicateButton;
    juce::TextButton removeButton;

    // Seitensteuerung fuer Module mit vielen Parametern (B-151).
    juce::TextButton prevPageButton { "PREV" };
    juce::TextButton nextPageButton { "NEXT" };
    juce::Label      pageLabel;
    int              pageIndex = 0;

    FxSlider mixSlider;
    FxSlider outSlider;
    juce::Label  mixLabel;
    juce::Label  outLabel;

    std::vector<std::unique_ptr<juce::Slider>> knobs;

    bool dragging      = false;   ///< ein Reglerzug laeuft
    bool wheeling      = false;   ///< ein Mausrad-Tick laeuft gerade durch den Slider
    bool undoEditOpen  = false;   ///< `beginStateEdit()` ist offen
    const juce::Slider* wheelOwner = nullptr;   ///< Regler des offenen Rad-Schritts
    EditTimer wheelTimer;

    /** Layout der Parameter-Zellen aus `resized()` (fuer die Namen im Kopf). */
    std::vector<juce::Rectangle<int>> knobAreas;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ModuleCard)
};

} // namespace bfka
