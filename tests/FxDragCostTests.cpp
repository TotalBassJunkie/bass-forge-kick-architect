#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>

#include <cmath>
#include <vector>

#include "fx/modules/ConvolverModule.h"
#include "fx/modules/MidSideEqModule.h"
#include "plugin/PluginProcessor.h"
#include "ui/ModuleCard.h"
#include "ui/UiTheme.h"
#include "ui/editors/ConvolverView.h"
#include "ui/editors/DynamicEqView.h"
#include "ui/editors/KickShaperView.h"
#include "ui/editors/MidSideEqView.h"
#include "ui/editors/MultibandView.h"

using namespace bfka;

// Audit H1/M18, FX-Seite: Ein Zug an einem Regler oder Editor ist EINE Aenderung.
// Im Zug schreibt nichts den vollen Zustand oder die Kette (0 `<FxChain>`-Schreibungen,
// 0 Writebacks, hoechstens der eine Undo-Schnappschuss); am Zugende genau ein
// Ketten-Zustand und genau ein Undo-Schritt.
namespace
{
    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    constexpr int kSteps = 50;

    FxModuleState makeModule (const juce::String& type)
    {
        FxModuleState state;
        state.type    = type;
        state.enabled = true;
        state.mix     = 1.0f;
        state.outGain = 1.0f;
        return state;
    }

    juce::MouseEvent makeMouse (juce::Component& component, juce::Point<int> position,
                                int modifierFlags = juce::ModifierKeys::leftButtonModifier)
    {
        const auto now = juce::Time::getCurrentTime();

        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                                 position.toFloat(), juce::ModifierKeys (modifierFlags),
                                 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &component, &component,
                                 now, position.toFloat(), now, 1, false);
    }

    struct Counters
    {
        int capture = 0;
        int store = 0;
        int writeBack = 0;
    };

    Counters read (const PluginProcessor& proc)
    {
        return { proc.getCaptureStateCount(), proc.getFxChainStoreCount(), proc.moduleWriteBackCount() };
    }

    int indexOf (PluginProcessor& proc, int slot, const juce::String& id)
    {
        const auto* module = proc.getModule (slot);
        REQUIRE (module != nullptr);

        const auto& descriptors = module->params();

        for (size_t i = 0; i < descriptors.size(); ++i)
            if (descriptors[i].id == id)
                return (int) i;

        FAIL ("Parameter nicht gefunden: " << id.toStdString());
        return -1;
    }

    float param (PluginProcessor& proc, int slot, const juce::String& id)
    {
        return proc.getModuleParam (slot, indexOf (proc, slot, id));
    }

    /** Wert, den die Kette im Zustand fuer das Attribut traegt (nach captureState). */
    double storedParam (PluginProcessor& proc, int slot, const juce::String& id)
    {
        const auto state = proc.captureState();
        return (double) state.fxChain().modules[(size_t) slot].data.getProperty (juce::Identifier (id));
    }

    void setUpChain (PluginProcessor& proc, const juce::String& type)
    {
        FxChain chain;
        chain.modules.push_back (makeModule (type));
        proc.setFxChain (chain);
    }

    struct NullListener final : ModuleCard::Listener
    {
        void moduleCardMoveRequested (int, int) override {}
        void moduleCardDuplicateRequested (int) override {}
        void moduleCardRemoveRequested (int) override {}
    };

    /** Allgemeine Pruefung eines abgeschlossenen Zugs: ein Ketten-Zustand, ein Undo-Schritt. */
    void checkCommitted (PluginProcessor& proc, const Counters& before, std::uint32_t versionBefore)
    {
        const auto after = read (proc);

        CHECK (after.store - before.store == 1);
        CHECK (proc.getStateVersion() != versionBefore);
        REQUIRE (proc.canUndo());
    }
}

