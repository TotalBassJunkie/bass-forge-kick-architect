#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>

#include <cmath>
#include <memory>

#include "core/KickState.h"
#include "core/ParameterRegistry.h"
#include "plugin/PluginEditor.h"
#include "plugin/PluginProcessor.h"
#include "ui/FxPage.h"
#include "ui/KickPage.h"
#include "ui/SlotCard.h"

using namespace bfka;
using Catch::Matchers::WithinAbs;

// KICK-Seite (P8): Slot-Karten, Wellenform, Transport und die Prozessor-Haken
// zum Laden/Leeren einzelner Slots.
namespace
{
    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    /** Zeichnet eine Komponente einmal; optional als PNG fuer die Sichtpruefung. */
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

        const auto target = juce::File ("C:/bfka-re").getChildFile ("ui-" + imageName + ".png");
        target.getParentDirectory().createDirectory();

        if (juce::FileOutputStream stream (target); stream.openedOk())
            juce::PNGImageFormat().writeImageToStream (image, stream);
    }

    juce::File testDirectory()
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("bfka-kickpage-tests");
        dir.createDirectory();
        return dir;
    }

    /** Schreibt eine kurze WAV-Datei (0,25 s, 1 kHz) und liefert den Pfad. */
    juce::File writeTestSample (const juce::String& name, double seconds = 0.25,
                                double frequency = 1000.0)
    {
        const auto sampleRate = 48000.0;
        const auto numSamples = (int) (seconds * sampleRate);

        juce::AudioBuffer<float> buffer (1, numSamples);

        for (int i = 0; i < numSamples; ++i)
            buffer.setSample (0, i, 0.8f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                             * frequency * (double) i / sampleRate));

        const auto file = testDirectory().getChildFile (name);
        file.deleteFile();

        std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
        REQUIRE (stream != nullptr);

        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            format.createWriterFor (stream.get(), sampleRate, 1, 16, {}, 0));

        REQUIRE (writer != nullptr);
        stream.release();   // der Writer uebernimmt den Stream

        REQUIRE (writer->writeFromAudioSampleBuffer (buffer, 0, numSamples));
        writer.reset();

        return file;
    }

    float readNormalised (PluginProcessor& proc, const juce::String& id)
    {
        auto* value = proc.parameters().getRawParameterValue (id);
        REQUIRE (value != nullptr);
        return value->load();
    }
} // namespace

TEST_CASE ("KICK-Seite: zwoelf Slot-Karten, Transport und Visualiser zeichnen",
           "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    KickPage page (proc);
    REQUIRE (page.getNumSlotCards() == KickState::kNumSlots);

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
    {
        INFO ("Slot " << slot);
        REQUIRE (page.getSlotCard (slot) != nullptr);
    }

    REQUIRE (page.getSlotCard (-1) == nullptr);
    REQUIRE (page.getSlotCard (KickState::kNumSlots) == nullptr);

    renderOnce (page, 1100, 620);
    page.setLoopEnabled (true);
    page.setLoopEnabled (false);
    renderOnce (page, 1100, 620);
}

TEST_CASE ("KICK-Seite: Sample laden fuellt Slot, Huelle und Karte", "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    const auto file = writeTestSample ("kick-a.wav");
    REQUIRE (file.existsAsFile());

    juce::String error;
    REQUIRE (proc.setSlotSample (3, file, error));
    CHECK (error.isEmpty ());

    // Renderer und Huelle
    CHECK (proc.isSlotFilled (3));
    CHECK (proc.getNumFilledSlots() == 1);
    CHECK_FALSE (proc.isSlotFilled (2));

    const auto& envelope = proc.getSlotEnvelope (3);
    REQUIRE (envelope.valid);
    CHECK (envelope.lengthSeconds > 0.2);
    CHECK (envelope.lengthSeconds < 0.3);
    CHECK (envelope.peak > 0.5f);

    // Zustand: der Slot traegt die Referenz (und damit der Preset-Roundtrip)
    const auto state = proc.captureState ();
    REQUIRE (state.getSample (3).has_value ());
    CHECK (state.getSample (3)->fileName == "kick-a.wav");
    CHECK (state.getSample (3)->isValid ());

    // Karte zeigt Namen und Sample
    KickPage page (proc);
    page.syncFromProcessor ();
    auto* card = page.getSlotCard (3);
    REQUIRE (card != nullptr);
    CHECK (card->hasSample ());

    renderOnce (page, 1100, 620, "kickpage-loaded");

    // Fehlerfaelle
    juce::String missingError;
    CHECK_FALSE (proc.setSlotSample (0, juce::File ("C:/gibt/es/nicht.wav"), missingError));
    CHECK (missingError.isNotEmpty ());

    juce::String slotError;
    CHECK_FALSE (proc.setSlotSample (99, file, slotError));
    CHECK (slotError.isNotEmpty ());
}

TEST_CASE ("KICK-Seite: Slot leeren raeumt Zustand, Huelle und Renderer", "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    const auto file = writeTestSample ("kick-b.wav");

    juce::String error;
    REQUIRE (proc.setSlotSample (5, file, error));
    REQUIRE (proc.isSlotFilled (5));

    proc.clearSlotSample (5);

    CHECK_FALSE (proc.isSlotFilled (5));
    CHECK_FALSE (proc.getSlotEnvelope (5).valid);
    CHECK_FALSE (proc.captureState ().getSample (5).has_value ());

    // Doppeltes Leeren darf nichts kaputt machen.
    proc.clearSlotSample (5);
    proc.clearSlotSample (-1);
    proc.clearSlotSample (99);
}

