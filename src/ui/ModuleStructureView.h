#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

#include "plugin/PluginProcessor.h"
#include "ui/Accessibility.h"

namespace bfka
{

/**
 * Struktur-Editor einer Modulkarte (Ticket B-92).
 *
 * Ein Struktur-Editor zeigt und bearbeitet, was **nicht** als Skalarparam
 * existiert: Crossover-Grenzen, EQ-/Decay-Kurven, IR-Pfad, Bandknoten. Er
 * schreibt immer zuerst in das Modul (live) und ruft danach
 * `PluginProcessor::writeBackModuleStates()`, damit der Zustand mitkommt.
 *
 * Der Rahmen (Titel, Flaeche, Raster) wird hier gezeichnet; die Unterklasse
 * fuellt nur `paintContent()` und reagiert auf Maus/Timer.
 *
 * Threading: nur Message-Thread (`refresh()` kommt vom Timer der FX-Seite).
 */
class ModuleStructureView : public juce::Component
{
public:
    ModuleStructureView (PluginProcessor& processor, int slotIndex);
    ~ModuleStructureView() override;

    /** Vom Timer der Seite aufgerufen (ca. 15 Hz). */
    virtual void refresh() {}

    /** Mausrad-Ticks innerhalb dieser Zeit sind ein Undo-Schritt (ms). */
    static constexpr int wheelCoalesceMs = 300;

    /** Schliesst einen offenen Mausrad-Undo-Schritt sofort (sonst nach `wheelCoalesceMs`; auch fuer Tests). */
    void closeWheelEdit();

    /** Der Kettenplatz kann sich nach einem Rebuild geaendert haben. */
    int  slot() const noexcept { return moduleSlot; }

    /** N37: Anzahl der Knoten-Slider-Stellvertreter (Diagnose/Test). */
    int nodeAccessorCount() const noexcept { return (int) nodeAccessors.size(); }

    void setSlot (int newSlot) noexcept { moduleSlot = newSlot; }

    /** Standardhoehe dieser Ansicht (Karte fragt danach). */
    virtual int preferredHeight() const = 0;

    void paint (juce::Graphics& g) override;

protected:
    /** Zeichnet den Inhalt innerhalb von `contentArea` (ohne Rahmen). */
    virtual void paintContent (juce::Graphics& g, juce::Rectangle<int> contentArea) = 0;

    /** Flaeche im Look des Themas mit Beschriftung oben links. */
    static void paintTitle (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& text);

    // --- Parameter-Zugriff in Anzeige-Einheiten ---------------------------

    /** Index des Parameters `id` im Modul an diesem Kettenplatz (-1 = unbekannt). */
    int   findParamIndex (const juce::String& id) const;
    /** Aktueller Wert in Anzeige-Einheiten (0, wenn unbekannt). */
    float getParamValue (const juce::String& id) const;
    /** Setzt einen Parameter live (ohne Rebuild) und schreibt ihn in den Zustand. */
    void  setParamValue (const juce::String& id, float value);
    /**
     * Wie `setParamValue`, aber fuer Zuege (Audit H1/M18, FX-Seite): oeffnet beim
     * ersten Schritt den Undo-Schritt der Geste und schreibt nur live in Modul,
     * Kette und Host-Proxy. Der Ketten-Zustand folgt einmal in `endUndoGesture()`.
     */
    void  setParamValueLive (const juce::String& id, float value, const juce::String& undoName);

    // --- Undo-Geste und verzoegerter Writeback (N26/N36) ---------------------

