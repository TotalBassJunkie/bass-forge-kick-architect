#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

#include "core/Prefs.h"
#include "fx/modules/ConvolverModule.h"
#include "fx/modules/KickShaperModule.h"
#include "fx/modules/MidSideEqModule.h"
#include "plugin/PluginProcessor.h"
#include "ui/Accessibility.h"
#include "ui/ModuleStructureView.h"
#include "ui/editors/ConvolverView.h"
#include "ui/editors/DynamicEqView.h"
#include "ui/editors/KickShaperView.h"
#include "ui/editors/MidSideEqView.h"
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

// ---------------------------------------------------------------------------
// N37 Rest: Kurven-/Knoten-Editoren und Listen-Overlays
// ---------------------------------------------------------------------------
namespace
{
    juce::AccessibilityValueInterface* valueOf (juce::Component& root, const juce::String& title)
    {
        auto* component = findByTitle (root, title);

        if (component == nullptr)
            return nullptr;

        auto* handler = component->getAccessibilityHandler();

        if (handler == nullptr || handler->getRole() != juce::AccessibilityRole::slider)
            return nullptr;

        return handler->getValueInterface();
    }

    juce::ValueTree makeBand (int kind, double freq, double gain, int ch)
    {
        juce::ValueTree band (juce::Identifier ("Band"));
        band.setProperty ("kind", kind, nullptr);
        band.setProperty ("f", freq, nullptr);
        band.setProperty ("q", 0.9, nullptr);
        band.setProperty ("g", gain, nullptr);
        band.setProperty ("dyn", 0.0, nullptr);
        band.setProperty ("ch", ch, nullptr);
        return band;
    }

    void setBands (PluginProcessor& proc, int count)
    {
        auto* module = dynamic_cast<MidSideEqModule*> (proc.getModule (0));
        REQUIRE (module != nullptr);

        juce::ValueTree tree (juce::Identifier ("Module"));

        for (int i = 0; i < count; ++i)
            tree.appendChild (makeBand (0, 100.0 * (i + 1), 0.0, i % 2), nullptr);

        module->setState (tree);
        proc.writeBackModuleStates();
    }

    double bandValue (PluginProcessor& proc, int index, const char* name)
    {
        auto* module = dynamic_cast<MidSideEqModule*> (proc.getModule (0));
        REQUIRE (module != nullptr);
        return (double) module->getState().getChild (index).getProperty (juce::Identifier (name));
    }
} // namespace

TEST_CASE ("A11y: Kick-Shaper-Huellkurve hat je Punktwert einen Slider, undo-faehig", "[ui][a11y][n37]")
{
    JuceGuiScope gui;
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("shaper"));
    proc.setFxChain (chain);

    auto* shaper = dynamic_cast<KickShaperModule*> (proc.getModule (0));
    REQUIRE (shaper != nullptr);
    shaper->setEnvelopePoints ({ { 0.0, 0.2, 0 }, { 0.4, 1.0, 0 }, { 1.0, 0.0, 0 } });
    proc.writeBackModuleStates();

    KickShaperView view (proc, 0);
    DesktopWindow host;
    REQUIRE (host.window.getPeer() != nullptr);
    host.add (view);

    REQUIRE (view.pointCount() == 3);
    CHECK (view.nodeAccessorCount() == 9);

    for (int n = 1; n <= 3; ++n)
        for (const char* what : { "position", "level", "segment type" })
            CHECK (valueOf (view, "Envelope point " + juce::String (n) + " " + what) != nullptr);

    // Fokusflaeche liegt um den Griff, nicht auf der ganzen Ansicht.
    auto* area = findByTitle (view, "Envelope point 2 level");
    REQUIRE (area != nullptr);
    CHECK (area->getWidth() < view.getWidth() / 2);
    CHECK (area->getBounds().contains (view.pointCentre (1)));

    auto currentModule = [&] { return dynamic_cast<KickShaperModule*> (proc.getModule (0)); };

    auto* position = valueOf (view, "Envelope point 2 position");
    auto* level    = valueOf (view, "Envelope point 2 level");
    auto* type     = valueOf (view, "Envelope point 2 segment type");
    REQUIRE (position != nullptr);
    REQUIRE (level != nullptr);
    REQUIRE (type != nullptr);

    REQUIRE_FALSE (proc.canUndo());

    position->setValue (0.6);
    CHECK (currentModule()->envelopePoints()[1].x == Catch::Approx (0.6));
    CHECK (proc.canUndo());

    // Nachbarn bleiben Grenzen (Reihenfolge sortiert).
    position->setValue (1.0);
    CHECK (currentModule()->envelopePoints()[1].x < currentModule()->envelopePoints()[2].x);

    level->setValue (0.5);
    CHECK (currentModule()->envelopePoints()[1].y == Catch::Approx (0.5));

    type->setValue (2.0);
    CHECK (currentModule()->envelopePoints()[1].t == 2);

    // Undo macht den letzten Schritt (Segmenttyp) rueckgaengig.
    REQUIRE (proc.undo());
    CHECK (currentModule()->envelopePoints()[1].t == 0);
    CHECK (currentModule()->envelopePoints()[1].y == Catch::Approx (0.5));
}