TEST_CASE ("KICK-Seite: Regler wirken live auf die Voice-Einstellungen", "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    const auto file = writeTestSample ("kick-c.wav");

    juce::String error;
    REQUIRE (proc.setSlotSample (0, file, error));

    CHECK_THAT (proc.getSlotVoiceSettings (0).gainLinear,
                Catch::Matchers::WithinAbs (1.0, 0.01));

    // VOL auf -6 dB
    const auto* volume = ParameterRegistry::get().find ("l0_vol");
    REQUIRE (volume != nullptr);

    if (auto* parameter = proc.parameters().getParameter (volume->id))
        parameter->setValueNotifyingHost (volume->toNormalised (-6.0f));

    proc.applySlotSettings (0);

    // -6 dB -> etwa 0,501 linear
    CHECK_THAT (proc.getSlotVoiceSettings (0).gainLinear,
                Catch::Matchers::WithinAbs (0.501, 0.01));

    // FADE IN auf 25 % der getrimmten Laenge (Sample ist 0,25 s lang)
    const auto* fadeIn = ParameterRegistry::get().find ("l0_fadein");
    REQUIRE (fadeIn != nullptr);

    if (auto* parameter = proc.parameters().getParameter (fadeIn->id))
        parameter->setValueNotifyingHost (fadeIn->toNormalised (25.0f));

    proc.applySlotSettings (0);

    CHECK_THAT (proc.getSlotVoiceSettings (0).fadeIn.lengthSeconds,
                Catch::Matchers::WithinAbs (0.25 * 0.25, 0.01));

    // MUTE und SOLO sind Slot-Parameter und landen im Renderer.
    const auto* mute = ParameterRegistry::get().find ("l0_mute");
    REQUIRE (mute != nullptr);

    if (auto* parameter = proc.parameters().getParameter (mute->id))
        parameter->setValueNotifyingHost (1.0f);

    proc.applySlotSettings (0);

    CHECK (proc.getSlotVoiceSettings (0).mute);
    CHECK (readNormalised (proc, "l0_mute") > 0.5f);

    // Ein zweiter Aufruf darf den Zustand nicht veraendern (idempotent).
    proc.applyAllSlotSettings ();
    CHECK (proc.getSlotVoiceSettings (0).mute);
    CHECK (proc.getSlotVoiceSettings (1).mute == false);
}

TEST_CASE ("KICK-Seite: BPM setzt Tempo, Kick-Laenge und Transport", "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    proc.setBpm (120.0);

    CHECK_THAT (proc.getBpm (), Catch::Matchers::WithinAbs (120.0, 1.0e-9));
    CHECK_THAT (proc.getBeatLengthSeconds (), Catch::Matchers::WithinAbs (0.5, 1.0e-9));
    CHECK_THAT (proc.getKickLengthSeconds (), Catch::Matchers::WithinAbs (0.5, 1.0e-9));

    // Der Zustand traegt das Tempo (Preset-Roundtrip).
    CHECK_THAT (proc.captureState ().getBpm (), Catch::Matchers::WithinAbs (120.0, 1.0e-9));

    // Untergrenze/Obergrenze werden geklemmt.
    proc.setBpm (5.0);
    CHECK_THAT (proc.getBpm (), Catch::Matchers::WithinAbs (20.0, 1.0e-9));

    proc.setBpm (5000.0);
    CHECK_THAT (proc.getBpm (), Catch::Matchers::WithinAbs (960.0, 1.0e-9));
}

TEST_CASE ("KICK-Seite: Rolle, Sperre und KEY-TRACK liegen im Zustand", "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    proc.setSlotRole (3, Role::rumble);
    proc.setSlotLocked (3, true);
    proc.setSlotKeyTracked (3, true);

    auto state = proc.captureState ();
    CHECK (state.getRole (3) == Role::rumble);
    CHECK (state.isLocked (3));
    CHECK (state.isKeyTracked (3));
    CHECK (roleToString (state.getRole (3)) == "RUMBLE");

    proc.setSlotLocked (3, false);
    state = proc.captureState ();
    CHECK_FALSE (state.isLocked (3));
    CHECK (state.isKeyTracked (3));

    // Ausserhalb des Bereichs: kein Absturz, keine Aenderung
    proc.setSlotRole (99, Role::punch);
    proc.setSlotLocked (-1, true);
    CHECK (proc.captureState ().getRole (0) == Role::none);
}

TEST_CASE ("KICK-Seite: Visualiser zeichnet Parts und Summe", "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    const auto fileA = writeTestSample ("kick-d.wav", 0.2, 80.0);
    const auto fileB = writeTestSample ("kick-e.wav", 0.4, 250.0);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, fileA, error));
    REQUIRE (proc.setSlotSample (1, fileB, error));

    proc.setSlotRole (0, Role::punch);
    proc.setSlotRole (1, Role::rumble);

    KickPage page (proc);
    page.syncFromProcessor ();

    auto& vis = page.visualizer ();
    CHECK (vis.viewMode () == KickVisualizer::ViewMode::parts);
    REQUIRE (vis.windowSeconds () > 0.0);

    renderOnce (page, 1100, 620, "kickpage-parts");

    vis.setViewMode (KickVisualizer::ViewMode::sum);
    REQUIRE (vis.viewMode () == KickVisualizer::ViewMode::sum);
    renderOnce (page, 1100, 620, "kickpage-sum");

    // MUTE darf die Summe nicht sprengen.
    if (auto* parameter = proc.parameters().getParameter ("l0_mute"))
        parameter->setValueNotifyingHost (1.0f);

    proc.applySlotSettings (0);
    vis.refresh ();
    renderOnce (page, 1100, 620, "kickpage-sum-muted");
}

