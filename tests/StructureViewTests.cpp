#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>

#include <cmath>
#include <memory>

#include "fx/modules/KickShaperModule.h"
#include "fx/modules/MidSideEqModule.h"
#include "plugin/PluginProcessor.h"
#include "ui/FxPage.h"
#include "library/ImpulseLibrary.h"
#include "plugin/PluginEditor.h"
#include "ui/editors/ConvolverView.h"
#include "ui/editors/DynamicEqView.h"
#include "ui/editors/KickShaperView.h"
#include "ui/editors/MidSideEqView.h"
#include "ui/ModuleStructureView.h"

using namespace bfka;

// Struktur-Editoren (B-92b) und das Rueckschreiben der Modul-Zustaende.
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

    /** Zeichnet eine Komponente einmal komplett; optional als PNG gesichert. */
    void renderOnce (juce::Component& component, int width, int height,
                     const juce::String& imageName = {})
    {
        component.setSize (juce::jmax (1, width), juce::jmax (1, height));

        juce::Image image (juce::Image::ARGB, juce::jmax (1, width), juce::jmax (1, height), true);
        {
            juce::Graphics g (image);
            component.paintEntireComponent (g, true);
        }

        if (imageName.isEmpty()
            || juce::SystemStats::getEnvironmentVariable ("BFKA_RENDER_UI", { }).isEmpty())
            return;

        // Nur fuer die Sichtpruefung von Hand (C:\bfka-re\ui-<name>.png).
        const auto target = juce::File ("C:/bfka-re").getChildFile ("ui-" + imageName + ".png");
        target.getParentDirectory().createDirectory();

        if (juce::FileOutputStream stream (target); stream.openedOk())
            juce::PNGImageFormat().writeImageToStream (image, stream);
    }

    juce::ValueTree makeBandTree (const juce::String& type, int kind, double freq, double gain, int ch)
    {
        juce::ValueTree band (juce::Identifier ("Band"));
        band.setProperty ("kind", kind, nullptr);
        band.setProperty ("f", freq, nullptr);
        band.setProperty ("q", 0.9, nullptr);
        band.setProperty ("g", gain, nullptr);
        band.setProperty ("dyn", 0.0, nullptr);
        band.setProperty ("ch", ch, nullptr);
        juce::ignoreUnused (type);
        return band;
    }

    /** Baut ein Mausereignis fuer Handler-Aufrufe ohne Fenster. */
    juce::MouseEvent makeMouse (juce::Component& component, juce::Point<int> position,
                                int modifierFlags = juce::ModifierKeys::leftButtonModifier,
                                int clicks = 1)
    {
        const auto now = juce::Time::getCurrentTime();

        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                                 position.toFloat(), juce::ModifierKeys (modifierFlags),
                                 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &component, &component,
                                 now, position.toFloat(), now, clicks, false);
    }

    void setParamById (PluginProcessor& proc, int slot, const juce::String& id, float value)
    {
        const auto* module = proc.getModule (slot);
        REQUIRE (module != nullptr);

        const auto& descriptors = module->params();

        for (size_t i = 0; i < descriptors.size(); ++i)
            if (descriptors[i].id == id)
            {
                proc.setModuleParam (slot, (int) i, value);
                return;
            }

        FAIL ("Parameter nicht gefunden: " << id.toStdString());
    }

    /** Eigenschaft `name` des Bandes `index` aus dem Modulzustand. */
    double bandProperty (PluginProcessor& proc, int index, const char* name)
    {
        auto* module = dynamic_cast<MidSideEqModule*> (proc.getModule (0));
        REQUIRE (module != nullptr);

        return (double) module->getState().getChild (index).getProperty (juce::Identifier (name));
    }

    /** Kette mit einem `mseq`-Modul und drei Baendern; Band 1 ist das normale Ziel. */
    void setUpMidSide (PluginProcessor& proc, double firstFreq = 90.0, double firstGain = -3.0)
    {
        FxChain chain;
        chain.modules.push_back (makeModule ("mseq"));
        proc.setFxChain (chain);

        auto* module = dynamic_cast<MidSideEqModule*> (proc.getModule (0));
        REQUIRE (module != nullptr);

        juce::ValueTree tree (juce::Identifier ("Module"));
        tree.appendChild (makeBandTree ("mseq", 0, firstFreq, firstGain, 0), nullptr);
        tree.appendChild (makeBandTree ("mseq", 0, 700.0, 2.5, 0), nullptr);
        tree.appendChild (makeBandTree ("mseq", 0, 6000.0, 4.0, 1), nullptr);
        module->setState (tree);
        proc.writeBackModuleStates();
    }
} // namespace