// ---------------------------------------------------------------------------
// ModuleCard: Regler, MIX, OUT GAIN
// ---------------------------------------------------------------------------
TEST_CASE ("FX-Zug: ModuleCard-Regler schreibt die Kette einmal am Zugende und ist ein Undo-Schritt",
           "[ui][fxdrag]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "eq");

    NullListener listener;
    ModuleCard card (proc, 0, listener);
    card.setSize (900, card.preferredHeight());

    auto* knob = dynamic_cast<juce::Slider*> (card.findChildWithID ("fx_p0"));
    REQUIRE (knob != nullptr);

    const auto& desc = proc.getModule (0)->params()[0];
    const auto start = proc.getModuleParam (0, 0);
    const auto at = [&] (int i)
    {
        return (double) desc.minValue + ((double) desc.maxValue - (double) desc.minValue) * (0.30 + 0.005 * i);
    };

    REQUIRE_FALSE (proc.canUndo());

    const auto before  = read (proc);
    const auto version = proc.getStateVersion();

    knob->onDragStart();

    for (int i = 0; i < kSteps; ++i)
        knob->setValue (at (i), juce::sendNotificationSync);

    // Im Zug: hoechstens der eine Undo-Schnappschuss, keine Kette im Zustand.
    const auto during = read (proc);
    CHECK (during.capture - before.capture <= 1);
    CHECK (during.store - before.store == 0);
    CHECK (during.writeBack - before.writeBack == 0);

    // Das Modul folgt trotzdem live (Engine-Wert, Kettenwert).
    CHECK (proc.getModuleParam (0, 0) == Catch::Approx ((float) at (kSteps - 1)).margin (0.01));
    CHECK ((double) proc.getFxChain().modules[0].data.getProperty (juce::Identifier (desc.id))
           == Catch::Approx (proc.getModuleParam (0, 0)).margin (1.0e-4));

    // Auch ein Snapshot mitten im Zug sieht den Live-Wert (extraState hinkt hinterher).
    CHECK (storedParam (proc, 0, desc.id) == Catch::Approx (proc.getModuleParam (0, 0)).margin (1.0e-4));

    knob->onDragEnd();

    checkCommitted (proc, before, version);

    const auto end = proc.getModuleParam (0, 0);
    CHECK (storedParam (proc, 0, desc.id) == Catch::Approx (end).margin (1.0e-4));

    // Genau ein Undo-Schritt fuer den ganzen Zug.
    REQUIRE (proc.undo());
    CHECK (proc.getModuleParam (0, 0) == Catch::Approx (start).margin (1.0e-4));
    CHECK_FALSE (proc.canUndo());

    // Ein Klick ohne Aenderung legt keinen Schritt an.
    proc.redo();
    knob->onDragStart();
    knob->onDragEnd();
    CHECK (proc.undo());
    CHECK_FALSE (proc.canUndo());
}

TEST_CASE ("FX-Zug: MIX und OUT GAIN schreiben die Kette einmal am Zugende", "[ui][fxdrag]")
{
    JuceGuiScope gui;

    for (const char* id : { "fx_mix", "fx_out" })
    {
        PluginProcessor proc;
        proc.prepareToPlay (48000.0, 128);
        setUpChain (proc, "eq");

        NullListener listener;
        ModuleCard card (proc, 0, listener);
        card.setSize (900, card.preferredHeight());

        auto* slider = dynamic_cast<juce::Slider*> (card.findChildWithID (id));
        REQUIRE (slider != nullptr);

        const bool isMix = juce::String (id) == "fx_mix";
        const auto start = isMix ? proc.getFxChain().modules[0].mix : proc.getFxChain().modules[0].outGain;
        const auto before = read (proc);
        const auto version = proc.getStateVersion();

        slider->onDragStart();

        for (int i = 0; i < kSteps; ++i)
            slider->setValue (0.9 - 0.008 * i, juce::sendNotificationSync);

        const auto during = read (proc);
        CHECK (during.capture - before.capture <= 1);
        CHECK (during.store - before.store == 0);

        const auto live = isMix ? proc.getFxChain().modules[0].mix : proc.getFxChain().modules[0].outGain;
        CHECK (live == Catch::Approx (0.9 - 0.008 * (kSteps - 1)).margin (0.002));

        slider->onDragEnd();
        checkCommitted (proc, before, version);

        REQUIRE (proc.undo());
        const auto restored = isMix ? proc.getFxChain().modules[0].mix : proc.getFxChain().modules[0].outGain;
        CHECK (restored == Catch::Approx (start).margin (1.0e-3));
        CHECK_FALSE (proc.canUndo());
    }
}

TEST_CASE ("FX-Zug: Tippen und Mausrad (kein Zug) schreiben weiter je Aenderung", "[ui][fxdrag]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "eq");

    NullListener listener;
    ModuleCard card (proc, 0, listener);
    card.setSize (900, card.preferredHeight());

    auto* knob = dynamic_cast<juce::Slider*> (card.findChildWithID ("fx_p0"));
    REQUIRE (knob != nullptr);

    const auto& desc = proc.getModule (0)->params()[0];
    const auto storesBefore = proc.getFxChainStoreCount();

    knob->setValue ((double) desc.minValue + 0.4 * ((double) desc.maxValue - (double) desc.minValue),
                    juce::sendNotificationSync);

    CHECK (proc.getFxChainStoreCount() - storesBefore == 1);
    CHECK (storedParam (proc, 0, desc.id) == Catch::Approx (proc.getModuleParam (0, 0)).margin (1.0e-4));
}