TEST_CASE ("KICK-Seite: Anzeigetexte der Regler ohne Rundungsrauschen", "[ui][kickpage]")
{
    // Die Slot-Karte zeigt `ParamDesc::format()` direkt im Textfeld. Werte, die
    // aus der Kurvenumkehr stammen, duerfen nicht als "-0.00" erscheinen.
    const auto* volume = ParameterRegistry::get().find ("l0_vol");
    REQUIRE (volume != nullptr);
    CHECK (volume->format (volume->normalisedDefault()) == "0.00 dB");

    const auto* pitch = ParameterRegistry::get().find ("l0_pitch");
    REQUIRE (pitch != nullptr);
    CHECK (pitch->format (pitch->normalisedDefault()) == "0.00 st");

    const auto* stretch = ParameterRegistry::get().find ("l0_stretch");
    REQUIRE (stretch != nullptr);
    CHECK (stretch->format (stretch->normalisedDefault()) == "1.000 x");

    const auto* trimStart = ParameterRegistry::get().find ("l0_trimstart");
    REQUIRE (trimStart != nullptr);
    CHECK (trimStart->format (trimStart->normalisedDefault()) == "0.0 %");
}

TEST_CASE ("KICK-Seite: Reglertexte der Karte in Anzeige-Einheiten", "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    KickPage page (proc);
    page.syncFromProcessor ();

    auto* card = page.getSlotCard (0);
    REQUIRE (card != nullptr);

    const auto textOf = [card] (const juce::String& id)
    {
        auto* slider = dynamic_cast<juce::Slider*> (card->findChildWithID (id));
        REQUIRE (slider != nullptr);
        return slider->getTextFromValue (slider->getValue ());
    };

    CHECK (textOf ("l0_vol") == "0.00 dB");
    CHECK (textOf ("l0_pitch") == "0.00 st");
    CHECK (textOf ("l0_stretch") == "1.000 x");
    CHECK (textOf ("l0_trimend") == "100.0 %");
    CHECK (textOf ("l0_fadein") == "0.0 %");
}

TEST_CASE ("KICK-Seite: Demo-Kick landet im Zustand und in den Karten", "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    if (! proc.startDemoKick ())
    {
        WARN ("Sample-Library nicht vorhanden - Demo-Kick-Test uebersprungen.");
        return;
    }

    // Der Demo-Kick schreibt seine Referenzen in den Zustand (B-154): die Karten
    // zeigen genau das, was der Renderer spielt.
    const auto state = proc.captureState ();
    auto samplesInState = 0;

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
    {
        if (! state.getSample (slot).has_value ())
            continue;

        ++samplesInState;
        CHECK (state.getSample (slot)->isValid ());
        CHECK (state.getSample (slot)->fileName.isNotEmpty ());
        CHECK (proc.getSlotEnvelope (slot).valid);
    }

    CHECK (samplesInState >= 1);
    CHECK (proc.getNumFilledSlots () >= 1);

    KickPage page (proc);
    page.syncFromProcessor ();

    auto cardsWithSample = 0;

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
        if (page.getSlotCard (slot)->hasSample ())
            ++cardsWithSample;

    CHECK (cardsWithSample == samplesInState);

    renderOnce (page, 1100, 620, "kickpage-demo");
}

TEST_CASE ("KICK-Seite: geladenes Preset spielt seine Samples", "[ui][kickpage]")
{
    JuceGuiScope gui;

    const auto file = writeTestSample ("kick-preset.wav", 0.3, 120.0);
    REQUIRE (file.existsAsFile ());

    const auto presetFile = testDirectory().getChildFile ("kickpage-preset.bfkapreset");
    presetFile.deleteFile ();

    {
        PluginProcessor source;
        source.prepareToPlay (48000.0, 128);

        juce::String error;
        REQUIRE (source.setSlotSample (4, file, error));

        // Ein Slot-Pegel gehoert mit ins Preset und muss zurueckkommen.
        const auto* volume = ParameterRegistry::get().find ("l4_vol");
        REQUIRE (volume != nullptr);

        if (auto* parameter = source.parameters().getParameter (volume->id))
            parameter->setValueNotifyingHost (volume->toNormalised (-9.0f));

        source.applySlotSettings (4);

        PresetInfo info;
        info.name = "Testpreset";
        REQUIRE (source.savePreset (presetFile, info, error));
    }

    REQUIRE (presetFile.existsAsFile ());

    PluginProcessor target;
    target.prepareToPlay (48000.0, 128);
    REQUIRE_FALSE (target.isSlotFilled (4));

    juce::String error;
    REQUIRE (target.loadPreset (presetFile, error));

    // Der Zustand traegt die Referenz ...
    const auto state = target.captureState ();
    REQUIRE (state.getSample (4).has_value ());
    CHECK (state.getSample (4)->fileName == "kick-preset.wav");

    const auto* volume = ParameterRegistry::get().find ("l4_vol");
    REQUIRE (volume != nullptr);
    CHECK_THAT (state.getParam (volume->id),
                WithinAbs (volume->toNormalised (-9.0f), 1.0e-4));

    // ... und der Renderer hat sie geladen (applyState -> loadFromState).
    CHECK (target.isSlotFilled (4));
    CHECK (target.getSlotEnvelope (4).valid);
    CHECK (target.getNumFilledSlots () == 1);

    KickPage page (target);
    page.syncFromProcessor ();
    CHECK (page.getSlotCard (4)->hasSample ());

    presetFile.deleteFile ();
}