TEST_CASE ("Struktur-Editoren: Fabrik kennt mseq, shaper und final", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    const juce::StringArray withView { "mseq", "shaper", "final", "ott", "reverb", "dynEq" };
    const juce::StringArray withoutView { "eq", "dist", "filt", "trans" };

    for (const auto& type : withView)
    {
        FxChain chain;
        chain.modules.push_back (makeModule (type));
        proc.setFxChain (chain);

        // Damit die Bilder etwas zeigen: Beispiel-Struktur setzen.
        if (auto* mseq = dynamic_cast<MidSideEqModule*> (proc.getModule (0)))
        {
            juce::ValueTree tree (juce::Identifier ("Module"));
            tree.appendChild (makeBandTree (type, 1, 90.0, -3.0, 0), nullptr);
            tree.appendChild (makeBandTree (type, 0, 700.0, 2.5, 0), nullptr);
            tree.appendChild (makeBandTree (type, 2, 6000.0, 4.0, 1), nullptr);
            mseq->setState (tree);
            proc.writeBackModuleStates();
            CHECK (mseq->getState().getNumChildren() == 3);
        }
        else if (auto* shaper = dynamic_cast<KickShaperModule*> (proc.getModule (0)))
        {
            shaper->setEnvelopePoints ({ { 0.0, 0.2, 0 }, { 0.25, 1.0, 0 },
                                         { 0.6, 0.35, 1 }, { 1.0, 0.0, 0 } });
            proc.writeBackModuleStates();
            CHECK (shaper->envelopePoints().size() == 4);
        }

        auto view = createStructureView (proc, 0);

        INFO ("Typ " << type);

        REQUIRE (view != nullptr);
        CHECK (view->preferredHeight() > 80);

        // Gegenprobe: die Beispiel-Struktur steht wirklich im Modul.
        if (type == "mseq")
        {
            auto* checkModule = dynamic_cast<MidSideEqModule*> (proc.getModule (0));
            REQUIRE (checkModule != nullptr);
            CHECK (checkModule->getState().getNumChildren() == 3);

            auto* mseqView = dynamic_cast<MidSideEqView*> (view.get());
            REQUIRE (mseqView != nullptr);
            CHECK (mseqView->nodeCount() == 3);
        }
        else if (type == "shaper")
        {
            auto* checkModule = dynamic_cast<KickShaperModule*> (proc.getModule (0));
            REQUIRE (checkModule != nullptr);
            CHECK (checkModule->envelopePoints().size() == 4);
        }

        renderOnce (*view, 820, view->preferredHeight(), type);
        view->refresh();
        renderOnce (*view, 500, view->preferredHeight(), type + "-small");
    }

    // Module ohne Struktur-Editor zeigen nur Parameter und Wellenform.
    for (const auto& type : withoutView)
    {
        FxChain chain;
        chain.modules.push_back (makeModule (type));
        proc.setFxChain (chain);

        INFO ("Typ " << type);
        CHECK (createStructureView (proc, 0) == nullptr);
    }
}