// ---------------------------------------------------------------------------
// Multiband: Crossover
// ---------------------------------------------------------------------------
TEST_CASE ("FX-Zug: Multiband-Crossover schreibt die Kette einmal am Zugende und ist ein Undo-Schritt",
           "[ui][fxdrag]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "ott");   // Multiband-Kompressor

    MultibandView view (proc, 0);
    view.setSize (820, view.preferredHeight());

    // Geometrie wie MultibandView::graphArea/xForFrequency.
    const auto content = view.getLocalBounds().reduced (1);
    const auto graph = content.withTrimmedTop (18).withTrimmedBottom (6)
                              .withTrimmedLeft (8).withTrimmedRight (54 + 8);
    const auto xFor = [&] (double hz)
    {
        return graph.getX() + (int) std::lround (ui::theme::freqToNorm (hz, 20.0, 12000.0) * (float) graph.getWidth());
    };

    const auto startX1 = param (proc, 0, "x1");
    const juce::Point<int> start { xFor ((double) startX1), graph.getCentreY() };

    const auto before  = read (proc);
    const auto version = proc.getStateVersion();

    view.mouseDown (makeMouse (view, start));

    for (int i = 1; i <= kSteps; ++i)
        view.mouseDrag (makeMouse (view, start + juce::Point<int> (i, 0)));

    const auto during = read (proc);
    CHECK (during.capture - before.capture <= 1);
    CHECK (during.store - before.store == 0);
    CHECK (during.writeBack - before.writeBack == 0);
    CHECK (param (proc, 0, "x1") > startX1 + 1.0f);

    view.mouseUp (makeMouse (view, start + juce::Point<int> (kSteps, 0)));

    checkCommitted (proc, before, version);
    CHECK (storedParam (proc, 0, "x1") == Catch::Approx (param (proc, 0, "x1")).margin (1.0e-3));

    REQUIRE (proc.undo());
    CHECK (param (proc, 0, "x1") == Catch::Approx (startX1).margin (1.0e-3));
    CHECK_FALSE (proc.canUndo());

    // Klick ohne Bewegung: kein Schritt.
    view.mouseDown (makeMouse (view, start));
    view.mouseUp (makeMouse (view, start));
    CHECK (proc.canRedo());
    CHECK_FALSE (proc.canUndo());
}

// ---------------------------------------------------------------------------
// Dynamic EQ: Band, HP, LP
// ---------------------------------------------------------------------------
TEST_CASE ("FX-Zug: Dynamic-EQ-Band, HP und LP schreiben die Kette einmal am Zugende",
           "[ui][fxdrag]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "dynEq");

    DynamicEqView view (proc, 0);
    view.setSize (820, view.preferredHeight());

    SECTION ("Band ziehen (Frequenz und Gain)")
    {
        const auto freq0 = param (proc, 0, "b2_freq");
        const auto gain0 = param (proc, 0, "b2_gain");
        const auto start = view.bandCentre (1);

        const auto before  = read (proc);
        const auto version = proc.getStateVersion();

        view.mouseDown (makeMouse (view, start));

        for (int i = 1; i <= kSteps; ++i)
            view.mouseDrag (makeMouse (view, start + juce::Point<int> (i, -i / 4)));

        const auto during = read (proc);
        CHECK (during.capture - before.capture <= 1);
        CHECK (during.store - before.store == 0);
        CHECK (during.writeBack - before.writeBack == 0);
        CHECK (param (proc, 0, "b2_freq") > freq0);
        CHECK (param (proc, 0, "b2_gain") > gain0);

        view.mouseUp (makeMouse (view, start + juce::Point<int> (kSteps, -kSteps / 4)));

        checkCommitted (proc, before, version);
        CHECK (storedParam (proc, 0, "b2_freq") == Catch::Approx (param (proc, 0, "b2_freq")).margin (1.0e-3));
        CHECK (storedParam (proc, 0, "b2_gain") == Catch::Approx (param (proc, 0, "b2_gain")).margin (1.0e-3));

        REQUIRE (proc.undo());
        CHECK (param (proc, 0, "b2_freq") == Catch::Approx (freq0).margin (1.0e-3));
        CHECK (param (proc, 0, "b2_gain") == Catch::Approx (gain0).margin (1.0e-3));
        CHECK_FALSE (proc.canUndo());
    }

    SECTION ("HP-Kante ziehen")
    {
        const auto hp0 = param (proc, 0, "hpFreq");
        const auto graph = view.graphBounds();
        const auto x = graph.getX() + (int) std::lround (ui::theme::freqToNorm (hp0, 10.0, 20000.0)
                                                         * (float) graph.getWidth());
        const juce::Point<int> start { x, graph.getCentreY() + 20 };

        const auto before  = read (proc);
        const auto version = proc.getStateVersion();

        view.mouseDown (makeMouse (view, start));

        for (int i = 1; i <= kSteps; ++i)
            view.mouseDrag (makeMouse (view, start + juce::Point<int> (i, 0)));

        const auto during = read (proc);
        CHECK (during.capture - before.capture <= 1);
        CHECK (during.store - before.store == 0);
        CHECK (param (proc, 0, "hpFreq") > hp0);

        view.mouseUp (makeMouse (view, start + juce::Point<int> (kSteps, 0)));

        checkCommitted (proc, before, version);
        CHECK (storedParam (proc, 0, "hpFreq") == Catch::Approx (param (proc, 0, "hpFreq")).margin (1.0e-3));

        REQUIRE (proc.undo());
        CHECK (param (proc, 0, "hpFreq") == Catch::Approx (hp0).margin (1.0e-3));
        CHECK_FALSE (proc.canUndo());
    }

    SECTION ("LP-Kante ziehen")
    {
        const auto lp0 = param (proc, 0, "lpFreq");
        const auto graph = view.graphBounds();
        const auto x = graph.getX() + (int) std::lround (ui::theme::freqToNorm (lp0, 10.0, 20000.0)
                                                         * (float) graph.getWidth());
        // Die Kante liegt am rechten Plotrand; `contains()` schliesst ihn aus.
        const juce::Point<int> start { x - 1, graph.getCentreY() + 20 };

        const auto before  = read (proc);
        const auto version = proc.getStateVersion();

        view.mouseDown (makeMouse (view, start));

        for (int i = 1; i <= kSteps; ++i)
            view.mouseDrag (makeMouse (view, start - juce::Point<int> (i, 0)));

        const auto during = read (proc);
        CHECK (during.capture - before.capture <= 1);
        CHECK (during.store - before.store == 0);
        CHECK (param (proc, 0, "lpFreq") < lp0);

        view.mouseUp (makeMouse (view, start - juce::Point<int> (kSteps, 0)));

        checkCommitted (proc, before, version);
        REQUIRE (proc.undo());
        CHECK (param (proc, 0, "lpFreq") == Catch::Approx (lp0).margin (1.0));
        CHECK_FALSE (proc.canUndo());
    }
}

