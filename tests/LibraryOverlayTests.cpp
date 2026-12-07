// B-100 - Tests fuer das Library-Overlay.
#include <catch2/catch_test_macros.hpp>

#include <array>

#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "core/PresetIO.h"
#include "core/KickState.h"
#include "plugin/PluginEditor.h"
#include "plugin/PluginProcessor.h"
#include "ui/overlays/DialogHost.h"
#include "ui/overlays/LibraryOverlay.h"

using bfka::LibraryItem;
using bfka::LibraryOverlay;
using Tab = bfka::LibraryOverlay::Tab;

namespace
{
    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };
} // namespace

TEST_CASE ("Library: Tabs und Filter", "[ui][library]")
{
    JuceGuiScope scope;
    LibraryOverlay o;

    o.setItems (Tab::presets, { { "Rumble 150", "punch+rumble", "a" },
                               { "Techno Kick", "punch", "b" } });
    o.setItems (Tab::sounds, { { "Punch 01", "PUN-TEC", "c" } });

    REQUIRE (o.tab() == Tab::presets);
    REQUIRE (o.visibleCount() == 2);

    o.setTab (Tab::sounds);
    REQUIRE (o.visibleCount() == 1);
}

TEST_CASE ("Library: Suche filtert", "[ui][library]")
{
    JuceGuiScope scope;
    LibraryOverlay o;

    o.setItems (Tab::presets, { { "Rumble 150", "punch+rumble", "a" },
                               { "Techno Kick", "punch", "b" } });

    o.setSearchText ("rumble");
    REQUIRE (o.visibleCount() == 1);
    REQUIRE (o.visibleName (0) == "Rumble 150");

    o.setSearchText ("");
    REQUIRE (o.visibleCount() == 2);
}

TEST_CASE ("Library: Vorschau folgt der Auswahl", "[ui][library]")
{
    JuceGuiScope scope;
    LibraryOverlay o;

    o.setItems (Tab::presets, { { "Rumble 150", "punch+rumble", "a" },
                               { "Techno Kick", "punch", "b" } });

    REQUIRE (o.previewText() == "punch+rumble");
}

TEST_CASE ("Library: Favorit umschalten", "[ui][library]")
{
    JuceGuiScope scope;
    LibraryOverlay o;

    o.setItems (Tab::presets, { { "Rumble 150", "punch+rumble", "a" },
                               { "Techno Kick", "punch", "b" } });

    REQUIRE_FALSE (o.isFavourite (0));
    o.toggleFavourite (0);
    REQUIRE (o.isFavourite (0));
    o.toggleFavourite (0);
    REQUIRE_FALSE (o.isFavourite (0));
}

TEST_CASE ("Library: Escape meldet Schliessen", "[ui][library]")
{
    JuceGuiScope scope;
    LibraryOverlay o;

    int closed = 0;
    o.onCloseRequested = [&] { ++closed; };

    REQUIRE (o.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    REQUIRE (closed == 1);
}

TEST_CASE ("Library: rendert", "[ui][library]")
{
    JuceGuiScope scope;
    LibraryOverlay o;

    o.setItems (Tab::presets, { { "Rumble 150", "punch+rumble", "a" } });
    o.setSize (900, 600);

    juce::Image image (juce::Image::ARGB, 900, 600, true);
    juce::Graphics g (image);

    o.paintEntireComponent (g, true);
}

TEST_CASE ("Library: Doppelklick feuert onItemActivated (N29)", "[ui][library][n29]")
{
    JuceGuiScope scope;
    LibraryOverlay o;

    o.setItems (Tab::presets, { { "Rumble 150", "punch+rumble", "pfad-a" },
                                { "Zaag",       "saw",          "pfad-b" } });

    juce::StringArray activated;
    o.onItemActivated = [&activated] (const juce::String& payload) { activated.add (payload); };

    o.activateItem (1);
    REQUIRE (activated.size() == 1);
    CHECK (activated[0] == "pfad-b");

    // Ausserhalb des Bereichs und ohne Auswahl passiert nichts.
    o.activateItem (-1);
    o.activateItem (7);
    CHECK (activated.size() == 1);

    // Enter aktiviert die Auswahl.
    CHECK (o.keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    CHECK (activated.size() == 2);
}

TEST_CASE ("Editor: Library-Doppelklick laedt das Preset und schliesst das Overlay (N29)",
           "[ui][library][n29]")
{
    JuceGuiScope scope;

    const auto directory = juce::File::getSpecialLocation (juce::File::tempDirectory)
                               .getChildFile ("bfka-n29-" + juce::String (juce::Random::getSystemRandom().nextInt()));
    directory.createDirectory();
    const auto presetFile = directory.getChildFile ("n29.bfkapreset");

    {
        bfka::PluginProcessor source;
        source.prepareToPlay (48000.0, 128);

        bfka::FxChain chain;
        chain.modules.push_back ([] { bfka::FxModuleState m; m.type = "mseq"; m.mix = 1.0f; m.outGain = 1.0f; return m; }());
        chain.modules.push_back ([] { bfka::FxModuleState m; m.type = "dynEq"; m.mix = 1.0f; m.outGain = 1.0f; return m; }());
        source.setFxChain (chain);

        bfka::PresetInfo info;
        info.name = "N29";
        juce::String error;
        REQUIRE (source.savePreset (presetFile, info, error));
    }

    bfka::PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    REQUIRE (proc.getFxChain().modules.empty());

    bfka::PluginEditor editor (proc);
    editor.openLibrary();
    REQUIRE (editor.overlayHost()->depth() == 1);

    REQUIRE (editor.activateLibraryItem (presetFile.getFullPathName()));
    CHECK (proc.getFxChain().modules.size() == 2);
    CHECK (proc.canUndo());

    // Das Overlay schliesst asynchron.
    juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
    CHECK (editor.overlayHost()->depth() == 0);

    // Unbekannte Datei: kein Laden, Overlay bleibt.
    editor.openLibrary();
    CHECK_FALSE (editor.activateLibraryItem (directory.getChildFile ("fehlt.bfkapreset").getFullPathName()));
    CHECK (editor.overlayHost()->depth() == 1);

    directory.deleteRecursively();
}