TEST_CASE ("Struktur-Editoren: FX-Seite mit allen Editoren zeichnet", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;

    const juce::StringArray types { "mseq", "shaper", "final", "dynEq" };

    for (const auto& type : types)
        chain.modules.push_back (makeModule (type));

    proc.setFxChain (chain);

    // Beispiel-Struktur fuer die beiden Kurven-Editoren.
    if (auto* mseq = dynamic_cast<MidSideEqModule*> (proc.getModule (0)))
    {
        juce::ValueTree tree (juce::Identifier ("Module"));
        tree.appendChild (makeBandTree ("mseq", 1, 90.0, -3.0, 0), nullptr);
        tree.appendChild (makeBandTree ("mseq", 0, 700.0, 2.5, 0), nullptr);
        tree.appendChild (makeBandTree ("mseq", 2, 6000.0, 4.0, 1), nullptr);
        mseq->setState (tree);
    }

    if (auto* shaper = dynamic_cast<KickShaperModule*> (proc.getModule (1)))
        shaper->setEnvelopePoints ({ { 0.0, 0.2, 0 }, { 0.25, 1.0, 0 },
                                     { 0.6, 0.35, 1 }, { 1.0, 0.0, 0 } });

    proc.writeBackModuleStates();

    juce::Component host;
    host.setSize (1100, 900);

    std::vector<std::unique_ptr<ModuleStructureView>> views;

    for (int slot = 0; slot < (int) chain.modules.size(); ++slot)
    {
        auto view = createStructureView (proc, slot);
        REQUIRE (view != nullptr);
        renderOnce (*view, 1000, view->preferredHeight(), "card-" + types[slot]);
        views.push_back (std::move (view));
    }

    // Die komplette Seite (Werkzeugleiste, Seitenleiste, Karten) einmal zeichnen.
    FxPage page (proc);
    renderOnce (page, 1148, 640, "fxpage");
}

TEST_CASE ("Rueckschreiben: geloeschte Baender verschwinden aus dem Zustand", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("mseq"));
    proc.setFxChain (chain);

    auto* module = dynamic_cast<MidSideEqModule*> (proc.getModule (0));
    REQUIRE (module != nullptr);

    // Zwei Baender in das Modul schreiben und zuruecknehmen lassen.
    juce::ValueTree twoBands (juce::Identifier ("Module"));
    twoBands.appendChild (makeBandTree ("mseq", 1, 90.0, -4.0, 0), nullptr);
    twoBands.appendChild (makeBandTree ("mseq", 2, 6000.0, 3.0, 1), nullptr);

    module->setState (twoBands);
    proc.writeBackModuleStates();

    auto bandsInState = [&proc] ()
    {
        int count = 0;

        for (const auto& child : proc.getFxChain().modules[0].data)
            if (child.hasType (juce::Identifier ("Band")))
                ++count;

        return count;
    };

    REQUIRE (bandsInState() == 2);

    // Alle Baender loeschen (so macht es der Editor): die alten <Band>-Kinder
    // duerfen nicht im Zustand stehen bleiben.
    juce::ValueTree empty (juce::Identifier ("Module"));
    module->setState (empty);
    proc.writeBackModuleStates();

    CHECK (bandsInState() == 0);
}

// ---------------------------------------------------------------------------
// N24 - N28, N34, N36 (Struktur-Editoren: Datenerhalt, Griff, Undo, Writeback)
// ---------------------------------------------------------------------------
TEST_CASE ("MidSideEqView: fremde Bandwerte bleiben nach Rad-Drag erhalten (N24)",
           "[ui][editor][n24]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    // Band 0 liegt ausserhalb des Anzeigebereichs (-18..18 dB, ab 20 Hz).
    setUpMidSide (proc, 12.0, -25.0);

    REQUIRE (bandProperty (proc, 0, "g") == Catch::Approx (-25.0));

    MidSideEqView view (proc, 0);
    view.setSize (820, view.preferredHeight());
    REQUIRE (view.nodeCount() == 3);

    // Ein Rad-Schritt auf Band 1 schreibt alle Baender zurueck.
    juce::MouseWheelDetails wheel {};
    wheel.deltaY = 1.0f;

    view.mouseWheelMove (makeMouse (view, view.nodeCentre (1)), wheel);

    CHECK (bandProperty (proc, 0, "g") == Catch::Approx (-25.0));
    CHECK (bandProperty (proc, 0, "f") == Catch::Approx (12.0));
    CHECK (bandProperty (proc, 1, "q") > 0.9);
}