TEST_CASE ("KICK-Seite: Editor baut beide Seiten", "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    PluginEditor editor (proc);

    REQUIRE (editor.kickPage () != nullptr);
    REQUIRE (editor.fxPage () != nullptr);
    CHECK (editor.kickPage ()->getNumSlotCards () == KickState::kNumSlots);

    renderOnce (editor, 1180, 720, "editor-kick");

    // Die FX-Seite im Editor bleibt erreichbar und zeichnet (Regressionsschutz
    // fuer den Umbau des Editors auf zwei Seiten-Komponenten).
    renderOnce (*editor.fxPage (), 1100, 620, "editor-fx-page");

    // Zwei Karten einzeln zeichnen (Layout/Skalierung).
    auto* firstCard = editor.kickPage ()->getSlotCard (0);
    auto* lastCard  = editor.kickPage ()->getSlotCard (11);
    REQUIRE (firstCard != nullptr);
    REQUIRE (lastCard != nullptr);

    renderOnce (*firstCard, 320, SlotCard::kPreferredHeight);
    renderOnce (*lastCard, 240, SlotCard::kPreferredHeight);
}

// ---------------------------------------------------------------------------
// Audit M18: kein Coalescing-Verlust im Regel-Schreibpfad
// ---------------------------------------------------------------------------
TEST_CASE ("KICK-Seite M18: 50 Reglerereignisse -> hoechstens ein Visualiser-Refresh je Tick",
           "[ui][kickpage][audit]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    KickPage page (proc);
    page.syncFromProcessor();

    auto* card = page.getSlotCard (0);
    REQUIRE (card != nullptr);

    auto* slider = dynamic_cast<juce::Slider*> (card->findChildWithID ("l0_vol"));
    REQUIRE (slider != nullptr);

    auto& vis = page.visualizer();
    const auto refreshesBefore = vis.refreshCount();

    // Ein Drag: 50 Wertaenderungen.
    for (int i = 0; i < 50; ++i)
        slider->setValue (0.30 + 0.004 * (double) i, juce::sendNotificationSync);

    // Die Parameter wirken sofort ...
    CHECK_THAT (readNormalised (proc, "l0_vol"), WithinAbs (0.30 + 0.004 * 49.0, 1.0e-3));

    // ... der Visualiser wurde aber nicht je Ereignis neu gelesen, nur vorgemerkt.
    CHECK (vis.refreshCount() == refreshesBefore);
    CHECK (page.hasPendingVisualizerRefresh());

    // Ein Tick arbeitet alles mit genau einem Refresh ab.
    page.flushPendingUpdates();
    CHECK (vis.refreshCount() == refreshesBefore + 1);
    CHECK_FALSE (page.hasPendingVisualizerRefresh());

    page.flushPendingUpdates();
    CHECK (vis.refreshCount() == refreshesBefore + 1);
}

// M20: der KEY-Chip ist an die Engine angebunden (KEY TRACK, N2): aktiv, mit Tooltip,
// und ein Klick aendert den Modus im Prozessor.
TEST_CASE ("KICK-Seite: KEY-Chip ist freigeschaltet und verdrahtet (M20)", "[ui][kickpage][keytrack]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    KickPage page (proc);

    REQUIRE (page.keyChipView() != nullptr);
    REQUIRE (page.keyChipView()->isEnabled());
    REQUIRE (page.keyChipView()->getAlpha() == 1.0f);

    const auto tip = page.keyChipView()->getTooltip();
    REQUIRE (tip.containsIgnoreCase ("AUTO"));
    REQUIRE (tip.containsIgnoreCase ("FIX"));
    REQUIRE_FALSE (tip.containsIgnoreCase ("noch nicht"));

    // AUTO -> FIX -> X -> AUTO, jeweils im Prozessor sichtbar.
    REQUIRE (proc.getKeyState().mode() == KeyChipMode::autoDetect);

    REQUIRE (page.keyChipView()->cycleMode());
    CHECK (proc.getKeyState().mode() == KeyChipMode::fixed);
    CHECK (page.keyState().mode() == KeyChipMode::fixed);

    REQUIRE (page.keyChipView()->cycleMode());
    CHECK (proc.getKeyState().mode() == KeyChipMode::off);
    CHECK (proc.getKeyState().chipText() == "X");

    REQUIRE (page.keyChipView()->cycleMode());
    CHECK (proc.getKeyState().mode() == KeyChipMode::autoDetect);
}

TEST_CASE ("KICK-Seite: KEY-Chip FIX + Grundton wirkt im Prozessor", "[ui][kickpage][keytrack]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    KickPage page (proc);

    REQUIRE (page.keyChipView()->chooseRoot (7));   // G
    CHECK (proc.getKeyState().mode() == KeyChipMode::fixed);
    CHECK (proc.getKeyState().effectiveRoot() == 7);
    CHECK (page.keyState().chipText() == "FIX G");

    REQUIRE (page.keyChipView()->chooseRoot (2));   // D
    CHECK (proc.getKeyState().effectiveRoot() == 2);

    // Ungueltige Noten und ein gesperrter Chip aendern nichts.
    CHECK_FALSE (page.keyChipView()->chooseRoot (12));
    CHECK_FALSE (page.keyChipView()->chooseRoot (-1));
    CHECK (proc.getKeyState().effectiveRoot() == 2);

    page.keyChipView()->setEnabled (false);
    CHECK_FALSE (page.keyChipView()->chooseRoot (5));
    CHECK (proc.getKeyState().effectiveRoot() == 2);
}

