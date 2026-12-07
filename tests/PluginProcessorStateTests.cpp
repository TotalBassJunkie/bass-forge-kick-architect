#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <cmath>
#include <memory>
#include <utility>

#include "core/KickState.h"
#include "core/ParameterRegistry.h"
#include "plugin/PluginProcessor.h"

using namespace bfka;
using Catch::Matchers::WithinAbs;

// Die Tests bauen echte PluginProcessor-Instanzen. Der APVTS startet einen
// Timer, deshalb braucht die Konsolen-App einen MessageManager.
namespace
{
    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    FxModuleState makeModule (const juce::String& type,
                              float mix = 1.0f,
                              float outGain = 1.0f,
                              bool enabled = true)
    {
        FxModuleState state;
        state.type    = type;
        state.enabled = enabled;
        state.mix     = mix;
        state.outGain = outGain;
        return state;
    }

    void setAttribute (FxModuleState& state, const juce::String& id, double value)
    {
        if (! state.data.isValid())
            state.data = juce::ValueTree (juce::Identifier ("Module"));

        state.data.setProperty (juce::Identifier (id), juce::var (value), nullptr);
    }

    /** 256 (Multiband, linearphasig) + 2048 (Convolver, fester Kopf) = 2304. */
    FxChain makeLatencyChain (bool bypassAll = false)
    {
        FxChain chain;
        chain.bypassAll = bypassAll;

        auto ott = makeModule ("ott");
        setAttribute (ott, "linear", 1.0);
        chain.modules.push_back (std::move (ott));

        auto reverb = makeModule ("reverb");
        setAttribute (reverb, "zeroLat", 0.0);
        chain.modules.push_back (std::move (reverb));

        return chain;
    }

    /** Schreibt eine WAV mit konstantem Pegel (0,25 s) und liefert den Pfad. */
    juce::File writeConstantSample (const juce::String& name, float value)
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("bfka-processor-state-tests");
        dir.createDirectory();

        const auto file = dir.getChildFile (name);
        file.deleteFile();

        constexpr double rate = 48000.0;
        const auto numSamples = (int) (0.25 * rate);

        juce::AudioBuffer<float> buffer (1, numSamples);

        for (int i = 0; i < numSamples; ++i)
            buffer.setSample (0, i, value);

        std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
        REQUIRE (stream != nullptr);

        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            format.createWriterFor (stream.get(), rate, 1, 16, {}, 0));
        REQUIRE (writer != nullptr);
        stream.release();

        REQUIRE (writer->writeFromAudioSampleBuffer (buffer, 0, numSamples));
        writer.reset();

        return file;
    }

    /** Schreibt einen Sinus (0,5 s, Amplitude 0,5) und liefert den Pfad. */
    juce::File writeSineSample (const juce::String& name, double frequency)
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("bfka-processor-state-tests");
        dir.createDirectory();

        const auto file = dir.getChildFile (name);
        file.deleteFile();

        constexpr double rate = 48000.0;
        const auto numSamples = (int) (0.5 * rate);

        juce::AudioBuffer<float> buffer (1, numSamples);

        for (int i = 0; i < numSamples; ++i)
            buffer.setSample (0, i, (float) (0.5 * std::sin (2.0 * juce::MathConstants<double>::pi
                                                              * frequency * (double) i / rate)));

        std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
        REQUIRE (stream != nullptr);

        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            format.createWriterFor (stream.get(), rate, 1, 16, {}, 0));
        REQUIRE (writer != nullptr);
        stream.release();

        REQUIRE (writer->writeFromAudioSampleBuffer (buffer, 0, numSamples));
        writer.reset();

        return file;
    }

    /** Index des ersten Samples ungleich 0 (-1, wenn der Kanal stumm ist). */
    int firstNonSilentSample (const juce::AudioBuffer<float>& buffer)
    {
        for (int n = 0; n < buffer.getNumSamples(); ++n)
            if (buffer.getSample (0, n) != 0.0f)
                return n;

        return -1;
    }

    struct CountingListener final : juce::AudioProcessorListener
    {
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}

        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override
        {
            ++changes;
        }

        int changes = 0;
    };
} // namespace