TEST_CASE ("Graph-Drag: kein Sprung beim Greifen neben der Knotenmitte (N25)",
           "[ui][editor][n25]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    SECTION ("Mid/Side-EQ")
    {
        setUpMidSide (proc);

        MidSideEqView view (proc, 0);
        view.setSize (820, view.preferredHeight());

        const auto before = view.nodeCentre (1);
        const auto grab   = before + juce::Point<int> (5, 4);

        view.mouseDown (makeMouse (view, grab));
        // Down allein verschiebt nichts.
        CHECK (std::abs (view.nodeCentre (1).x - before.x) < 2);

        view.mouseDrag (makeMouse (view, grab + juce::Point<int> (1, 0)));
        const auto after = view.nodeCentre (1);
        view.mouseUp (makeMouse (view, grab + juce::Point<int> (1, 0)));

        CHECK (std::abs (after.x - before.x) < 3);
        CHECK (std::abs (after.y - before.y) < 3);
    }

    SECTION ("Dynamic EQ")
    {
        FxChain chain;
        chain.modules.push_back (makeModule ("dynEq"));
        proc.setFxChain (chain);

        setParamById (proc, 0, "b1_freq", 700.0f);
        setParamById (proc, 0, "b1_gain", 6.0f);
        setParamById (proc, 0, "b2_freq", 4000.0f);
        setParamById (proc, 0, "b3_freq", 9000.0f);
        setParamById (proc, 0, "b4_freq", 14000.0f);

        DynamicEqView view (proc, 0);
        view.setSize (820, view.preferredHeight());
        view.refresh();

        const auto before = view.bandCentre (0);
        const auto grab   = before + juce::Point<int> (5, 4);

        view.mouseDown (makeMouse (view, grab));
        CHECK (std::abs (view.bandCentre (0).x - before.x) < 2);

        view.mouseDrag (makeMouse (view, grab + juce::Point<int> (1, 0)));
        const auto after = view.bandCentre (0);
        view.mouseUp (makeMouse (view, grab));

        CHECK (std::abs (after.x - before.x) < 3);
        CHECK (std::abs (after.y - before.y) < 3);
    }

    SECTION ("Kick-Shaper")
    {
        FxChain chain;
        chain.modules.push_back (makeModule ("shaper"));
        proc.setFxChain (chain);

        auto* shaper = dynamic_cast<KickShaperModule*> (proc.getModule (0));
        REQUIRE (shaper != nullptr);
        shaper->setEnvelopePoints ({ { 0.0, 0.2, 0 }, { 0.4, 1.0, 0 }, { 1.0, 0.0, 0 } });
        proc.writeBackModuleStates();

        KickShaperView view (proc, 0);
        view.setSize (820, view.preferredHeight());
        REQUIRE (view.pointCount() == 3);

        const auto before = view.pointCentre (1);
        const auto grab   = before + juce::Point<int> (5, 4);

        view.mouseDown (makeMouse (view, grab));
        CHECK (std::abs (view.pointCentre (1).x - before.x) < 2);

        view.mouseDrag (makeMouse (view, grab + juce::Point<int> (1, 0)));
        const auto after = view.pointCentre (1);
        view.mouseUp (makeMouse (view, grab));

        CHECK (std::abs (after.x - before.x) < 3);
        CHECK (std::abs (after.y - before.y) < 3);
    }
}