// ---------------------------------------------------------------------------
// Mid/Side-EQ: WIDTH-Regler und Knoten
// ---------------------------------------------------------------------------
TEST_CASE ("FX-Zug: Mid/Side-WIDTH-Regler schreibt die Kette einmal am Zugende", "[ui][fxdrag]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "mseq");

    MidSideEqView view (proc, 0);
    view.setSize (820, view.preferredHeight());

    auto* slider = dynamic_cast<juce::Slider*> (view.findChildWithID ("mseq_width"));
    REQUIRE (slider != nullptr);

    const auto width0 = param (proc, 0, "width");
    const auto before  = read (proc);
    const auto version = proc.getStateVersion();

    slider->onDragStart();

    for (int i = 0; i < kSteps; ++i)
        slider->setValue (100.0 + 1.5 * i, juce::sendNotificationSync);

    const auto during = read (proc);
    CHECK (during.capture - before.capture <= 1);
    CHECK (during.store - before.store == 0);
    CHECK (param (proc, 0, "width") > width0 + 10.0f);

    slider->onDragEnd();

    checkCommitted (proc, before, version);
    CHECK (storedParam (proc, 0, "width") == Catch::Approx (param (proc, 0, "width")).margin (1.0e-3));

    REQUIRE (proc.undo());
    CHECK (param (proc, 0, "width") == Catch::Approx (width0).margin (1.0e-3));
    CHECK_FALSE (proc.canUndo());
}