TEST_CASE ("Prozessor: Zustand mit Slots und FX ueberlebt Speichern/Laden", "[state][plugin]")
{
    JuceGuiScope gui;

    PluginProcessor source;
    source.prepareToPlay (48000.0, 128);

    KickState state;

    SampleRef ref;
    ref.relPath  = "Main - Punches/Techno/Punch Techno 1 150.wav";
    ref.fileName = "Punch Techno 1 150.wav";
    ref.roleId   = "punch";

    state.setSample (2, ref);
    state.setRole (2, Role::punch);
    state.setLocked (2, true);
    state.setKeyTracked (2, true);
    state.setStyleId ("techno");
    state.setPresetName ("Roundtrip");

    auto ott = makeModule ("ott", 0.6f, 1.1f, true);
    setAttribute (ott, "depth", 80.0);
    state.fxChain().modules.push_back (std::move (ott));

    auto reverb = makeModule ("reverb", 0.4f, 0.95f, false);
    setAttribute (reverb, "wet", 25.0);
    reverb.data.setProperty ("ir", "C:/irs/hall.wav", nullptr);
    reverb.data.appendChild (juce::ValueTree ("Eq"), nullptr);
    state.fxChain().modules.push_back (std::move (reverb));

    source.applyState (state);

    juce::MemoryBlock block;
    source.getStateInformation (block);
    REQUIRE (block.getSize() > 0);

    PluginProcessor target;
    target.setStateInformation (block.getData(), (int) block.getSize());

    const auto restored = target.captureState();

    // Slot-Inhalt
    REQUIRE (restored.getSample (2).has_value());
    REQUIRE (restored.getSample (2)->fileName == "Punch Techno 1 150.wav");
    REQUIRE (restored.getRole (2) == Role::punch);
    REQUIRE (restored.isLocked (2));
    REQUIRE (restored.isKeyTracked (2));

    // Meta
    REQUIRE (restored.getStyleId() == "techno");
    REQUIRE (restored.getPresetName() == "Roundtrip");

    // FX-Kette
    REQUIRE (restored.fxChain().modules.size() == 2);
    REQUIRE (restored.fxChain().modules[0].type == "ott");
    REQUIRE_THAT (restored.fxChain().modules[0].mix, WithinAbs (0.6f, 1.0e-6));
    REQUIRE_THAT (restored.fxChain().modules[0].outGain, WithinAbs (1.1f, 1.0e-6));
    REQUIRE_THAT ((double) restored.fxChain().modules[0].data.getProperty ("depth"),
                  WithinAbs (80.0, 1.0e-9));
    REQUIRE (restored.fxChain().modules[1].type == "reverb");
    REQUIRE (! restored.fxChain().modules[1].enabled);
    REQUIRE (restored.fxChain().modules[1].data.getProperty ("ir").toString() == "C:/irs/hall.wav");

    // Und der geladene Prozessor baut die Kette auch wirklich.
    target.prepareToPlay (48000.0, 128);
    REQUIRE (target.getEngineModuleCount() == 2);
}

TEST_CASE ("Prozessor: Sample-Grundton wird beim Laden erkannt und ueberlebt Speichern/Laden",
           "[state][plugin][keytrack]")
{
    JuceGuiScope gui;

    PluginProcessor source;
    source.prepareToPlay (48000.0, 128);

    // Vor dem Laden: unbekannt.
    REQUIRE (source.getSlotRoot (1) == -1);

    juce::String error;
    REQUIRE (source.setSlotSample (1, writeSineSample ("key-a440.wav", 440.0), error));
    REQUIRE (source.getSlotRoot (1) == 9);   // A

    // Stilles Sample: nichts belastbar erkannt -> -1.
    REQUIRE (source.setSlotSample (2, writeConstantSample ("key-silence.wav", 0.0f), error));
    REQUIRE (source.getSlotRoot (2) == -1);

    // Zustand speichern und in einem frischen Prozessor wieder laden.
    juce::MemoryBlock block;
    source.getStateInformation (block);
    REQUIRE (block.getSize() > 0);

    PluginProcessor target;
    target.setStateInformation (block.getData(), (int) block.getSize());

    const auto restored = target.captureState();
    REQUIRE (restored.getSampleRoot (1) == 9);
    REQUIRE (restored.getSampleRoot (2) == -1);

    // Neues Sample ersetzt den Grundton; Leeren setzt ihn zurueck.
    REQUIRE (source.setSlotSample (1, writeSineSample ("key-g392.wav", 392.0), error));
    REQUIRE (source.getSlotRoot (1) == 7);   // G
    source.clearSlotSample (1);
    REQUIRE (source.getSlotRoot (1) == -1);
}