TEST_CASE ("Struktur-Editor: Band loeschen und Drag sind je ein Undo-Schritt (N26)",
           "[ui][editor][n26]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpMidSide (proc);

    MidSideEqView view (proc, 0);
    view.setSize (820, view.preferredHeight());

    SECTION ("Strg+Klick loescht, undo() stellt wieder her")
    {
        REQUIRE_FALSE (proc.canUndo());

        const auto centre = view.nodeCentre (1);
        view.mouseDown (makeMouse (view, centre,
                                   juce::ModifierKeys::leftButtonModifier
                                       | juce::ModifierKeys::ctrlModifier));
        view.mouseUp (makeMouse (view, centre));

        REQUIRE (view.nodeCount() == 2);
        REQUIRE (proc.canUndo());

        REQUIRE (proc.undo());

        auto* module = dynamic_cast<MidSideEqModule*> (proc.getModule (0));
        REQUIRE (module != nullptr);
        CHECK (module->getState().getNumChildren() == 3);
    }

    SECTION ("20 Drag-Schritte sind ein Schritt")
    {
        const auto start = view.nodeCentre (1);
        const auto before = bandProperty (proc, 1, "f");

        view.mouseDown (makeMouse (view, start));

        for (int i = 1; i <= 20; ++i)
            view.mouseDrag (makeMouse (view, start + juce::Point<int> (i * 3, 0)));

        view.mouseUp (makeMouse (view, start + juce::Point<int> (60, 0)));

        CHECK (bandProperty (proc, 1, "f") > before + 1.0);

        REQUIRE (proc.undo());
        CHECK (bandProperty (proc, 1, "f") == Catch::Approx (before));

        // Genau ein Schritt: danach ist der Stapel leer.
        CHECK_FALSE (proc.canUndo());
    }

    SECTION ("Klick ohne Bewegung hinterlaesst keinen Schritt")
    {
        const auto centre = view.nodeCentre (1);
        view.mouseDown (makeMouse (view, centre));
        view.mouseUp (makeMouse (view, centre));

        CHECK_FALSE (proc.canUndo());
    }
}

TEST_CASE ("Editoren: Kettenaustausch durch den Host wird erkannt (N27)", "[ui][editor][n27]")
{
    JuceGuiScope gui;

    SECTION ("Falscher Typ am Platz: paintContent zeichnet nichts")
    {
        PluginProcessor proc;
        proc.prepareToPlay (48000.0, 128);

        FxChain chain;
        chain.modules.push_back (makeModule ("dynEq"));
        proc.setFxChain (chain);

        DynamicEqView view (proc, 0);
        view.setSize (600, view.preferredHeight());

        const auto render = [&view]
        {
            juce::Image image (juce::Image::ARGB, 600, view.getHeight(), true);
            {
                juce::Graphics g (image);
                view.paintEntireComponent (g, true);
            }
            return image;
        };

        const auto withModule = render();

        // Host ersetzt die Kette: am Platz 0 steht jetzt ein anderer Typ.
        FxChain other;
        other.modules.push_back (makeModule ("mseq"));
        proc.setFxChain (other);

        const auto replaced = render();

        // Gegenprobe: eine Ansicht, die nie ein DynamicEq sah (nur der Rahmen).
        DynamicEqView blank (proc, 0);
        blank.setSize (600, view.getHeight());
        juce::Image blankImage (juce::Image::ARGB, 600, view.getHeight(), true);
        {
            juce::Graphics g (blankImage);
            blank.paintEntireComponent (g, true);
        }

        bool differsFromModule = false;
        bool equalsBlank       = true;

        for (int y = 0; y < replaced.getHeight(); ++y)
            for (int x = 0; x < replaced.getWidth(); ++x)
            {
                differsFromModule |= replaced.getPixelAt (x, y) != withModule.getPixelAt (x, y);
                equalsBlank       &= replaced.getPixelAt (x, y) == blankImage.getPixelAt (x, y);
            }

        CHECK (differsFromModule);
        CHECK (equalsBlank);
    }

    SECTION ("Editor liest die Seiten nach setStateInformation neu")
    {
        PluginProcessor proc;
        proc.prepareToPlay (48000.0, 128);

        FxChain one;
        one.modules.push_back (makeModule ("dynEq"));
        proc.setFxChain (one);

        PluginEditor editor (proc);
        editor.fxPage()->syncFromProcessor();
        REQUIRE (editor.fxPage()->cardCount() == 1);

        // Ein zweiter Prozessor liefert den "Host-Zustand" mit drei Modulen.
        PluginProcessor hostSide;
        hostSide.prepareToPlay (48000.0, 128);

        FxChain three;
        three.modules.push_back (makeModule ("mseq"));
        three.modules.push_back (makeModule ("shaper"));
        three.modules.push_back (makeModule ("dynEq"));
        hostSide.setFxChain (three);

        juce::MemoryBlock block;
        hostSide.getStateInformation (block);
        proc.setStateInformation (block.getData(), (int) block.getSize());

        juce::MessageManager::getInstance()->runDispatchLoopUntil (100);

        CHECK (editor.fxPage()->cardCount() == 3);
    }
}