TEST_CASE ("A11y: Mid/Side-EQ-Baender haben Slider, Zahl folgt dem Zustand", "[ui][a11y][n37]")
{
    JuceGuiScope gui;
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("mseq"));
    proc.setFxChain (chain);
    setBands (proc, 3);

    MidSideEqView view (proc, 0);
    DesktopWindow host;
    REQUIRE (host.window.getPeer() != nullptr);
    host.add (view);

    REQUIRE (view.nodeCount() == 3);
    CHECK (view.nodeAccessorCount() == 12);

    for (int n = 1; n <= 3; ++n)
        for (const char* what : { "frequency", "gain", "Q", "type" })
            CHECK (valueOf (view, "Band " + juce::String (n) + " " + what) != nullptr);

    auto* freq = valueOf (view, "Band 2 frequency");
    auto* gain = valueOf (view, "Band 2 gain");
    auto* q    = valueOf (view, "Band 2 Q");
    auto* kind = valueOf (view, "Band 2 type");
    REQUIRE (freq != nullptr);
    REQUIRE (gain != nullptr);
    REQUIRE (q != nullptr);
    REQUIRE (kind != nullptr);

    REQUIRE_FALSE (proc.canUndo());

    freq->setValue (750.0);
    CHECK (bandValue (proc, 1, "f") == Catch::Approx (750.0));
    CHECK (proc.canUndo());

    gain->setValue (-6.0);
    CHECK (bandValue (proc, 1, "g") == Catch::Approx (-6.0));

    q->setValue (2.0);
    CHECK (bandValue (proc, 1, "q") == Catch::Approx (2.0));

    kind->setValue (5.0);
    CHECK ((int) bandValue (proc, 1, "kind") == 5);
    CHECK (kind->getCurrentValueAsString() == "5");

    REQUIRE (proc.undo());
    CHECK ((int) bandValue (proc, 1, "kind") == 0);
    CHECK (bandValue (proc, 1, "q") == Catch::Approx (2.0));

    // Aenderung der Bandzahl (Maus/Preset): die Slider folgen nach refresh().
    setBands (proc, 2);
    view.refresh();
    CHECK (view.nodeAccessorCount() == 8);
    CHECK (findByTitle (view, "Band 3 gain") == nullptr);
    CHECK (findByTitle (view, "Band 2 gain") != nullptr);
}