TEST_CASE ("FX-Zug: Mid/Side-Knoten, Shaper-Punkt und Convolver-Kurve schreiben die Kette einmal",
           "[ui][fxdrag]")
{
    JuceGuiScope gui;

    SECTION ("Mid/Side-Knoten")
    {
        PluginProcessor proc;
        proc.prepareToPlay (48000.0, 128);
        setUpChain (proc, "mseq");

        auto* module = dynamic_cast<MidSideEqModule*> (proc.getModule (0));
        REQUIRE (module != nullptr);

        juce::ValueTree tree (juce::Identifier ("Module"));

        for (const double f : { 90.0, 700.0, 6000.0 })
        {
            juce::ValueTree band (juce::Identifier ("Band"));
            band.setProperty ("kind", 0, nullptr);
            band.setProperty ("f", f, nullptr);
            band.setProperty ("q", 0.9, nullptr);
            band.setProperty ("g", 2.0, nullptr);
            band.setProperty ("dyn", 0.0, nullptr);
            band.setProperty ("ch", 0, nullptr);
            tree.appendChild (band, nullptr);
        }

        module->setState (tree);
        proc.writeBackModuleStates();

        MidSideEqView view (proc, 0);
        view.setSize (820, view.preferredHeight());

        const auto start = view.nodeCentre (1);
        const auto before  = read (proc);
        const auto version = proc.getStateVersion();

        view.mouseDown (makeMouse (view, start));

        for (int i = 1; i <= kSteps; ++i)
            view.mouseDrag (makeMouse (view, start + juce::Point<int> (i, 0)));

        const auto during = read (proc);
        CHECK (during.capture - before.capture <= 1);
        CHECK (during.store - before.store == 0);
        CHECK (during.writeBack - before.writeBack == 0);

        view.mouseUp (makeMouse (view, start + juce::Point<int> (kSteps, 0)));

        const auto after = read (proc);
        CHECK (after.writeBack - before.writeBack == 1);
        CHECK (after.store - before.store == 1);
        CHECK (proc.getStateVersion() != version);
        REQUIRE (proc.undo());
        CHECK_FALSE (proc.canUndo());
    }

    SECTION ("Shaper-Punkt")
    {
        PluginProcessor proc;
        proc.prepareToPlay (48000.0, 128);
        setUpChain (proc, "shaper");

        KickShaperView view (proc, 0);
        view.setSize (820, view.preferredHeight());

        // Standardkurve: (0, 1) und (1, 1); Punkt 1 liegt am Rand, Punkt 0 ist greifbar.
        const auto start = view.pointCentre (0);
        const auto before  = read (proc);
        const auto version = proc.getStateVersion();

        view.mouseDown (makeMouse (view, start));

        for (int i = 1; i <= kSteps; ++i)
            view.mouseDrag (makeMouse (view, start + juce::Point<int> (0, i / 2)));

        const auto during = read (proc);
        CHECK (during.capture - before.capture <= 1);
        CHECK (during.store - before.store == 0);
        CHECK (during.writeBack - before.writeBack == 0);

        view.mouseUp (makeMouse (view, start + juce::Point<int> (0, kSteps / 2)));

        const auto after = read (proc);
        CHECK (after.writeBack - before.writeBack == 1);
        CHECK (after.store - before.store == 1);
        CHECK (proc.getStateVersion() != version);
        REQUIRE (proc.undo());
        CHECK_FALSE (proc.canUndo());
    }

    SECTION ("Convolver-Kurve: EQ-Zug baut den IR-Kernel nicht neu")
    {
        PluginProcessor proc;
        proc.prepareToPlay (48000.0, 128);
        setUpChain (proc, "reverb");

        auto* convolver = dynamic_cast<ConvolverModule*> (proc.getModule (0));
        REQUIRE (convolver != nullptr);

        juce::AudioBuffer<float> ir (2, 2400);
        ir.clear();

        for (int i = 0; i < 2400; ++i)
        {
            ir.setSample (0, i, std::exp (-(float) i / 400.0f) * (i % 7 == 0 ? 1.0f : -0.3f));
            ir.setSample (1, i, ir.getSample (0, (i + 3) % 2400));
        }

        convolver->loadImpulseFromBuffer (ir, 48000.0);

        ConvolverView view (proc, 0);
        view.setSize (820, view.preferredHeight());

        // Die Slider-Stellvertreter (24x24) liegen auf den Kurvenpunkten: je Punkt EQ, dann Decay.
        std::vector<juce::Point<int>> centres;

        for (auto* child : view.getChildren())
            if (child->getWidth() == 24 && child->getHeight() == 24)
                centres.push_back (child->getBounds().getCentre());

        REQUIRE (centres.size() == 22);

        const auto eqStart = centres[2 * 5];

        const auto rebuildsBefore = convolver->kernelRebuildCount();
        const auto before  = read (proc);
        const auto version = proc.getStateVersion();

        view.mouseDown (makeMouse (view, eqStart));

        for (int i = 1; i <= kSteps; ++i)
            view.mouseDrag (makeMouse (view, eqStart + juce::Point<int> (0, -i / 3)));

        const auto during = read (proc);
        CHECK (during.capture - before.capture <= 1);
        CHECK (during.store - before.store == 0);
        CHECK (during.writeBack - before.writeBack == 0);

        // Nur die EQ-Kurve hat sich bewegt: der IR-Kernel bleibt unberuehrt.
        CHECK (convolver->kernelRebuildCount() == rebuildsBefore);

        view.mouseUp (makeMouse (view, eqStart + juce::Point<int> (0, -kSteps / 3)));

        const auto after = read (proc);
        CHECK (after.writeBack - before.writeBack == 1);
        CHECK (after.store - before.store == 1);
        CHECK (proc.getStateVersion() != version);
        REQUIRE (proc.undo());
        CHECK_FALSE (proc.canUndo());
    }
}

// ---------------------------------------------------------------------------
// Undo-Konsistenz: Rechtsklick, Mausrad, Tippen
// ---------------------------------------------------------------------------
namespace
{
    /** Mausereignis mit eigener Zeit (JUCE verwirft Rad-Ereignisse mit gleicher Zeit als Duplikat). */
    juce::MouseEvent makeWheelMouse (juce::Component& component, juce::Point<int> position, int tick)
    {
        const auto time = juce::Time (1700000000000LL + 40LL * tick);

        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                                 position.toFloat(), juce::ModifierKeys(),
                                 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &component, &component,
                                 time, position.toFloat(), time, 1, false);
    }

    juce::MouseWheelDetails wheelUp()
    {
        juce::MouseWheelDetails details {};
        details.deltaX = 0.0f;
        details.deltaY = 0.5f;
        details.isReversed = false;
        details.isSmooth = false;
        details.isInertial = false;
        return details;
    }

    double storedDecay (PluginProcessor& proc, int point)
    {
        const auto state = proc.captureState();
        const auto child = state.fxChain().modules[0].data.getChildWithName (juce::Identifier ("Dc")).getChild (point);
        return (double) child.getProperty (juce::Identifier ("y"));
    }

    double decayPoint (ConvolverModule& convolver, int point)
    {
        const auto child = convolver.getState().getChildWithName (juce::Identifier ("Dc")).getChild (point);
        return (double) child.getProperty (juce::Identifier ("y"));
    }
}