TEST_CASE ("KICK-Seite: KEY-Chip-Text folgt dem erkannten Grundton eines KEY-TRACK-Slots",
           "[ui][kickpage][keytrack]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    KickPage page (proc);
    page.syncFromProcessor();
    CHECK (page.keyState().chipText() == "AUTO");

    juce::String error;
    proc.setSlotKeyTracked (1, true);
    REQUIRE (proc.setSlotSample (1, writeTestSample ("key-chip-a440.wav", 0.5, 440.0), error));

    page.syncFromProcessor();
    CHECK (page.keyState().detectedRoot() == 9);
    CHECK (page.keyState().chipText() == "A");

    // Leeren nimmt den Grundton wieder weg.
    proc.clearSlotSample (1);
    page.syncFromProcessor();
    CHECK (page.keyState().chipText() == "AUTO");

    // Zustand zurueckspielen (Preset/Undo-Weg): der Chip folgt ohne weiteres Zutun.
    REQUIRE (proc.setSlotSample (1, writeTestSample ("key-chip-a440b.wav", 0.5, 440.0), error));
    auto state = proc.captureState();
    state.setKeyMode ((int) KeyChipMode::off);
    proc.applyState (state);
    page.syncFromProcessor();
    CHECK (page.keyState().mode() == KeyChipMode::off);
    CHECK (page.keyState().chipText() == "X");
}

TEST_CASE ("KICK-Seite: KEY-Chip-Aktualisierung liest den Zustand nicht zusaetzlich",
           "[ui][kickpage][keytrack]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    KickPage page (proc);
    page.syncFromProcessor();

    // Kosten des Visualisers allein: er liest den Zustand nur bei geaenderter
    // Zustandsversion (seit dem Sync oben unveraendert -> kein Lesen).
    const auto visBefore = proc.getCaptureStateCount();
    page.visualizer().refresh();
    const auto visCost = proc.getCaptureStateCount() - visBefore;
    CHECK (visCost == 0);

    // Ein erzwungener Sync (syncFromProcessor) = genau ein Lesen. Chip, Karten und
    // Visualiser nutzen den gelesenen Zustand mit, statt getKeyState()/captureState() zu rufen.
    const auto before = proc.getCaptureStateCount();
    page.syncFromProcessor();
    CHECK (proc.getCaptureStateCount() - before == 1 + visCost);

    // Reines Zeichnen und Abfragen des Chips lesen nie den Zustand.
    const auto beforePaint = proc.getCaptureStateCount();
    renderOnce (page, 1180, 720);
    page.keyChipView()->repaint();
    CHECK (proc.getCaptureStateCount() == beforePaint);
}

// M18: Der Timer-Tick liest den Zustand nur bei geaenderter Zustandsversion.
TEST_CASE ("KICK-Seite: Timer-Ticks ohne Aenderung lesen den Zustand nie (Zustandsversion)",
           "[ui][kickpage][m18]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeTestSample ("kick-version-idle.wav", 0.5), error));

    KickPage page (proc);

    const auto versionBefore = proc.getStateVersion();
    const auto before        = proc.getCaptureStateCount();
    const auto refreshesBefore = page.visualizer().refreshCount();

    for (int i = 0; i < 50; ++i)
    {
        CHECK_FALSE (page.syncIfChanged());
        proc.keyTrackTick();   // der Prozessor-Timer laeuft mit: darf die Version nicht anheben
    }

    CHECK (proc.getCaptureStateCount() == before);
    CHECK (proc.getStateVersion() == versionBefore);

    // Die billigen Teile laufen weiter je Tick (Visualiser: Laengen und Neuzeichnen).
    CHECK (page.visualizer().refreshCount() == refreshesBefore + 50);

    // Reines Zeichnen liest ebenfalls nichts.
    renderOnce (page, 1180, 720);
    CHECK (proc.getCaptureStateCount() == before);
}