TEST_CASE ("Prozessor: KEY-Chip-Zustand kommt aus dem Kick-Zustand", "[state][plugin][keytrack]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    // Leerer Kick: AUTO ohne erkannten Grundton.
    {
        const auto key = proc.getKeyState();
        REQUIRE (key.mode() == KeyChipMode::autoDetect);
        REQUIRE (key.detectedRoot() == -1);
        REQUIRE (key.effectiveRoot() == -1);
        REQUIRE (key.chipText() == "AUTO");
    }

    juce::String error;
    REQUIRE (proc.setSlotSample (1, writeSineSample ("key-chip-a.wav", 440.0), error));
    proc.setSlotKeyTracked (1, true);

    {
        const auto key = proc.getKeyState();
        REQUIRE (key.detectedRoot() == 9);
        REQUIRE (key.effectiveRoot() == 9);
        REQUIRE (key.chipText() == "A");
    }

    proc.setKeyMode (KeyChipMode::fixed);
    proc.setKeyFixedRoot (7);

    {
        const auto key = proc.getKeyState();
        REQUIRE (key.mode() == KeyChipMode::fixed);
        REQUIRE (key.effectiveRoot() == 7);
        REQUIRE (key.chipText() == "FIX G");
    }

    // Modus und fester Grundton gehen mit dem Zustand durch Speichern/Laden.
    juce::MemoryBlock block;
    proc.getStateInformation (block);

    PluginProcessor other;
    other.setStateInformation (block.getData(), (int) block.getSize());
    REQUIRE (other.getKeyState().mode() == KeyChipMode::fixed);
    REQUIRE (other.getKeyState().fixedRoot() == 7);
    REQUIRE (other.getKeyState().detectedRoot() == 9);
}

TEST_CASE ("Prozessor: prepareToPlay baut die Kette und meldet die Latenz", "[state][plugin]")
{
    JuceGuiScope gui;

    PluginProcessor proc;

    // Vor prepareToPlay: Kette nur im Zustand, keine Engine, keine Latenz.
    proc.applyState (KickState {});
    proc.setFxChain (makeLatencyChain());
    REQUIRE (proc.getEngineModuleCount() == 0);
    REQUIRE (proc.getLatencySamples() == 0);

    proc.prepareToPlay (48000.0, 128);

    REQUIRE (proc.getEngineModuleCount() == 2);
    REQUIRE (proc.getLatencySamples() == 2304);
}

TEST_CASE ("Prozessor: setFxChain aktualisiert Latenz und Engine", "[state][plugin]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    REQUIRE (proc.getEngineModuleCount() == 0);
    REQUIRE (proc.getLatencySamples() == 0);

    proc.setFxChain (makeLatencyChain());
    REQUIRE (proc.getEngineModuleCount() == 2);
    REQUIRE (proc.getLatencySamples() == 2304);

    // Ketten-Bypass haelt die Latenz (die Module bleiben im Raster).
    proc.setFxChain (makeLatencyChain (true));
    REQUIRE (proc.getEngineModuleCount() == 2);
    REQUIRE (proc.getLatencySamples() == 2304);

    // Latenzfreie Kette danach: 0.
    FxChain plain;
    plain.modules.push_back (makeModule ("eq"));
    proc.setFxChain (plain);
    REQUIRE (proc.getEngineModuleCount() == 1);
    REQUIRE (proc.getLatencySamples() == 0);
}

TEST_CASE ("Prozessor: unbekannter Modultyp behaelt seinen Kettenplatz", "[state][plugin]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("voelligNeu"));
    chain.modules.push_back (makeModule ("eq"));

    proc.setFxChain (chain);

    REQUIRE (proc.getEngineModuleCount() == 2);
    REQUIRE (proc.getLatencySamples() == 0);

    // Der Zustand kennt den unbekannten Typ weiterhin.
    const auto state = proc.captureState();
    REQUIRE (state.fxChain().modules.size() == 2);
    REQUIRE (state.fxChain().modules[0].type == "voelligNeu");
}

TEST_CASE ("Prozessor: frischer Zustand hat eine leere Kette", "[state][plugin]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    const auto state = proc.captureState();
    REQUIRE (state.fxChain().modules.empty());
    REQUIRE (! state.fxChain().bypassAll);
    REQUIRE (proc.getEngineModuleCount() == 0);
    REQUIRE (proc.getLatencySamples() == 0);
}

