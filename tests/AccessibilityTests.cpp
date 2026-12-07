#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

#include "core/Prefs.h"
#include "plugin/PluginProcessor.h"
#include "ui/Accessibility.h"
#include "ui/ModuleStructureView.h"
#include "ui/editors/DynamicEqView.h"
#include "ui/editors/MultibandView.h"
#include "ui/overlays/AddPartOverlay.h"
#include "ui/overlays/DialogHost.h"
#include "ui/overlays/LibraryOverlay.h"
#include "ui/overlays/PresetManagerOverlay.h"
#include "ui/overlays/SettingsOverlay.h"

using namespace bfka;

// Audit N37: Editoren und Overlays sind fuer Screenreader benannte Gruppen;
// frei gezeichnete Griffe (Crossover, HP/LP, EQ-Knoten) sind Slider-Handler.
namespace
{
    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    FxModuleState makeModule (const juce::String& type)
    {
        FxModuleState state;
        state.type    = type;
        state.enabled = true;
        state.mix     = 1.0f;
        state.outGain = 1.0f;
        return state;
    }

    /**
     * `getAccessibilityHandler()` liefert nur fuer Komponenten in einem echten
     * Fenster etwas. Dieser Rahmen haengt eine Komponente in ein Desktop-Fenster
     * (unsichtbar, ohne Fokus) und raeumt danach wieder auf.
     */
    struct DesktopWindow
    {
        DesktopWindow()
        {
            window.setSize (640, 400);
            window.addToDesktop (juce::ComponentPeer::windowIsTemporary
                                 | juce::ComponentPeer::windowIgnoresKeyPresses);
        }

        ~DesktopWindow()
        {
            window.removeAllChildren();
            window.removeFromDesktop();
        }

        void add (juce::Component& child)
        {
            window.addAndMakeVisible (child);
            child.setBounds (window.getLocalBounds());
        }

        juce::Component window;
    };

    juce::Component* findByTitle (juce::Component& root, const juce::String& title)
    {
        if (root.getTitle() == title)
            return &root;

        for (auto* child : root.getChildren())
            if (auto* found = findByTitle (*child, title))
                return found;

        return nullptr;
    }

    void checkNamedGroup (juce::Component& component, bool expectKeyboardContainer)
    {
        INFO ("Titel '" << component.getTitle().toStdString() << "'");

        CHECK (component.getTitle().isNotEmpty());
        CHECK (component.getTitle().containsOnly (
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 /-"));

        auto* handler = component.getAccessibilityHandler();
        REQUIRE (handler != nullptr);
        CHECK (handler->getRole() == juce::AccessibilityRole::group);
        CHECK (component.isFocusContainer());
        CHECK (component.isKeyboardFocusContainer() == expectKeyboardContainer);
    }
} // namespace

TEST_CASE ("A11y: Struktur-Editoren sind benannte Gruppen", "[ui][a11y]")
{
    JuceGuiScope gui;
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    const juce::StringArray types { "ott", "reverb", "dynEq", "mseq", "shaper", "final" };

    for (const auto& type : types)
    {
        INFO ("Typ " << type);

        FxChain chain;
        chain.modules.push_back (makeModule (type));
        proc.setFxChain (chain);

        auto view = createStructureView (proc, 0);
        REQUIRE (view != nullptr);

        DesktopWindow host;
        REQUIRE (host.window.getPeer() != nullptr);
        host.add (*view);

        checkNamedGroup (*view, false);
        CHECK (view->getTitle() != "Module editor");   // jede Ansicht traegt einen eigenen Namen
    }
}

TEST_CASE ("A11y: Crossover-Griffe sind Slider mit Wert-Roundtrip", "[ui][a11y]")
{
    JuceGuiScope gui;
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("ott"));
    proc.setFxChain (chain);

    MultibandView view (proc, 0);
    DesktopWindow host;
    REQUIRE (host.window.getPeer() != nullptr);
    host.add (view);

    auto* x1 = findByTitle (view, "Crossover x1 (low/mid)");
    auto* x2 = findByTitle (view, "Crossover x2 (mid/high)");
    REQUIRE (x1 != nullptr);
    REQUIRE (x2 != nullptr);

    auto* handler = x1->getAccessibilityHandler();
    REQUIRE (handler != nullptr);
    CHECK (handler->getRole() == juce::AccessibilityRole::slider);

    auto* value = handler->getValueInterface();
    REQUIRE (value != nullptr);
    CHECK_FALSE (value->isReadOnly());

    const auto range = value->getRange();
    REQUIRE (range.isValid());
    CHECK (range.getMinimumValue() < range.getMaximumValue());

    // Schreiben ueber das Wert-Interface landet im Modulparameter ...
    value->setValue (200.0);
    CHECK (value->getCurrentValue() == Catch::Approx (200.0).margin (0.01));
    CHECK (value->getCurrentValueAsString().contains ("Hz"));

    // ... und ein Wert ausserhalb des Bereichs wird geklemmt.
    value->setValue (1.0e9);
    CHECK (value->getCurrentValue() <= range.getMaximumValue());

    // Das Modul sieht denselben Wert wie der Screenreader.
    const auto& descriptors = proc.getModule (0)->params();

    for (size_t i = 0; i < descriptors.size(); ++i)
        if (descriptors[i].id == "x1")
            CHECK ((double) proc.getModuleParam (0, (int) i) == Catch::Approx (value->getCurrentValue()).margin (0.01));

    // Crossover x2 bleibt ueber x1 (Klemmung wie beim Ziehen mit der Maus).
    value->setValue (200.0);
    auto* x2Value = x2->getAccessibilityHandler()->getValueInterface();
    REQUIRE (x2Value != nullptr);
    x2Value->setValue (1.0);
    CHECK (x2Value->getCurrentValue() >= 200.0 * 1.05 - 0.01);
}

TEST_CASE ("A11y: Dynamic-EQ-Griffe: HP, LP und Baender", "[ui][a11y]")
{
    JuceGuiScope gui;
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("dynEq"));
    proc.setFxChain (chain);