TEST_CASE ("KICK-Seite: nach jeder Aenderungsart liest der naechste Tick genau einmal und die UI folgt",
           "[ui][kickpage][m18]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeTestSample ("kick-version-base.wav", 0.5), error));

    KickPage page (proc);

    // Ein Tick: wie viele Zustandslesungen hat er gekostet? Der zweite Tick danach kostet 0.
    const auto tickCost = [&]
    {
        const auto before = proc.getCaptureStateCount();
        page.syncIfChanged();
        return proc.getCaptureStateCount() - before;
    };

    const auto expectOneRead = [&]
    {
        CHECK (tickCost() == 1);
        CHECK (tickCost() == 0);
    };

    // 1) Sample zuweisen (Slot 1, KEY TRACK an, A440): Karte und KEY-Chip folgen.
    auto* card1 = page.getSlotCard (1);
    REQUIRE (card1 != nullptr);
    CHECK_FALSE (card1->hasSample());

    proc.setSlotKeyTracked (1, true);
    REQUIRE (proc.setSlotSample (1, writeTestSample ("kick-version-a440.wav", 0.5, 440.0), error));

    expectOneRead();
    CHECK (card1->hasSample());
    CHECK (page.keyState().chipText() == "A");

    // 2) KEY-TRACK-Schalter aus: der Chip zeigt, was eine frisch gelesene Seite zeigt.
    proc.setSlotKeyTracked (1, false);
    expectOneRead();
    {
        KickPage fresh (proc);
        CHECK (page.keyState().chipText() == fresh.keyState().chipText());
        CHECK (page.keyState().chipText() != "A");
    }

    // 3) Preset/applyState: Modus aus dem Zustand.
    auto state = proc.captureState();
    state.setKeyMode ((int) KeyChipMode::off);
    proc.applyState (state);
    expectOneRead();
    CHECK (page.keyState().mode() == KeyChipMode::off);

    // 4) Undo und Redo (ein Undo-Schritt um eine Modus-Aenderung).
    proc.beginStateEdit ("Test");
    proc.setKeyMode (KeyChipMode::autoDetect);
    proc.endStateEdit();
    expectOneRead();
    CHECK (page.keyState().mode() == KeyChipMode::autoDetect);

    REQUIRE (proc.undo());
    expectOneRead();
    CHECK (page.keyState().mode() == KeyChipMode::off);

    REQUIRE (proc.redo());
    expectOneRead();
    CHECK (page.keyState().mode() == KeyChipMode::autoDetect);

    // 5) Sample leeren.
    proc.clearSlotSample (1);
    expectOneRead();
    CHECK_FALSE (card1->hasSample());

    // 6) Host-Automation von l0_vol (kein Editor-Zug): der Regler folgt nach einem Tick.
    auto* card0 = page.getSlotCard (0);
    REQUIRE (card0 != nullptr);
    auto* volSlider = dynamic_cast<juce::Slider*> (card0->findChildWithID ("l0_vol"));
    REQUIRE (volSlider != nullptr);

    auto* volParam = proc.parameters().getParameter ("l0_vol");
    REQUIRE (volParam != nullptr);

    const auto sliderBefore = volSlider->getValue();
    const float target = std::abs ((float) sliderBefore - 0.2f) > 0.05f ? 0.2f : 0.7f;
    volParam->setValueNotifyingHost (target);

    expectOneRead();
    CHECK_THAT (volSlider->getValue(), WithinAbs ((double) readNormalised (proc, "l0_vol"), 1.0e-3));
    CHECK_THAT (volSlider->getValue(), WithinAbs ((double) target, 1.0e-3));

    // 7) BPM-Setzen aendert den Zustand.
    proc.setBpm (128.0);
    expectOneRead();
}

// H1-Rest: Ein PITCH-/STRETCH-Zug rendert nicht je Schritt per WSOLA, sondern
// einmal am Ende. Nicht-Zug-Aenderungen (Tippen, Doppelklick, Automation) bleiben sofort.
TEST_CASE ("KICK-Seite: PITCH/STRETCH-Zug rendert WSOLA einmal am Zugende (H1)",
           "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeTestSample ("kick-drag-h1.wav", 0.5), error));

    KickPage page (proc);
    page.syncFromProcessor();

    auto* card = page.getSlotCard (0);
    REQUIRE (card != nullptr);

    auto* pitchSlider = dynamic_cast<juce::Slider*> (card->findChildWithID ("l0_pitch"));
    auto* stretchSlider = dynamic_cast<juce::Slider*> (card->findChildWithID ("l0_stretch"));
    REQUIRE (pitchSlider != nullptr);
    REQUIRE (stretchSlider != nullptr);

    const auto* pitchDesc = ParameterRegistry::get().find ("l0_pitch");
    const auto* stretchDesc = ParameterRegistry::get().find ("l0_stretch");
    REQUIRE (pitchDesc != nullptr);
    REQUIRE (stretchDesc != nullptr);

    // Ausgangslage: Rohquelle, nichts vorgerendert.
    REQUIRE (proc.getSlotPreRenderKey (0) == nullptr);
    const auto rendersAtStart = proc.getPreRenderRenderCount();

    // --- Zug ueber PITCH: 40 Schritte -----------------------------------------
    const auto finalPitch = 7.0f;
    pitchSlider->onDragStart();

    for (int i = 1; i <= 40; ++i)
        pitchSlider->setValue ((double) pitchDesc->toNormalised (finalPitch * (float) i / 40.0f),
                               juce::sendNotificationSync);

    // Im Zug: kein WSOLA, der Parameter steht aber schon.
    CHECK (proc.getPreRenderRenderCount() == rendersAtStart);
    CHECK (proc.getSlotPreRenderKey (0) == nullptr);
    CHECK_THAT (readNormalised (proc, "l0_pitch"),
                WithinAbs ((double) pitchDesc->toNormalised (finalPitch), 1.0e-3));

    pitchSlider->onDragEnd();

    // Am Ende: genau ein Rendering, mit dem Endwert.
    CHECK (proc.getPreRenderRenderCount() == rendersAtStart + 1);
    const auto* key = proc.getSlotPreRenderKey (0);
    REQUIRE (key != nullptr);
    CHECK_THAT (key->pitchSemitones, WithinAbs ((double) finalPitch, 0.01));
    CHECK_THAT (key->stretchFactor, WithinAbs (1.0, 1.0e-6));

    // --- Zug ueber STRETCH ----------------------------------------------------
    const auto rendersAfterPitch = proc.getPreRenderRenderCount();
    const auto finalStretch = 1.5f;
    stretchSlider->onDragStart();

    for (int i = 1; i <= 25; ++i)
        stretchSlider->setValue ((double) stretchDesc->toNormalised (1.0f + 0.5f * (float) i / 25.0f),
                                 juce::sendNotificationSync);

    CHECK (proc.getPreRenderRenderCount() == rendersAfterPitch);
    stretchSlider->onDragEnd();

    CHECK (proc.getPreRenderRenderCount() == rendersAfterPitch + 1);
    key = proc.getSlotPreRenderKey (0);
    REQUIRE (key != nullptr);
    CHECK_THAT (key->pitchSemitones, WithinAbs ((double) finalPitch, 0.01));
    CHECK_THAT (key->stretchFactor, WithinAbs ((double) finalStretch, 0.01));

    // Ein Zug ohne Aenderung rendert nichts.
    stretchSlider->onDragStart();
    stretchSlider->onDragEnd();
    CHECK (proc.getPreRenderRenderCount() == rendersAfterPitch + 1);

    // --- Nicht-Zug-Aenderung (Tippen/Doppelklick/Automation): sofort ------------
    const auto rendersBeforeTyped = proc.getPreRenderRenderCount();
    pitchSlider->setValue ((double) pitchDesc->toNormalised (-3.0f), juce::sendNotificationSync);

    CHECK (proc.getPreRenderRenderCount() == rendersBeforeTyped + 1);
    key = proc.getSlotPreRenderKey (0);
    REQUIRE (key != nullptr);
    CHECK_THAT (key->pitchSemitones, WithinAbs (-3.0, 0.01));
}