// ---------------------------------------------------------------------------
// Audit M13: Bypass bei gemeldeter Latenz
// ---------------------------------------------------------------------------
TEST_CASE ("Prozessor M13: Bypass bei Latenz > 0 ohne Assert, Ausgabe stumm", "[state][plugin][audit]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    proc.setFxChain (makeLatencyChain());
    REQUIRE (proc.getLatencySamples() > 0);

    juce::AudioBuffer<float> buffer (2, 128);

    for (int ch = 0; ch < 2; ++ch)
        for (int n = 0; n < 128; ++n)
            buffer.setSample (ch, n, 1.0f);

    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0);

    // Der JUCE-Standard haette hier `jassert (getLatencySamples() == 0)` ausgeloest.
    proc.processBlockBypassed (buffer, midi);

    for (int ch = 0; ch < 2; ++ch)
        for (int n = 0; n < 128; ++n)
            REQUIRE (buffer.getSample (ch, n) == 0.0f);

    REQUIRE (midi.isEmpty());
}

// ---------------------------------------------------------------------------
// Audit M14: MIDI-Trigger sample-genau und konsumiert
// ---------------------------------------------------------------------------
TEST_CASE ("Prozessor M14: Note-On triggert im selben Block am Sample-Offset", "[state][plugin][audit]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeConstantSample ("m14-const.wav", 0.5f), error));

    juce::AudioBuffer<float> buffer (2, 512);
    buffer.clear();

    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 100);

    proc.processBlock (buffer, midi);

    // Erster hoerbarer Sample genau am Offset, nicht erst im Folgeblock.
    REQUIRE (firstNonSilentSample (buffer) == 100);
    REQUIRE (buffer.getSample (0, 511) != 0.0f);

    // Das Instrument konsumiert die Ereignisse.
    REQUIRE (midi.isEmpty());
    REQUIRE (proc.getLastNote() == 36);

    // Note-On am Blockanfang: sofort hoerbar.
    juce::AudioBuffer<float> second (2, 512);
    second.clear();

    juce::MidiBuffer midiAtStart;
    midiAtStart.addEvent (juce::MidiMessage::noteOn (1, 38, (juce::uint8) 100), 0);

    proc.processBlock (second, midiAtStart);
    REQUIRE (firstNonSilentSample (second) == 0);
}

TEST_CASE ("Prozessor M14: All-Notes-Off stoppt den Kick am Sample-Offset", "[state][plugin][audit]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeConstantSample ("m14-const2.wav", 0.5f), error));

    juce::MidiBuffer start;
    start.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0);

    juce::AudioBuffer<float> first (2, 512);
    first.clear();
    proc.processBlock (first, start);
    REQUIRE (first.getSample (0, 511) != 0.0f);

    juce::MidiBuffer stop;
    stop.addEvent (juce::MidiMessage::allNotesOff (1), 64);

    juce::AudioBuffer<float> second (2, 512);
    second.clear();
    proc.processBlock (second, stop);

    REQUIRE (second.getSample (0, 63) != 0.0f);

    for (int n = 64; n < 512; ++n)
        REQUIRE (second.getSample (0, n) == 0.0f);

    REQUIRE (stop.isEmpty());
    REQUIRE (proc.getLastNote() == -1);
}