TEST_CASE ("A11y: Convolver-Kurven haben je Stuetzpunkt Slider, undo-faehig", "[ui][a11y][n37]")
{
    JuceGuiScope gui;
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("reverb"));
    proc.setFxChain (chain);

    ConvolverView view (proc, 0);
    DesktopWindow host;
    REQUIRE (host.window.getPeer() != nullptr);
    host.add (view);

    CHECK (view.nodeAccessorCount() == 22);

    for (int n = 1; n <= 11; ++n)
    {
        CHECK (valueOf (view, "EQ point " + juce::String (n) + " gain") != nullptr);
        CHECK (valueOf (view, "Decay point " + juce::String (n) + " factor") != nullptr);
    }

    const auto curveValue = [&] (const char* child, int index)
    {
        auto* module = dynamic_cast<ConvolverModule*> (proc.getModule (0));
        REQUIRE (module != nullptr);
        return (double) module->getState().getChildWithName (juce::Identifier (child))
                   .getChild (index).getProperty (juce::Identifier ("y"));
    };

    auto* eq    = valueOf (view, "EQ point 4 gain");
    auto* decay = valueOf (view, "Decay point 4 factor");
    REQUIRE (eq != nullptr);
    REQUIRE (decay != nullptr);

    const auto eqBefore    = curveValue ("Eq", 3);
    const auto decayBefore = curveValue ("Dc", 3);

    REQUIRE_FALSE (proc.canUndo());

    eq->setValue (6.0);
    CHECK (curveValue ("Eq", 3) == Catch::Approx (6.0).margin (0.01));
    CHECK (proc.canUndo());

    decay->setValue (1.5);
    CHECK (curveValue ("Dc", 3) == Catch::Approx (1.5).margin (0.01));

    decay->setValue (50.0);   // geklemmt auf den Bereich
    CHECK (decay->getCurrentValue() <= 2.0 + 1.0e-6);

    REQUIRE (proc.undo());
    REQUIRE (proc.undo());
    REQUIRE (proc.undo());
    CHECK (curveValue ("Eq", 3) == Catch::Approx (eqBefore).margin (0.01));
    CHECK (curveValue ("Dc", 3) == Catch::Approx (decayBefore).margin (0.01));
}