// M18-Rest: Waehrend eines Zugs liest nichts den ganzen Zustand; ein Zug ist
// genau ein Undo-Schritt.
TEST_CASE ("KICK-Seite: Reglerzug schreibt den vollen Zustand einmal und ist ein Undo-Schritt (M18)",
           "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeTestSample ("kick-drag-m18.wav"), error));

    KickPage page (proc);
    page.syncFromProcessor();

    auto* card = page.getSlotCard (0);
    REQUIRE (card != nullptr);

    auto* slider = dynamic_cast<juce::Slider*> (card->findChildWithID ("l0_vol"));
    REQUIRE (slider != nullptr);

    const auto startValue = readNormalised (proc, "l0_vol");
    REQUIRE_FALSE (proc.canUndo());

    const auto capturesBefore = proc.getCaptureStateCount();

    slider->onDragStart();

    for (int i = 0; i < 60; ++i)
        slider->setValue (0.30 + 0.004 * (double) i, juce::sendNotificationSync);

    // Im Zug: hoechstens der eine Undo-Schnappschuss, keine Zustandslesung je Schritt.
    CHECK (proc.getCaptureStateCount() - capturesBefore <= 1);

    // Die Voice folgt trotzdem live.
    const auto* volDesc = ParameterRegistry::get().find ("l0_vol");
    REQUIRE (volDesc != nullptr);
    CHECK_THAT ((double) proc.getSlotVoiceSettings (0).gainLinear,
                WithinAbs (std::pow (10.0, (double) volDesc->toEngineering ((float) (0.30 + 0.004 * 59.0)) / 20.0),
                           1.0e-3));

    slider->onDragEnd();

    // Zugende: ein weiterer voller Zustand (Pre-Render), insgesamt <= 2.
    CHECK (proc.getCaptureStateCount() - capturesBefore <= 2);

    // Genau ein Undo-Schritt fuer den ganzen Zug.
    REQUIRE (proc.canUndo());
    CHECK (proc.undo());
    CHECK_THAT (readNormalised (proc, "l0_vol"), WithinAbs ((double) startValue, 1.0e-3));
    CHECK_FALSE (proc.canUndo());

    // Ein Klick ohne Aenderung legt keinen Undo-Schritt an.
    proc.redo();
    slider->onDragStart();
    slider->onDragEnd();
    CHECK (proc.canUndo());
    CHECK (proc.undo());
    CHECK_FALSE (proc.canUndo());
}

// Der Automations-Listener darf einen SlotCard-Zug nicht doppeln: Zugende rendert einmal,
// danach loest der Timer (keyTrackTick) keinen zweiten Durchlauf aus.
TEST_CASE ("KICK-Seite: Automations-Listener loest nach einem Reglerzug keinen zweiten Durchlauf aus",
           "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeTestSample ("kick-drag-auto.wav", 0.5), error));

    KickPage page (proc);
    page.syncFromProcessor();

    auto* card = page.getSlotCard (0);
    REQUIRE (card != nullptr);
    auto* pitchSlider = dynamic_cast<juce::Slider*> (card->findChildWithID ("l0_pitch"));
    REQUIRE (pitchSlider != nullptr);
    const auto* pitchDesc = ParameterRegistry::get().find ("l0_pitch");
    REQUIRE (pitchDesc != nullptr);

    const auto rendersAtStart = proc.getPreRenderRenderCount();

    pitchSlider->onDragStart();

    for (int i = 1; i <= 40; ++i)
    {
        pitchSlider->setValue ((double) pitchDesc->toNormalised (7.0f * (float) i / 40.0f),
                               juce::sendNotificationSync);
        proc.keyTrackTick();   // Timer laeuft waehrend des Zugs mit
    }

    for (int i = 0; i < 10; ++i)
        proc.keyTrackTick();

    CHECK (proc.getPreRenderRenderCount() == rendersAtStart);   // im Zug nichts gerendert

    pitchSlider->onDragEnd();
    CHECK (proc.getPreRenderRenderCount() == rendersAtStart + 1);

    // Nach dem Zug: Timer-Ticks sehen keine ausstehende Automation mehr.
    const auto captureAfterDrag = proc.getCaptureStateCount();

    for (int i = 0; i < 30; ++i)
        proc.keyTrackTick();

    CHECK (proc.getPreRenderRenderCount() == rendersAtStart + 1);
    CHECK (proc.getCaptureStateCount() == captureAfterDrag);
}