TEST_CASE ("FX-Undo: Dynamic-EQ-Rechtsklick (Bandtyp) ist ein Undo-Schritt", "[ui][fxdrag][undo]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "dynEq");

    DynamicEqView view (proc, 0);
    view.setSize (820, view.preferredHeight());

    const auto type0 = param (proc, 0, "b2_type");
    const auto at = view.bandCentre (1);

    REQUIRE_FALSE (proc.canUndo());

    view.mouseDown (makeMouse (view, at, juce::ModifierKeys::rightButtonModifier));
    view.mouseUp (makeMouse (view, at, juce::ModifierKeys::rightButtonModifier));

    CHECK (param (proc, 0, "b2_type") != type0);
    REQUIRE (proc.canUndo());

    REQUIRE (proc.undo());
    CHECK (param (proc, 0, "b2_type") == Catch::Approx (type0));
    CHECK_FALSE (proc.canUndo());

    // Zwei Rechtsklicks = zwei Schritte.
    for (int i = 0; i < 2; ++i)
    {
        view.mouseDown (makeMouse (view, at, juce::ModifierKeys::rightButtonModifier));
        view.mouseUp (makeMouse (view, at, juce::ModifierKeys::rightButtonModifier));
    }

    REQUIRE (proc.undo());
    REQUIRE (proc.undo());
    CHECK_FALSE (proc.canUndo());
    CHECK (param (proc, 0, "b2_type") == Catch::Approx (type0));
}

TEST_CASE ("FX-Undo: Dynamic-EQ-Mausrad (Q) fasst Ticks zu einem Undo-Schritt zusammen",
           "[ui][fxdrag][undo]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "dynEq");

    DynamicEqView view (proc, 0);
    view.setSize (820, view.preferredHeight());

    const auto q0 = param (proc, 0, "b2_q");
    const auto at = view.bandCentre (1);
    const auto storesBefore = proc.getFxChainStoreCount();

    for (int i = 0; i < 4; ++i)
        view.mouseWheelMove (makeWheelMouse (view, at, i), wheelUp());

    // Im Schub: Wert live, keine Kette im Zustand, der Schritt ist noch offen.
    CHECK (param (proc, 0, "b2_q") > q0);
    CHECK (proc.getFxChainStoreCount() == storesBefore);

    view.closeWheelEdit();

    CHECK (proc.getFxChainStoreCount() - storesBefore == 1);
    CHECK (storedParam (proc, 0, "b2_q") == Catch::Approx (param (proc, 0, "b2_q")).margin (1.0e-3));
    REQUIRE (proc.canUndo());

    REQUIRE (proc.undo());
    CHECK (param (proc, 0, "b2_q") == Catch::Approx (q0).margin (1.0e-4));
    CHECK_FALSE (proc.canUndo());

    SECTION ("Eine andere Aktion (Rechtsklick) beendet den Rad-Schritt")
    {
        proc.redo();

        for (int i = 4; i < 7; ++i)
            view.mouseWheelMove (makeWheelMouse (view, at, i), wheelUp());

        view.mouseDown (makeMouse (view, at, juce::ModifierKeys::rightButtonModifier));
        view.mouseUp (makeMouse (view, at, juce::ModifierKeys::rightButtonModifier));

        // Rechtsklick = ein eigener Schritt, davor der Rad-Schub (plus der redo-Stand).
        REQUIRE (proc.undo());
        REQUIRE (proc.undo());
        REQUIRE (proc.undo());
        CHECK_FALSE (proc.canUndo());
    }

    SECTION ("Die Frist schliesst den Schritt von selbst")
    {
        proc.redo();
        view.mouseWheelMove (makeWheelMouse (view, at, 10), wheelUp());

        const auto start = juce::Time::getMillisecondCounter();

        while (juce::Time::getMillisecondCounter() - start < (juce::uint32) (ModuleStructureView::wheelCoalesceMs + 250))
            juce::MessageManager::getInstance()->runDispatchLoopUntil (20);

        CHECK (storedParam (proc, 0, "b2_q") == Catch::Approx (param (proc, 0, "b2_q")).margin (1.0e-3));
    }
}

TEST_CASE ("FX-Undo: ModuleCard getippter Wert ist ein Undo-Schritt je Wert", "[ui][fxdrag][undo]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "eq");

    NullListener listener;
    ModuleCard card (proc, 0, listener);
    card.setSize (900, card.preferredHeight());

    auto* knob = dynamic_cast<juce::Slider*> (card.findChildWithID ("fx_p0"));
    REQUIRE (knob != nullptr);

    const auto& desc = proc.getModule (0)->params()[0];
    const auto range = (double) desc.maxValue - (double) desc.minValue;
    const auto start = proc.getModuleParam (0, 0);

    REQUIRE_FALSE (proc.canUndo());

    knob->setValue ((double) desc.minValue + 0.4 * range, juce::sendNotificationSync);
    const auto first = proc.getModuleParam (0, 0);
    knob->setValue ((double) desc.minValue + 0.6 * range, juce::sendNotificationSync);

    REQUIRE (proc.undo());
    CHECK (proc.getModuleParam (0, 0) == Catch::Approx (first).margin (1.0e-4));
    REQUIRE (proc.undo());
    CHECK (proc.getModuleParam (0, 0) == Catch::Approx (start).margin (1.0e-4));
    CHECK_FALSE (proc.canUndo());

    // Auch Tippen, das JUCE als kurzen Drag meldet, bleibt ein Schritt.
    knob->onDragStart();
    knob->setValue ((double) desc.minValue + 0.5 * range, juce::sendNotificationSync);
    knob->onDragEnd();

    REQUIRE (proc.undo());
    CHECK (proc.getModuleParam (0, 0) == Catch::Approx (start).margin (1.0e-4));
    CHECK_FALSE (proc.canUndo());
}