    /**
     * Oeffnet (idempotent) den Undo-Schritt einer Geste. Wird beim ersten
     * tatsaechlichen Aenderungsschritt gerufen, damit ein blosser Klick ohne
     * Bewegung keinen leeren Schritt hinterlaesst. Eine Geste = ein Schritt.
     */
    void beginUndoGesture (const juce::String& name);
    /** Schreibt live geaenderte Parameter einmal in den Zustand und schliesst den Undo-Schritt. */
    void endUndoGesture();
    /**
     * Mausrad-Tick: oeffnet (einmal) den Undo-Schritt und startet die Frist neu; Ticks
     * mit demselben `key` (z. B. Band) innerhalb `wheelCoalesceMs` sind ein Schritt.
     * Ein anderer `key` oder `closeWheelEdit()` (naechste andere Aktion) schliesst ihn.
     * Danach den Wert mit `setParamValueLive()` schreiben.
     */
    void touchWheelEdit (const juce::String& undoName, int key);
    /** Struktur wurde im Modul geaendert, der Ketten-Zustand hinkt hinterher. */
    void markStructureDirty() noexcept { structureDirty = true; }
    /** Schreibt die Modul-Zustaende in die Kette, falls etwas ansteht. */
    void flushStructureWriteBack();

    // --- Barrierefreiheit (N37) ----------------------------------------------

    /**
     * Legt einen unsichtbaren Slider-Stellvertreter fuer den Modul-Parameter
     * `paramId` an (Bereich aus dem Parameter-Descriptor). Schreiben geht ueber
     * `setParamValue`, danach `refresh()` + `repaint()`. `clampValue` darf den
     * Wert zusaetzlich begrenzen (z. B. Crossover x1 < x2).
     */
    ui::AccessibleValueArea& addParamAccessor (const juce::String& title,
                                               const juce::String& paramId,
                                               const juce::String& unit = {},
                                               bool logScale = false,
                                               std::function<double (double)> clampValue = {});

    /**
     * Knoten-Editoren (Werte nicht als Skalarparam): je Knoten liefert `makeSpecs`
     * die Slider-Specs (einer je bearbeitbarem Wert). Die Stellvertreter werden nur
     * neu aufgebaut, wenn sich die Knotenzahl aendert. Schreiben soll im `set` ueber
     * denselben Pfad wie die Maus laufen (Undo, Modul, Writeback).
     */
    using NodeSpecMaker = std::function<std::vector<ui::AccessibleValueArea::Spec> (int node)>;
    void syncNodeAccessors (int nodeCount, const NodeSpecMaker& makeSpecs);

    /** Setzt die Grenzen der Knoten-Stellvertreter (Knoten, Wert-Slot) -> Rechteck. */
    void placeNodeAccessors (const std::function<juce::Rectangle<int> (int node, int slot)>& boundsFor);


    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    /** Modulzeiger als `T*` (nullptr, wenn der Platz leer/falscher Typ ist). */
    template <typename T>
    T* moduleAs() const
    {
        return dynamic_cast<T*> (proc.getModule (moduleSlot));
    }

    PluginProcessor& proc;
    int              moduleSlot = 0;

private:
    bool undoGestureOpen = false;
    bool structureDirty  = false;
    bool paramEditsPending = false;   ///< `setParamValueLive` wartet auf den Commit

    struct WheelTimer final : juce::Timer
    {
        void timerCallback() override
        {
            stopTimer();

            if (onTimeout)
                onTimeout();
        }

        std::function<void()> onTimeout;
    };

    bool       wheelEditOpen = false;   ///< der offene Undo-Schritt gehoert einem Mausrad-Schub
    int        wheelKey      = -1;
    WheelTimer wheelTimer;

    std::vector<std::unique_ptr<ui::AccessibleValueArea>> accessors;

    struct NodeProxy
    {
        int node = 0;
        int slot = 0;
        std::unique_ptr<ui::AccessibleValueArea> area;
    };

    std::vector<NodeProxy> nodeAccessors;
    int nodeAccessorNodes = -1;
};

/**
 * Erzeugt den passenden Struktur-Editor fuer einen Kettenplatz.
 *
 * @returns `nullptr` fuer Module ohne Struktur (die Karte zeigt dann nur
 *          Parameter und Wellenform).
 */
std::unique_ptr<ModuleStructureView> createStructureView (PluginProcessor& processor, int slotIndex);

} // namespace bfka