    DynamicEqView view (proc, 0);
    DesktopWindow host;
    REQUIRE (host.window.getPeer() != nullptr);
    host.add (view);

    for (const char* title : { "High-pass frequency", "Low-pass frequency", "Band 1 frequency",
                               "Band 1 gain", "Band 4 frequency", "Band 4 gain" })
    {
        INFO (title);
        auto* area = findByTitle (view, title);
        REQUIRE (area != nullptr);

        auto* handler = area->getAccessibilityHandler();
        REQUIRE (handler != nullptr);
        CHECK (handler->getRole() == juce::AccessibilityRole::slider);
        CHECK (handler->getValueInterface() != nullptr);
    }

    auto* gain = findByTitle (view, "Band 2 gain")->getAccessibilityHandler()->getValueInterface();
    REQUIRE (gain != nullptr);
    gain->setValue (-6.0);
    CHECK (gain->getCurrentValue() == Catch::Approx (-6.0).margin (0.01));
}

TEST_CASE ("A11y: Slider-Stellvertreter reagiert auf Pfeiltasten", "[ui][a11y]")
{
    JuceGuiScope gui;

    double stored = 100.0;

    ui::AccessibleValueArea::Spec spec;
    spec.title    = "Test value";
    spec.unit     = "Hz";
    spec.minValue = 20.0;
    spec.maxValue = 2000.0;
    spec.logScale = true;
    spec.get      = [&] { return stored; };
    spec.set      = [&] (double v) { stored = v; };

    ui::AccessibleValueArea area (spec);

    CHECK (area.getWantsKeyboardFocus());
    CHECK_FALSE (area.keyPressed (juce::KeyPress ('x')));

    CHECK (area.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (stored > 100.0);
    CHECK (stored < 110.0);

    CHECK (area.keyPressed (juce::KeyPress (juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier, 0)));
    CHECK (stored < 100.0);

    area.assignValue (1.0e6);
    CHECK (stored == Catch::Approx (2000.0));

    CHECK (area.valueText() == "2000 Hz");
}

TEST_CASE ("A11y: Slider-Stellvertreter laesst Ctrl/Alt+Pfeil durch", "[ui][a11y]")
{
    JuceGuiScope gui;

    double stored = 100.0;

    ui::AccessibleValueArea::Spec spec;
    spec.title    = "Test value";
    spec.minValue = 20.0;
    spec.maxValue = 2000.0;
    spec.get      = [&] { return stored; };
    spec.set      = [&] (double v) { stored = v; };

    ui::AccessibleValueArea area (spec);

    CHECK_FALSE (area.keyPressed (juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::commandModifier, 0)));
    CHECK_FALSE (area.keyPressed (juce::KeyPress (juce::KeyPress::leftKey, juce::ModifierKeys::altModifier, 0)));
    CHECK (stored == Catch::Approx (100.0));
}

TEST_CASE ("A11y: Overlays sind benannte Gruppen", "[ui][a11y][overlay]")
{
    JuceGuiScope gui;

    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("bfka-a11y-tests")
                             .getChildFile (juce::String (juce::Random::getSystemRandom().nextInt64()));
    tempDir.createDirectory();

    {
        Prefs prefs (tempDir.getChildFile ("prefs.json"));

        for (const auto* name : { "Alpha", "Beta" })
            tempDir.getChildFile (juce::String (name) + ".bfkapreset").replaceWithText ("preset");

        PresetManager manager (tempDir);

        AddPartOverlay    addPart;
        AddStyleOverlay   addStyle;
        LibraryOverlay    library;
        PresetManagerOverlay presets (manager);
        SettingsOverlay   settings (prefs);
        OverlayHost       overlayHost;

        DesktopWindow host;
        REQUIRE (host.window.getPeer() != nullptr);

        for (auto* component : std::initializer_list<juce::Component*> { &addPart, &addStyle, &library,
                                                                          &presets, &settings })
            host.add (*component);

        host.add (overlayHost);

        for (auto* component : std::initializer_list<juce::Component*> { &addPart, &addStyle, &library,
                                                                          &presets, &settings, &overlayHost })
            checkNamedGroup (*component, true);

        // Eingabefelder ohne sichtbaren Text haben einen Titel.
        CHECK (findByTitle (addStyle, "Style name") != nullptr);
        CHECK (findByTitle (addStyle, "Base style") != nullptr);
        CHECK (findByTitle (library, "Search library") != nullptr);
        CHECK (findByTitle (library, "Library entries") != nullptr);
        CHECK (findByTitle (presets, "Preset name") != nullptr);

        // Der Schliessen-Knopf des Hosts hat einen lesbaren Namen und einen Handler.
        auto* close = overlayHost.closeButton();
        REQUIRE (close != nullptr);
        CHECK (close->getTitle() == "Close dialog");
        CHECK (close->getWantsKeyboardFocus());
    }

    tempDir.deleteRecursively();
}

TEST_CASE ("A11y: Library-Overlay nimmt Tastaturfokus und schliesst mit Esc", "[ui][a11y][overlay]")
{
    JuceGuiScope gui;

    LibraryOverlay library;
    library.setItems (LibraryOverlay::Tab::presets, { { "Rumble 150", "punch", "a" },
                                                       { "Techno Kick", "punch", "b" } });

    DesktopWindow host;
    host.add (library);

    CHECK (library.getWantsKeyboardFocus());

    bool closed = false;
    library.onCloseRequested = [&] { closed = true; };

    CHECK (library.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (closed);
}
