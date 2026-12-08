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
