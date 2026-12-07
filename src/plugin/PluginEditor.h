#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <memory>

#include "ui/IconButton.h"

namespace bfka
{

class PluginProcessor;
class FxPage;
class KickPage;
class OverlayHost;
class Prefs;
class PresetManager;

namespace ui { class BrandLookAndFeel; }

/**
 * Editor des Plugins (Ticket B-160: Neubau der Oberflaeche).
 *
 * Aufbau:
 *  - **Kopfleiste** (64 px): Logo-Kachel, Wortmarke, Seiten-Tabs (KICK/FX),
 *    Preset-Leiste mit Zurueck/Weiter und einen Satz gleichbleibender
 *    Zielknoepfe (LIBRARY, PRESETS, GEAR).
 *  - **Inhalt**: `KickPage` oder `FxPage`, je nach Tab.
 *  - **Fusszeile** (26 px): Markenzeile links, Version und letzte MIDI-Note
 *    rechts.
 *
 * Die Kopfleiste ist der einzige Ort, an dem Navigation passiert - vorher lagen
 * Seiten-Tabs, Overlay-Knoepfe und Statuszeile ohne Hierarchie nebeneinander.
 *
 * Der Editor haelt nur den Rahmen; Zustand lesen und schreiben die Seiten.
 */
class PluginEditor final : public juce::AudioProcessorEditor,
                           private juce::ChangeListener,
                           private juce::Timer
{
public:
    explicit PluginEditor (PluginProcessor& processor);
    ~PluginEditor() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

    /** Strg+Z / Strg+Shift+Z (B-15). */
    bool keyPressed (const juce::KeyPress& key) override;

    /** Die KICK-Seite (Diagnose/Test); immer vorhanden. */
    KickPage* kickPage() const noexcept { return kickPageComponent.get(); }

    /** Die FX-Seite (Diagnose/Test); immer vorhanden. */
    FxPage* fxPage() const noexcept { return fxPageComponent.get(); }

    /** Overlay-Host ueber den Seiten (Diagnose/Test); immer vorhanden. */
    OverlayHost* overlayHost() const noexcept { return overlayHostComponent.get(); }

    /** Oeffnet das Library-Overlay (B-100). */
    void openLibrary();
    /**
     * N29: Doppelklick/Enter in der Library. `payload` ist der Pfad eines
     * Presets; es wird geladen (ein Undo-Schritt), danach schliesst das
     * Overlay (asynchron, der Aufruf kommt aus dessen eigener Liste).
     * @returns true, wenn das Preset geladen wurde.
     */
    bool activateLibraryItem (const juce::String& payload);

    /** Oeffnet das Settings-Overlay (B-101). */
    void openSettings();
    /** Oeffnet den Preset-Manager (B-102). */
    void openPresetManager();

    /** Designmasse des Editors (Fenster-Resize bleibt in diesem Bereich). */
    static constexpr int kDefaultWidth  = 1280;
    static constexpr int kDefaultHeight = 840;
    static constexpr int kMinWidth      = 1100;
    static constexpr int kMinHeight     = 700;

private:
    void timerCallback() override;

    /** N27: der Prozessor hat Kette/Parameter ausgetauscht (Host-Recall, Preset, Undo). */
    void changeListenerCallback (juce::ChangeBroadcaster* source) override;

    void showPage (bool showFxPage);
    void layoutHeader();

    /** Preset-Leiste: Name links, Zurueck/Weiter/Speichern rechts. */
    void refreshPresetStrip();
    void stepPreset (int delta);

    PluginProcessor& proc;

    /** Anzeige der Kopfleiste (in resized() berechnet, in paint() benutzt). */
    juce::Rectangle<int> headerArea;
    juce::Rectangle<int> logoTileArea;
    juce::Rectangle<int> wordmarkArea;
    juce::Rectangle<int> contentArea;
    juce::Rectangle<int> footerArea;

    juce::TextButton kickTabButton { "KICK" };
    juce::TextButton fxTabButton   { "FX" };

    ui::IconButton libraryButton { ui::icons::Glyph::library, "LIBRARY" };
    ui::IconButton gearButton    { ui::icons::Glyph::gear, "SETUP" };
    ui::IconButton presetsButton { ui::icons::Glyph::folder, "PRESETS" };

    /** Preset-Leiste in der Mitte der Kopfzeile. */
    ui::IconButton previousPresetButton { ui::icons::Glyph::chevronLeft };
    ui::IconButton nextPresetButton     { ui::icons::Glyph::chevronRight };
    ui::IconButton presetNameButton     { ui::icons::Glyph::chevronDown };

    juce::Label noteLabel;
    juce::Label versionLabel;

    std::unique_ptr<KickPage> kickPageComponent;
    std::unique_ptr<FxPage>   fxPageComponent;

    /** Overlay-Stapel ueber den Seiten und seine Datenquellen. */
    std::unique_ptr<OverlayHost>   overlayHostComponent;
    std::unique_ptr<Prefs>         prefs;
    std::unique_ptr<PresetManager> presetManager;

    /** Index in der Preset-Liste (-1: kein Preset geladen). */
    int presetIndex = -1;

    /** Zuletzt angezeigter Preset-Name (Aenderungserkennung im Timer). */
    juce::String lastShownPresetName;

    bool fxPageVisible = false;

    /** Der LookAndFeel gehoert dem Prozess; der Editor haengt ihn nur ein. */
    ui::BrandLookAndFeel* lookAndFeel = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginEditor)
};

} // namespace bfka