// ---------------------------------------------------------------------------
// Audit N2: MIDI-Modi sind im processBlock verdrahtet
// ---------------------------------------------------------------------------
TEST_CASE ("Prozessor N2: SINGLE loest bei gehaltener Note nicht aus, POLY schon", "[state][plugin][audit]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);

    juce::String error;
    REQUIRE (proc.setSlotSample (0, writeConstantSample ("n2-const.wav", 0.5f), error));

    const auto runBlock = [&proc] (juce::MidiBuffer& midi)
    {
        juce::AudioBuffer<float> buffer (2, 512);
        buffer.clear();
        proc.processBlock (buffer, midi);
        return firstNonSilentSample (buffer);
    };

    // Kick ausklingen lassen (Beat 0.4 s = 19200 Samples ~ 38 Bloecke).
    const auto letRingOut = [&runBlock]
    {
        for (int i = 0; i < 80; ++i)
        {
            juce::MidiBuffer none;
            runBlock (none);
        }
    };

    // POLY (Standard): zweite Note-On bei gehaltener erster loest aus.
    {
        juce::MidiBuffer first;
        first.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0);
        REQUIRE (runBlock (first) == 0);
        letRingOut();

        juce::MidiBuffer second;
        second.addEvent (juce::MidiMessage::noteOn (1, 38, (juce::uint8) 100), 0);
        REQUIRE (runBlock (second) == 0);

        juce::MidiBuffer off;
        off.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        runBlock (off);
    }

    // SINGLE (Index 3 -> normalisiert 1.0).
    auto* mode = proc.parameters().getParameter ("midi_mode");
    REQUIRE (mode != nullptr);
    mode->setValueNotifyingHost (1.0f);

    juce::MidiBuffer first;
    first.addEvent (juce::MidiMessage::noteOn (1, 36, (juce::uint8) 100), 0);
    REQUIRE (runBlock (first) == 0);
    letRingOut();

    // Note 36 wird noch gehalten: die zweite Note-On loest nicht aus.
    juce::MidiBuffer second;
    second.addEvent (juce::MidiMessage::noteOn (1, 38, (juce::uint8) 100), 0);
    REQUIRE (runBlock (second) < 0);

    // Beide loslassen: die naechste Note loest wieder aus.
    juce::MidiBuffer offs;
    offs.addEvent (juce::MidiMessage::noteOff (1, 36), 0);
    offs.addEvent (juce::MidiMessage::noteOff (1, 38), 1);
    runBlock (offs);

    juce::MidiBuffer third;
    third.addEvent (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 100), 0);
    REQUIRE (runBlock (third) == 0);

    // All-Notes-Off setzt den Halte-Zustand zurueck.
    letRingOut();
    juce::MidiBuffer panic;
    panic.addEvent (juce::MidiMessage::allNotesOff (1), 0);
    runBlock (panic);

    juce::MidiBuffer fourth;
    fourth.addEvent (juce::MidiMessage::noteOn (1, 41, (juce::uint8) 100), 0);
    REQUIRE (runBlock (fourth) == 0);
}

// ---------------------------------------------------------------------------
// Audit M16: prepareToPlay ohne Dateisystem-Zugriff / ohne Host-Meldung bei
// unveraenderter Latenz
// ---------------------------------------------------------------------------
TEST_CASE ("Prozessor M16: Content-Root steht nach dem Konstruktor, prepareToPlay meldet nichts",
           "[state][plugin][audit]")
{
    JuceGuiScope gui;

    PluginProcessor proc;

    // Aufgeloest im Konstruktor (Message-Thread), nicht erst in prepareToPlay.
    const auto rootBefore = proc.getContentRoot();
    REQUIRE (rootBefore != juce::File());

    CountingListener listener;
    proc.addListener (&listener);

    proc.prepareToPlay (48000.0, 256);
    proc.prepareToPlay (44100.0, 512);

    // Leere Kette: Latenz bleibt 0, also kein `updateHostDisplay()` aus prepare.
    REQUIRE (listener.changes == 0);
    REQUIRE (proc.getContentRoot() == rootBefore);

    proc.removeListener (&listener);
}

TEST_CASE ("Prozessor: Parameter zeigen Text und Booleans sind diskret (M15)", "[plugin][m15]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    auto& apvts = proc.parameters();

    // Volume: Anzeige in dB statt 0..1-Rohwert.
    auto* vol = apvts.getParameter ("l0_vol");
    REQUIRE (vol != nullptr);
    REQUIRE (vol->getCurrentValueAsText().contains ("dB"));

    // Mute: zwei Stufen, Text ON/OFF.
    auto* mute = apvts.getParameter ("l0_mute");
    REQUIRE (mute != nullptr);
    REQUIRE (mute->getNumSteps() == 2);
    mute->setValueNotifyingHost (1.0f);
    REQUIRE (mute->getCurrentValueAsText() == "ON");
    mute->setValueNotifyingHost (0.0f);
    REQUIRE (mute->getCurrentValueAsText() == "OFF");

    // Alle Registry-IDs sind weiterhin vorhanden (Reihenfolge/IDs unveraendert).
    REQUIRE (apvts.getParameter ("fx7_p13") != nullptr);
    REQUIRE (proc.getParameters().size() == ParameterRegistry::get().size());
}