TEST_CASE ("FX-Undo: ModuleCard-Mausrad fasst Ticks zu einem Undo-Schritt zusammen",
           "[ui][fxdrag][undo]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "eq");

    NullListener listener;
    ModuleCard card (proc, 0, listener);
    card.setSize (900, card.preferredHeight());

    auto* knob = dynamic_cast<juce::Slider*> (card.findChildWithID ("fx_p0"));
    auto* other = dynamic_cast<juce::Slider*> (card.findChildWithID ("fx_p1"));
    REQUIRE (knob != nullptr);
    REQUIRE (other != nullptr);

    const auto start = proc.getModuleParam (0, 0);
    const auto storesBefore = proc.getFxChainStoreCount();

    for (int i = 0; i < 6; ++i)
        knob->mouseWheelMove (makeWheelMouse (*knob, { 5, 5 }, i), wheelUp());

    const auto moved = proc.getModuleParam (0, 0);
    CHECK (moved != Catch::Approx (start));

    // Im Schub: live, keine Kette im Zustand.
    CHECK (proc.getFxChainStoreCount() == storesBefore);

    card.finishPendingEdit();

    CHECK (proc.getFxChainStoreCount() - storesBefore == 1);
    CHECK (storedParam (proc, 0, proc.getModule (0)->params()[0].id) == Catch::Approx (moved).margin (1.0e-4));

    REQUIRE (proc.undo());
    CHECK (proc.getModuleParam (0, 0) == Catch::Approx (start).margin (1.0e-4));
    CHECK_FALSE (proc.canUndo());

    SECTION ("Ein anderer Regler beendet den Schritt")
    {
        proc.redo();

        const auto otherStart = proc.getModuleParam (0, 1);

        knob->mouseWheelMove (makeWheelMouse (*knob, { 5, 5 }, 20), wheelUp());
        knob->mouseWheelMove (makeWheelMouse (*knob, { 5, 5 }, 21), wheelUp());
        other->mouseWheelMove (makeWheelMouse (*other, { 5, 5 }, 22), wheelUp());
        card.finishPendingEdit();

        // Drei Schritte: der Stand nach dem ersten Rad-Schub (redo), Regler 0, Regler 1.
        REQUIRE (proc.undo());
        CHECK (proc.getModuleParam (0, 1) == Catch::Approx (otherStart).margin (1.0e-4));
        REQUIRE (proc.undo());
        CHECK (proc.getModuleParam (0, 0) == Catch::Approx (moved).margin (1.0e-4));
        REQUIRE (proc.undo());
        CHECK (proc.getModuleParam (0, 0) == Catch::Approx (start).margin (1.0e-4));
        CHECK_FALSE (proc.canUndo());
    }
}