TEST_CASE ("DynamicEqView: Klick auf Titel aendert hpFreq nicht (N28)", "[ui][editor][n28]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("dynEq"));
    proc.setFxChain (chain);

    setParamById (proc, 0, "b1_freq", 700.0f);
    setParamById (proc, 0, "b2_freq", 4000.0f);
    setParamById (proc, 0, "b3_freq", 9000.0f);
    setParamById (proc, 0, "b4_freq", 14000.0f);

    DynamicEqView view (proc, 0);
    view.setSize (820, view.preferredHeight());
    view.refresh();

    const auto graph = view.graphBounds();
    const auto hpX   = graph.getX() + (int) std::lround (std::log (view.highPassFrequency() / 10.0)
                                                         / std::log (20000.0 / 10.0)
                                                         * graph.getWidth());
    const auto before = view.highPassFrequency();

    // Titelzeile ueber dem Plot, x genau auf der HP-Kante.
    const juce::Point<int> inTitle (hpX, 3);

    view.mouseDown (makeMouse (view, inTitle));
    view.mouseDrag (makeMouse (view, inTitle + juce::Point<int> (80, 0)));
    view.mouseUp (makeMouse (view, inTitle + juce::Point<int> (80, 0)));

    CHECK (view.highPassFrequency() == Catch::Approx (before));

    // Gegenprobe: im Plot greift die Kante weiterhin.
    const juce::Point<int> inGraph (hpX, graph.getCentreY());

    view.mouseDown (makeMouse (view, inGraph));
    view.mouseDrag (makeMouse (view, inGraph + juce::Point<int> (80, 0)));
    view.mouseUp (makeMouse (view, inGraph + juce::Point<int> (80, 0)));

    CHECK (view.highPassFrequency() > before * 1.5);
}

TEST_CASE ("ConvolverView: IR-Bibliothek wird gecacht, nicht je Konstruktion gescannt (N34)",
           "[ui][editor][n34]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("reverb"));
    proc.setFxChain (chain);

    // Die erste Ansicht stellt sicher, dass die gemeinsame Bibliothek gescannt ist.
    { ConvolverView first (proc, 0); }

    const auto scansAfterFirst = ImpulseLibrary::totalScanCount();

    for (int i = 0; i < 5; ++i)
    {
        ConvolverView view (proc, 0);
        view.setSize (600, view.preferredHeight());
        view.refresh();
    }

    CHECK (ImpulseLibrary::totalScanCount() == scansAfterFirst);
}

TEST_CASE ("Struktur-Editoren: 50 Drag-Schritte schreiben genau einmal zurueck (N36)",
           "[ui][editor][n36]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpMidSide (proc);

    MidSideEqView view (proc, 0);
    view.setSize (820, view.preferredHeight());

    const auto start = view.nodeCentre (1);
    const auto freqBefore = bandProperty (proc, 1, "f");
    const auto writeBacksBefore = proc.moduleWriteBackCount();

    view.mouseDown (makeMouse (view, start));

    for (int i = 1; i <= 50; ++i)
        view.mouseDrag (makeMouse (view, start + juce::Point<int> (i, 0)));

    // Das Modul klingt live, der Ketten-Zustand wartet auf mouseUp.
    CHECK (bandProperty (proc, 1, "f") > freqBefore);
    CHECK (proc.moduleWriteBackCount() == writeBacksBefore);

    view.mouseUp (makeMouse (view, start + juce::Point<int> (50, 0)));

    CHECK (proc.moduleWriteBackCount() == writeBacksBefore + 1);

    // Und der Ketten-Zustand traegt jetzt den neuen Wert.
    double stored = 0.0;
    int    seen   = 0;

    for (const auto& child : proc.getFxChain().modules[0].data)
        if (child.hasType (juce::Identifier ("Band")) && seen++ == 1)
            stored = (double) child.getProperty (juce::Identifier ("f"));

    CHECK (stored == Catch::Approx (bandProperty (proc, 1, "f")));
}