// Billige Parameter (Vol): ein SlotCard-Zug schreibt selbst; der Timer darf nichts nachziehen,
// nichts rendern und keinen Zustand lesen.
TEST_CASE ("KICK-Seite: Vol-Zug loest keine zusaetzliche Automations-Arbeit aus",
           "[ui][kickpage]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeTestSample ("kick-drag-vol.wav", 0.5), error));

    KickPage page (proc);
    page.syncFromProcessor();

    auto* card = page.getSlotCard (0);
    REQUIRE (card != nullptr);
    auto* volSlider = dynamic_cast<juce::Slider*> (card->findChildWithID ("l0_vol"));
    REQUIRE (volSlider != nullptr);
    const auto* volDesc = ParameterRegistry::get().find ("l0_vol");
    REQUIRE (volDesc != nullptr);

    const auto rendersAtStart = proc.getPreRenderRenderCount();

    volSlider->onDragStart();

    for (int i = 1; i <= 20; ++i)
    {
        volSlider->setValue ((double) volDesc->toNormalised (-3.0f * (float) i / 20.0f),
                             juce::sendNotificationSync);
        proc.keyTrackTick();
    }

    const auto captureDuringDrag = proc.getCaptureStateCount();

    for (int i = 0; i < 10; ++i)
        proc.keyTrackTick();

    CHECK (proc.getCaptureStateCount() == captureDuringDrag);
    CHECK (proc.getPreRenderRenderCount() == rendersAtStart);

    volSlider->onDragEnd();
    const auto captureAfterEnd = proc.getCaptureStateCount();

    for (int i = 0; i < 10; ++i)
        proc.keyTrackTick();

    CHECK (proc.getCaptureStateCount() == captureAfterEnd);
    CHECK (proc.getPreRenderRenderCount() == rendersAtStart);
    CHECK_THAT ((double) proc.getSlotVoiceSettings (0).gainLinear,
                WithinAbs (std::pow (10.0, -3.0 / 20.0), 2.0e-3));
}

// Neuzeichnen nur bei Aenderung: Leerlauf-Ticks fordern weder Seite noch Visualiser an.
TEST_CASE ("KICK-Seite: Leerlauf-Ticks ohne Audio fordern kein Neuzeichnen an",
           "[ui][kickpage][repaint]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeTestSample ("kick-repaint-idle.wav", 0.5), error));

    KickPage page (proc);
    auto& vis = page.visualizer();

    REQUIRE_FALSE (vis.isAnimating());

    const auto fullBefore = page.fullRepaintRequestCount();
    const auto areaBefore = page.areaRepaintRequestCount();
    const auto visBefore  = vis.repaintRequestCount();

    for (int i = 0; i < 50; ++i)
        CHECK_FALSE (page.syncIfChanged());

    CHECK (page.fullRepaintRequestCount() == fullBefore);
    CHECK (page.areaRepaintRequestCount() == areaBefore);
    CHECK (vis.repaintRequestCount() == visBefore);

    // Der MASTER-Regler zeichnet sich selbst; die Seite fordert dafuer nichts an.
    if (auto* master = proc.parameters().getParameter ("master_vol"))
        master->setValueNotifyingHost (0.4f);

    page.syncIfChanged();
    CHECK (page.fullRepaintRequestCount() == fullBefore);
}

TEST_CASE ("KICK-Seite: eine Zustandsaenderung fordert genau ein Seiten-Neuzeichnen an",
           "[ui][kickpage][repaint]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeTestSample ("kick-repaint-change.wav", 0.5), error));

    KickPage page (proc);
    auto& vis = page.visualizer();

    const auto fullBefore = page.fullRepaintRequestCount();
    const auto visBefore  = vis.repaintRequestCount();

    proc.setSlotKeyTracked (0, true);

    CHECK (page.syncIfChanged());
    CHECK (page.fullRepaintRequestCount() == fullBefore + 1);
    CHECK (vis.repaintRequestCount() == visBefore + 1);

    // Der Folge-Tick ohne Aenderung bleibt still.
    CHECK_FALSE (page.syncIfChanged());
    CHECK (page.fullRepaintRequestCount() == fullBefore + 1);
    CHECK (vis.repaintRequestCount() == visBefore + 1);

    // Erzwungener Sync zeichnet die Seite ebenfalls genau einmal.
    page.syncFromProcessor();
    CHECK (page.fullRepaintRequestCount() == fullBefore + 2);
}

TEST_CASE ("KICK-Seite: waehrend eine Stimme laeuft, zeichnet der Visualiser jeden Tick",
           "[ui][kickpage][repaint]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeTestSample ("kick-repaint-play.wav", 2.0), error));

    KickPage page (proc);
    auto& vis = page.visualizer();

    page.syncIfChanged();
    vis.flashFromNow();
    REQUIRE (vis.isAnimating());

    const auto fullBefore = page.fullRepaintRequestCount();
    const auto visBefore  = vis.repaintRequestCount();

    for (int i = 0; i < 5; ++i)
        CHECK_FALSE (page.syncIfChanged());

    // Jeder Tick zeichnet den Visualiser, die Seite bleibt unberuehrt.
    CHECK (vis.repaintRequestCount() == visBefore + 5);
    CHECK (page.fullRepaintRequestCount() == fullBefore);
}