// ---------------------------------------------------------------------------
// Convolver: gedrosselter Kernel-Neuaufbau beim Decay-Zug
// ---------------------------------------------------------------------------
TEST_CASE ("FX-Zug: Convolver-Decay-Zug drosselt den Kernel-Neuaufbau, Endstand exakt",
           "[ui][fxdrag]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "reverb");

    auto* convolver = dynamic_cast<ConvolverModule*> (proc.getModule (0));
    REQUIRE (convolver != nullptr);

    juce::AudioBuffer<float> ir (2, 2400);

    for (int i = 0; i < 2400; ++i)
    {
        ir.setSample (0, i, std::exp (-(float) i / 400.0f) * (i % 7 == 0 ? 1.0f : -0.3f));
        ir.setSample (1, i, ir.getSample (0, (i + 3) % 2400));
    }

    convolver->loadImpulseFromBuffer (ir, 48000.0);

    ConvolverView view (proc, 0);
    view.setSize (820, view.preferredHeight());

    double fakeNow = 1000.0;
    view.setClockForTesting ([&fakeNow] { return fakeNow; });

    std::vector<juce::Point<int>> centres;

    for (auto* child : view.getChildren())
        if (child->getWidth() == 24 && child->getHeight() == 24)
            centres.push_back (child->getBounds().getCentre());

    REQUIRE (centres.size() == 22);

    constexpr int point = 5;
    const auto decayStart = centres[2 * point + 1];
    const auto decay0 = decayPoint (*convolver, point);

    const auto rebuildsBefore = convolver->kernelRebuildCount();
    const auto before  = read (proc);
    const auto version = proc.getStateVersion();

    view.mouseDown (makeMouse (view, decayStart));

    // Zug mit 5 ms je Schritt (250 ms): ohne Drosselung ein Neuaufbau je Schritt.
    for (int i = 1; i <= kSteps; ++i)
    {
        fakeNow += 5.0;
        view.mouseDrag (makeMouse (view, decayStart + juce::Point<int> (0, i / 3)));

        // Die Kurve selbst ist nie verzoegert: das Modul haelt den neuen Wert sofort.
        CHECK (decayPoint (*convolver, point) != Catch::Approx (decay0));
    }

    const auto rebuildsDuring = convolver->kernelRebuildCount() - rebuildsBefore;
    CHECK (rebuildsDuring >= 1);              // Live-Rueckmeldung bleibt
    CHECK (rebuildsDuring <= kSteps / 2);     // Kosten sind begrenzt (hier ca. 1 je 50 ms)

    // refresh() liest die Kurve aus dem Modul zurueck und veraendert sie nicht.
    const auto beforeRefresh = decayPoint (*convolver, point);
    view.refresh();
    CHECK (decayPoint (*convolver, point) == Catch::Approx (beforeRefresh));

    // Steht noch ein Kernel aus, holt ihn ein spaeter refresh() nach (Timer der Seite).
    fakeNow += 5.0;
    view.mouseDrag (makeMouse (view, decayStart + juce::Point<int> (0, kSteps / 3 + 4)));
    const bool pendingBeforeTimer = convolver->hasPendingKernelRebuild();
    fakeNow += ConvolverView::kernelThrottleMs + 1.0;
    view.refresh();
    CHECK_FALSE (convolver->hasPendingKernelRebuild());
    CHECK (decayPoint (*convolver, point) != Catch::Approx (decay0));
    juce::ignoreUnused (pendingBeforeTimer);

    // Noch ein Schritt ohne Zeitvorschub: Kernel veraltet, bis das Zugende ihn baut.
    fakeNow += 1.0;
    view.mouseDrag (makeMouse (view, decayStart + juce::Point<int> (0, kSteps / 3 + 8)));
    const auto finalCurve = decayPoint (*convolver, point);
    CHECK (convolver->hasPendingKernelRebuild());

    const auto rebuildsAtEnd = convolver->kernelRebuildCount();

    view.mouseUp (makeMouse (view, decayStart + juce::Point<int> (0, kSteps / 3 + 8)));

    CHECK_FALSE (convolver->hasPendingKernelRebuild());
    CHECK (convolver->kernelRebuildCount() == rebuildsAtEnd + 1);
    CHECK (decayPoint (*convolver, point) == Catch::Approx (finalCurve));
    CHECK (storedDecay (proc, point) == Catch::Approx (finalCurve).margin (1.0e-5));

    const auto after = read (proc);
    CHECK (after.writeBack - before.writeBack == 1);
    CHECK (after.store - before.store == 1);
    CHECK (proc.getStateVersion() != version);
    REQUIRE (proc.undo());
    CHECK_FALSE (proc.canUndo());
}

TEST_CASE ("FX-Undo: Mid/Side-EQ-Mausrad (Q) fasst Ticks zu einem Undo-Schritt zusammen",
           "[ui][fxdrag][undo]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    setUpChain (proc, "mseq");

    auto* module = dynamic_cast<MidSideEqModule*> (proc.getModule (0));
    REQUIRE (module != nullptr);

    juce::ValueTree tree (juce::Identifier ("Module"));

    for (const double f : { 90.0, 700.0, 6000.0 })
    {
        juce::ValueTree band (juce::Identifier ("Band"));
        band.setProperty ("kind", 0, nullptr);
        band.setProperty ("f", f, nullptr);
        band.setProperty ("q", 0.9, nullptr);
        band.setProperty ("g", 2.0, nullptr);
        band.setProperty ("dyn", 0.0, nullptr);
        band.setProperty ("ch", 0, nullptr);
        tree.appendChild (band, nullptr);
    }

    module->setState (tree);
    proc.writeBackModuleStates();

    const auto liveQ = [&]
    {
        auto* m = dynamic_cast<MidSideEqModule*> (proc.getModule (0));
        return (double) m->getState().getChild (1).getProperty ("q");
    };

    const auto storedQ = [&]
    {
        const auto state = proc.captureState();
        return (double) state.fxChain().modules[0].data.getChild (1).getProperty ("q");
    };

    MidSideEqView view (proc, 0);
    view.setSize (820, view.preferredHeight());

    const auto at = view.nodeCentre (1);

    REQUIRE_FALSE (proc.canUndo());

    for (int i = 0; i < 4; ++i)
        view.mouseWheelMove (makeWheelMouse (view, at, i), wheelUp());

    // Im Schub: Modul klingt mit neuem Q, der Ketten-Zustand kommt erst beim Schliessen.
    CHECK (liveQ() > 0.9);

    view.closeWheelEdit();

    CHECK (storedQ() == Catch::Approx (liveQ()).margin (1.0e-6));
    REQUIRE (proc.canUndo());

    REQUIRE (proc.undo());
    CHECK (liveQ() == Catch::Approx (0.9).margin (1.0e-6));
    CHECK_FALSE (proc.canUndo());
}