TEST_CASE ("A11y: Settings-Overlay: Abschnitte und Zeilen sind Listeneintraege", "[ui][a11y][overlay][n37]")
{
    JuceGuiScope gui;

    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("bfka-a11y-tests")
                             .getChildFile (juce::String (juce::Random::getSystemRandom().nextInt64()));
    tempDir.createDirectory();

    {
        Prefs prefs (tempDir.getChildFile ("prefs.json"));
        SettingsOverlay settings (prefs);

        const auto first  = Prefs::sections()[0];
        const auto second = Prefs::sections()[1];

        settings.setRows ({ { first,  "a11y.flag",  "Safe mode", "bool" },
                            { first,  "a11y.count", "Buffer size", "number" },
                            { second, "a11y.other", "Other row", "text" } });

        DesktopWindow host;
        REQUIRE (host.window.getPeer() != nullptr);
        host.add (settings);

        auto* sections = findByTitle (settings, "Settings sections");
        auto* rows     = findByTitle (settings, "Settings rows");
        REQUIRE (sections != nullptr);
        REQUIRE (rows != nullptr);
        CHECK (sections->getAccessibilityHandler()->getRole() == juce::AccessibilityRole::list);
        CHECK (rows->getAccessibilityHandler()->getRole() == juce::AccessibilityRole::list);

        auto* flag = findByTitle (settings, "Safe mode");
        auto* count = findByTitle (settings, "Buffer size");
        REQUIRE (flag != nullptr);
        REQUIRE (count != nullptr);
        CHECK (findByTitle (settings, "Other row") == nullptr);   // andere Sektion
        CHECK (flag->getAccessibilityHandler()->getRole() == juce::AccessibilityRole::listItem);
        CHECK (flag->getWidth() > 50);
        CHECK (flag->getHeight() < 60);

        // bool-Zeile: Hauptaktion schaltet um (Screenreader-"press" und Enter).
        CHECK (flag->getAccessibilityHandler()->getActions().contains (juce::AccessibilityActionType::press));
        CHECK_FALSE (count->getAccessibilityHandler()->getActions().contains (juce::AccessibilityActionType::press));
        CHECK_FALSE ((bool) settings.rowValue (0));
        CHECK_FALSE (flag->getAccessibilityHandler()->getCurrentState().isChecked());

        CHECK (flag->getAccessibilityHandler()->getActions().invoke (juce::AccessibilityActionType::press));
        CHECK ((bool) settings.rowValue (0));
        CHECK (flag->getAccessibilityHandler()->getCurrentState().isChecked());

        CHECK (flag->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
        CHECK_FALSE ((bool) settings.rowValue (0));
        CHECK_FALSE (count->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));

        // Abschnitt: Enter waehlt ihn, die Zeilenliste wechselt.
        auto* sectionItem = findByTitle (*sections, second);
        REQUIRE (sectionItem != nullptr);
        CHECK (sectionItem->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
        CHECK (findByTitle (settings, "Other row") != nullptr);
        CHECK (findByTitle (settings, "Safe mode") == nullptr);
        CHECK (findByTitle (*sections, second)->getAccessibilityHandler()->getCurrentState().isSelected());
    }

    tempDir.deleteRecursively();
}

TEST_CASE ("A11y: Preset-Manager: Zeilen tragen Namen, Fokus waehlt, Enter laedt", "[ui][a11y][overlay][n37]")
{
    JuceGuiScope gui;

    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("bfka-a11y-tests")
                             .getChildFile (juce::String (juce::Random::getSystemRandom().nextInt64()));
    tempDir.createDirectory();

    {
        for (const auto* name : { "Alpha", "Beta", "Gamma" })
            tempDir.getChildFile (juce::String (name) + ".bfkapreset").replaceWithText ("preset");

        PresetManager manager (tempDir);
        PresetManagerOverlay presets (manager);

        juce::String loaded;
        presets.onPresetActivated = [&] (const juce::File& file) { loaded = file.getFileNameWithoutExtension(); };

        DesktopWindow host;
        REQUIRE (host.window.getPeer() != nullptr);
        host.add (presets);

        auto* list = findByTitle (presets, "Presets");
        REQUIRE (list != nullptr);
        CHECK (list->getAccessibilityHandler()->getRole() == juce::AccessibilityRole::list);

        auto* alpha = dynamic_cast<ui::AccessibleRow*> (findByTitle (presets, "Alpha"));
        auto* beta  = dynamic_cast<ui::AccessibleRow*> (findByTitle (presets, "Beta"));
        auto* gamma = dynamic_cast<ui::AccessibleRow*> (findByTitle (presets, "Gamma"));
        REQUIRE (alpha != nullptr);
        REQUIRE (beta != nullptr);
        REQUIRE (gamma != nullptr);
        CHECK (alpha->getAccessibilityHandler()->getRole() == juce::AccessibilityRole::listItem);
        CHECK (beta->getBounds() == presets.visibleRowBounds (1));

        // Erste Zeile ist vorgewaehlt.
        CHECK (alpha->getAccessibilityHandler()->getCurrentState().isSelected());

        // Fokus per Tastatur/Screenreader waehlt die Zeile (Umbenennen etc. treffen sie).
        gamma->focusGained (juce::Component::focusChangedDirectly);
        CHECK (presets.selectedRow() == 2);
        CHECK (gamma->getAccessibilityHandler()->getCurrentState().isSelected());
        CHECK_FALSE (alpha->getAccessibilityHandler()->getCurrentState().isSelected());

        // Enter / "press" laden das Preset wie ein Doppelklick.
        CHECK (beta->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
        CHECK (loaded == "Beta");

        loaded.clear();
        CHECK (alpha->getAccessibilityHandler()->getActions().invoke (juce::AccessibilityActionType::press));
        CHECK (loaded == "Alpha");

        // Nach einer Aktion folgt die Liste dem Manager (Papierkorb).
        presets.selectRow (0);
        juce::String error;
        REQUIRE (presets.trashSelected (error));
        CHECK (findByTitle (presets, "Alpha") == nullptr);
        CHECK (findByTitle (presets, "Beta") != nullptr);
    }

    tempDir.deleteRecursively();
}
