// N2 (KEY TRACK, Phase 2): Note-On transponiert KEY-TRACK-Slots, echtzeitsicher.
//
// Zwei Ebenen:
//  - Uebergabe-Bausteine (`KeyNoteMailbox`, `KeyPlanHandoff`): Allokationsfreiheit
//    und Lebensdauer ohne Prozessor.
//  - Prozessor: Aufwaermen, Offset je Note, REPITCH ohne Rendering, kalter Cache.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <cmath>
#include <memory>
#include <thread>
#include <vector>

#include "core/KickState.h"
#include "core/ParameterRegistry.h"
#include "engine/KeyTrackHandoff.h"
#include "engine/KeyTracker.h"
#include "plugin/PluginProcessor.h"

using namespace bfka;
using Catch::Matchers::WithinAbs;

// ---------------------------------------------------------------------------
// Allokationszaehler: der globale `operator new` samt Zaehler steht in
// MultibandModuleTests.cpp (H3). Hier nur der Zugriff. Der Zaehler gilt fuer alle
// Threads; Messungen wiederholen und nehmen das Minimum (Timer-Rauschen).
// ---------------------------------------------------------------------------
extern std::atomic<bool> gCountAllocations;
extern std::atomic<long> gAllocationCount;

namespace
{
    struct AllocationScope
    {
        AllocationScope()  { gAllocationCount.store (0); gCountAllocations.store (true); }
        ~AllocationScope() { gCountAllocations.store (false); }

        long count() const { return gAllocationCount.load(); }
    };
} // namespace

namespace
{
    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    /** Sinus (0,5 s, Amplitude 0,5, mono) als WAV in einem eigenen Temp-Ordner. */
    juce::File writeSine (const juce::String& name, double frequency)
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("bfka-keytrack-live-tests");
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

    constexpr double kC4 = 261.6255653005986;

    /** Spielt `note` im ersten Block (Offset 0) und liefert `numBlocks` Bloecke Kanal 0. */
    std::vector<float> play (PluginProcessor& proc, int note, int numBlocks = 16)
    {
        std::vector<float> out;
        constexpr int blockSize = 512;

        for (int b = 0; b < numBlocks; ++b)
        {
            juce::AudioBuffer<float> buffer (2, blockSize);
            buffer.clear();

            juce::MidiBuffer midi;

            if (b == 0 && note >= 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);

            proc.processBlock (buffer, midi);

            for (int i = 0; i < blockSize; ++i)
                out.push_back (buffer.getSample (0, i));
        }

        return out;
    }

    /** Grundfrequenz aus Nulldurchgaengen (aufsteigend) im Bereich [from, to). */
    double estimateFrequency (const std::vector<float>& signal, int from, int to, double rate = 48000.0)
    {
        int first = -1, last = -1, crossings = 0;

        for (int i = juce::jmax (1, from); i < juce::jmin ((int) signal.size(), to); ++i)
        {
            if (signal[(size_t) i - 1] <= 0.0f && signal[(size_t) i] > 0.0f)
            {
                if (first < 0)
                    first = i;

                last = i;
                ++crossings;
            }
        }

        if (crossings < 3)
            return 0.0;

        return (double) (crossings - 1) * rate / (double) (last - first);
    }

    /** Prozessor mit einem Sinus-Slot (C4), FIX-Grundton C und KEY TRACK an Slot `slot`. */
    void setUpTrackedC (PluginProcessor& proc, int slot, bool tracked = true)
    {
        juce::String error;
        REQUIRE (proc.setSlotSample (slot, writeSine ("c4.wav", kC4), error));
        proc.setKeyMode (KeyChipMode::fixed);
        proc.setKeyFixedRoot (0);   // C: unabhaengig von der Erkennung

        if (tracked)
            proc.setSlotKeyTracked (slot, true);
    }

    void setRepitchMode (PluginProcessor& proc)
    {
        auto state = proc.captureState();
        state.stretchMode() = StretchMode::repitch;
        proc.applyState (state);
    }
} // namespace

// ---------------------------------------------------------------------------
// Bausteine
// ---------------------------------------------------------------------------
TEST_CASE ("KeyTrack Phase 2: Note-Mailbox publiziert ohne Allokation, nur die neueste zaehlt",
           "[keytrack][live]")
{
    KeyNoteMailbox mailbox;

    // Plain atomic store: sperrfrei (static_assert im Header) und ohne `new`.
    {
        AllocationScope scope;

        for (int n = 0; n < 1000; ++n)
            mailbox.publish (n % 128);

        REQUIRE (scope.count() == 0);
    }

    std::uint32_t seen = 0;
    int note = -1;

    REQUIRE (mailbox.poll (note, seen));
    REQUIRE (note == 999 % 128);      // aeltere Noten gehen bewusst verloren
    REQUIRE_FALSE (mailbox.poll (note, seen));

    mailbox.publish (69);
    REQUIRE (mailbox.poll (note, seen));
    REQUIRE (note == 69);
    REQUIRE (mailbox.sequence() == 1001);
}

TEST_CASE ("KeyTrack Phase 2: Plan-Uebergabe haelt Puffer, bis der Audio-Thread sie nicht mehr liest",
           "[keytrack][live]")
{
    KeyPlanHandoff handoff;
    handoff.enterBlock();   // Audio-Thread steckt in einem Block (sonst gaebe (a) sofort frei)

    const auto makePlan = [] (std::weak_ptr<const PreRendered>& weak)
    {
        auto plan = std::make_unique<SlotKeyPlan>();
        plan->root = 0;
        plan->role = Role::rumble;

        auto data = std::make_shared<PreRendered>();
        data->buffer.setSize (1, 64);
        data->buffer.clear();
        weak = data;

        KeyPlanEntry entry;
        entry.offset = -3;
        entry.effectivePitch = -3.0;
        entry.data = data;
        plan->entries.push_back (std::move (entry));
        return plan;
    };

    std::weak_ptr<const PreRendered> bufferA, bufferB, bufferC;

    handoff.publish (1, makePlan (bufferA));
    const auto* planA = handoff.planFor (1);
    REQUIRE (planA != nullptr);
    REQUIRE (planA->serial > 0);

    // Audio-Thread: Eintrag uebernehmen, Zeiger auf den Puffer halten.
    const auto* entryA = planA->find (planA->offsetForNote (69));
    REQUIRE (entryA != nullptr);
    const float* rawPointer = entryA->data->buffer.getReadPointer (0);
    handoff.markInUse (1, planA);

    // Swap: der alte Plan ist ersetzt, aber noch in Benutzung.
    handoff.publish (1, makePlan (bufferB));
    REQUIRE (handoff.planFor (1) != planA);
    REQUIRE (handoff.numRetired (1) == 1);

    // Ohne Epoche-Fortschritt wird nie freigegeben.
    handoff.collect();
    REQUIRE_FALSE (bufferA.expired());
    REQUIRE (rawPointer[0] == 0.0f);   // Puffer weiterhin lesbar

    // Epoche laeuft, aber die Voice liest A noch (inUse): bleibt am Leben.
    handoff.advanceEpoch();
    handoff.advanceEpoch();
    handoff.collect();
    REQUIRE_FALSE (bufferA.expired());

    // Zweiter Swap, A bleibt benutzt, der dazwischenliegende B kann gehen.
    handoff.publish (1, makePlan (bufferC));
    handoff.advanceEpoch();
    handoff.collect();
    REQUIRE_FALSE (bufferA.expired());
    REQUIRE (bufferB.expired());

    // Die Voice wechselt (naechstes Note-On) auf den aktuellen Plan: A wird frei.
    handoff.markInUse (1, handoff.planFor (1));
    handoff.collect();
    REQUIRE (bufferA.expired());
    REQUIRE_FALSE (bufferC.expired());
    REQUIRE (handoff.numRetired (1) == 0);

    // Plan abschalten (nullptr): der aktuelle Plan wird erst nach Epoche freigegeben.
    handoff.publish (1, nullptr);
    REQUIRE (handoff.planFor (1) == nullptr);
    handoff.markInUse (1, nullptr);
    handoff.advanceEpoch();
    handoff.collect();
    REQUIRE (bufferC.expired());
    handoff.leaveBlock();
}

TEST_CASE ("KeyTrack Phase 2 F3: ohne processBlock stauen sich keine ersetzten Plaene", "[keytrack][live]")
{
    KeyPlanHandoff handoff;

    const auto makePlan = []
    {
        auto plan = std::make_unique<SlotKeyPlan>();
        auto data = std::make_shared<PreRendered>();
        data->buffer.setSize (1, 64);

        KeyPlanEntry entry;
        entry.data = data;
        plan->entries.push_back (std::move (entry));
        return plan;
    };

    // Host steht: kein Block, keine Epoche. Ohne "in Benutzung" bleibt nichts zurueck.
    for (int i = 0; i < 50; ++i)
        handoff.publish (3, makePlan());

    REQUIRE (handoff.numRetired (3) == 0);

    // Die Voice liest noch einen Plan: nur dieser eine bleibt stehen.
    handoff.markInUse (3, handoff.planFor (3));

    for (int i = 0; i < 50; ++i)
        handoff.publish (3, makePlan());

    REQUIRE (handoff.numRetired (3) == 1);

    handoff.markInUse (3, nullptr);
    handoff.collect();
    REQUIRE (handoff.numRetired (3) == 0);
}

TEST_CASE ("KeyTrack Phase 2: Plan rechnet den Offset wie KeyTracker", "[keytrack][live]")
{
    SlotKeyPlan plan;
    plan.root = 0;                 // C
    plan.role = Role::rumble;

    REQUIRE (plan.offsetForNote (60) == 0);
    REQUIRE (plan.offsetForNote (69) == -3);   // C -> A: kuerzester Weg
    REQUIRE (plan.offsetForNote (62) == 2);
    REQUIRE (plan.offsetForNote (-1) == 0);

    for (int note = 24; note <= 84; ++note)
        REQUIRE (plan.offsetForNote (note) == KeyTracker::transpositionForPart (0, note, Role::rumble));

    plan.root = -1;
    REQUIRE (plan.offsetForNote (69) == 0);
}

// ---------------------------------------------------------------------------
// Prozessor
// ---------------------------------------------------------------------------
TEST_CASE ("KeyTrack Phase 2: warmer Cache - Note 69 klingt ab der ersten Note -3 Halbtoene (C -> A)",
           "[keytrack][live]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 1);

    REQUIRE (proc.getKeyTrackMask() == (1u << 1));
    REQUIRE (proc.keyTrackWarmupPending() > 0);

    // Aufwaermen: je Tick ein Rendering, alle zwoelf Transpositionen.
    const auto rendersBefore = proc.getPreRenderRenderCount();
    proc.flushKeyTrackWarmup();
    REQUIRE (proc.keyTrackWarmupPending() == 0);

    const auto* plan = proc.getKeyTrackPlan (1);
    REQUIRE (plan != nullptr);
    REQUIRE (plan->entries.size() == 12);
    REQUIRE_FALSE (plan->repitch);

    // Der Eintrag fuer -3 liegt als vorgerenderter Puffer vor (Pitch -3, Stretch 1).
    const auto* minus3 = plan->find (-3);
    REQUIRE (minus3 != nullptr);
    REQUIRE (minus3->data != nullptr);
    REQUIRE_THAT (minus3->effectivePitch, WithinAbs (-3.0, 1.0e-9));

    // Ab hier darf kein Rendering mehr stattfinden - weder im Audio-Thread noch im Tick.
    const auto rendersWarm = proc.getPreRenderRenderCount();
    REQUIRE (rendersWarm >= rendersBefore + 11);   // 12 Transpositionen, der Offset 0 braucht keines

    // ERSTE Note nach dem Aufwaermen: A (69).
    const auto first = play (proc, 69);

    REQUIRE (proc.getSlotKeyOffset (1) == -3);
    REQUIRE_THAT (proc.getSlotKeyPitch (1), WithinAbs (-3.0, 1.0e-9));

    const double expected = kC4 * std::pow (2.0, -3.0 / 12.0);   // 220,0 Hz
    const double measured = estimateFrequency (first, 2048, 9000);
    REQUIRE_THAT (measured, WithinAbs (expected, 2.5));

    proc.keyTrackTick();   // die Note kommt an: alles ist schon im Plan
    REQUIRE (proc.getPreRenderRenderCount() == rendersWarm);

    // Note 60 danach: Offset 0, Grundfrequenz des Samples.
    const auto second = play (proc, 60);
    REQUIRE (proc.getSlotKeyOffset (1) == 0);
    REQUIRE_THAT (estimateFrequency (second, 2048, 9000), WithinAbs (kC4, 3.0));

    REQUIRE (proc.getPreRenderRenderCount() == rendersWarm);
}

TEST_CASE ("KeyTrack Phase 2: REPITCH-Slot bekommt den Offset ohne Rendering", "[keytrack][live]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 1);
    setRepitchMode (proc);

    const auto* plan = proc.getKeyTrackPlan (1);
    REQUIRE (plan != nullptr);
    REQUIRE (plan->repitch);
    REQUIRE (plan->entries.empty());
    REQUIRE (proc.keyTrackWarmupPending() == 0);

    const auto renders = proc.getPreRenderRenderCount();

    const auto out = play (proc, 69);
    proc.keyTrackTick();
    proc.flushKeyTrackWarmup();

    REQUIRE (proc.getSlotKeyOffset (1) == -3);
    REQUIRE_THAT (proc.getSlotKeyPitch (1), WithinAbs (-3.0, 1.0e-9));
    REQUIRE (proc.getPreRenderRenderCount() == renders);

    // Der Offset wirkt am Leseschritt: 220 Hz.
    REQUIRE_THAT (estimateFrequency (out, 1024, 6000), WithinAbs (kC4 * std::pow (2.0, -3.0 / 12.0), 2.5));
}

TEST_CASE ("KeyTrack Phase 2: ungefuehrter Slot bleibt unveraendert, Offset 0 gleicht der Basis",
           "[keytrack][live]")
{
    JuceGuiScope gui;

    // A: Slot nicht KEY-TRACK-gefuehrt.
    PluginProcessor untracked;
    untracked.prepareToPlay (48000.0, 512);
    setUpTrackedC (untracked, 1, false);

    REQUIRE (untracked.getKeyTrackMask() == 0);
    REQUIRE (untracked.getKeyTrackPlan (1) == nullptr);
    REQUIRE (untracked.getPreRenderCapacity() == 16);

    const auto baseline = play (untracked, 69);
    REQUIRE (untracked.getSlotKeyOffset (1) == KickRenderer::kNoKeyOffset);
    REQUIRE (untracked.getKeyNoteMailbox().sequence() == 0);   // keine Veroeffentlichung ohne Tracking
    REQUIRE_THAT (estimateFrequency (baseline, 2048, 9000), WithinAbs (kC4, 3.0));

    // B: gefuehrt, aber Note 60 = Grundton -> Offset 0: Ausgabe wie unbeeinflusst.
    PluginProcessor tracked;
    tracked.prepareToPlay (48000.0, 512);
    setUpTrackedC (tracked, 1, true);
    tracked.flushKeyTrackWarmup();

    // Frischer ungefuehrter Prozessor: die Autogain-Rampe haengt am Vorlauf, deshalb
    // vergleicht jeder Prozessor seinen ERSTEN Kick.
    PluginProcessor plain;
    plain.prepareToPlay (48000.0, 512);
    setUpTrackedC (plain, 1, false);

    const auto atRoot = play (tracked, 60);
    const auto plainRoot = play (plain, 60);

    REQUIRE (tracked.getSlotKeyOffset (1) == 0);
    REQUIRE (atRoot.size() == plainRoot.size());

    double maxDiff = 0.0;

    for (size_t i = 0; i < atRoot.size(); ++i)
        maxDiff = juce::jmax (maxDiff, (double) std::abs (atRoot[i] - plainRoot[i]));

    REQUIRE (maxDiff < 1.0e-6);
}

TEST_CASE ("KeyTrack Phase 2: kalter Cache - erste Note alte Tonhoehe, danach rendert der Tick nach",
           "[keytrack][live]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 1);

    // Kein Aufwaermen: der Plan hat keinen Eintrag fuer -3.
    REQUIRE (proc.getKeyTrackPlan (1)->find (-3) == nullptr);

    const auto renders = proc.getPreRenderRenderCount();
    const auto cold = play (proc, 69);

    // Der Audio-Thread rendert nie: Zaehler unveraendert. Der Miss faellt auf die
    // Rohquelle mit Offset zurueck (Stretch 1): richtige Tonhoehe ohne Rendering (F6).
    REQUIRE (proc.getPreRenderRenderCount() == renders);
    REQUIRE (proc.getSlotKeyOffset (1) == -3);
    REQUIRE_THAT (estimateFrequency (cold, 2048, 9000), WithinAbs (kC4 * std::pow (2.0, -3.0 / 12.0), 2.5));

    // Die Note liegt in der Mailbox; der Tick rendert genau den fehlenden Offset.
    REQUIRE (proc.getKeyNoteMailbox().sequence() == 1);
    proc.keyTrackTick();
    REQUIRE (proc.getPreRenderRenderCount() == renders + 1);
    REQUIRE (proc.getKeyTrackPlan (1)->find (-3) != nullptr);

    // Die naechste Note 69 trifft.
    const auto warm = play (proc, 69);
    REQUIRE (proc.getSlotKeyOffset (1) == -3);
    REQUIRE_THAT (estimateFrequency (warm, 2048, 9000), WithinAbs (kC4 * std::pow (2.0, -3.0 / 12.0), 2.5));
}

TEST_CASE ("KeyTrack Phase 2: Note-On im Audio-Thread allokiert nicht (verglichen mit ungefuehrt)",
           "[keytrack][live]")
{
    JuceGuiScope gui;

    PluginProcessor plain;
    plain.prepareToPlay (48000.0, 512);
    setUpTrackedC (plain, 1, false);

    PluginProcessor tracked;
    tracked.prepareToPlay (48000.0, 512);
    setUpTrackedC (tracked, 1, true);
    tracked.flushKeyTrackWarmup();

    const auto blockWithNote = [] (PluginProcessor& proc, int note)
    {
        juce::AudioBuffer<float> buffer (2, 512);
        buffer.clear();

        juce::MidiBuffer midi;
        midi.ensureSize (256);
        midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);

        AllocationScope scope;
        proc.processBlock (buffer, midi);
        return scope.count();
    };

    // Erster Block ruehrt ggf. Lazy-Init an; danach je Prozessor mehrfach messen und
    // das Minimum nehmen (der Zaehler ist prozessweit, Timer-Threads koennen stoeren).
    blockWithNote (plain, 60);
    blockWithNote (tracked, 60);

    long plainAllocs = 1 << 30, trackedAllocs = 1 << 30;

    for (int run = 0; run < 6; ++run)
    {
        const int note = (run % 2 == 0) ? 69 : 60;
        plainAllocs   = juce::jmin (plainAllocs,   blockWithNote (plain, note));
        trackedAllocs = juce::jmin (trackedAllocs, blockWithNote (tracked, note));
    }

    INFO ("plain=" << plainAllocs << " tracked=" << trackedAllocs);
    REQUIRE (tracked.getSlotKeyOffset (1) != KickRenderer::kNoKeyOffset);
    REQUIRE (trackedAllocs <= plainAllocs);
}

TEST_CASE ("KeyTrack Phase 2: Cache-Kapazitaet waechst mit den KEEP-PITCH-Slots und faellt zurueck",
           "[keytrack][live]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);

    REQUIRE (proc.getPreRenderCapacity() == 16);

    juce::String error;
    REQUIRE (proc.setSlotSample (1, writeSine ("cap-a.wav", kC4), error));
    REQUIRE (proc.setSlotSample (2, writeSine ("cap-b.wav", 2.0 * kC4), error));
    proc.setKeyMode (KeyChipMode::fixed);
    proc.setKeyFixedRoot (0);

    proc.setSlotKeyTracked (1, true);
    REQUIRE (proc.getPreRenderCapacity() == 16 + 12);

    proc.setSlotKeyTracked (2, true);
    REQUIRE (proc.getPreRenderCapacity() == 16 + 24);

    // Alle 24 Transpositionen passen: nach dem Aufwaermen kein Verdraengen.
    proc.flushKeyTrackWarmup();
    REQUIRE (proc.getKeyTrackPlan (1)->entries.size() == 12);
    REQUIRE (proc.getKeyTrackPlan (2)->entries.size() == 12);

    // Slot 2 abschalten: Plan weg, Voice zurueck auf der Basis, Kapazitaet sinkt.
    proc.setSlotKeyTracked (2, false);
    REQUIRE (proc.getKeyTrackPlan (2) == nullptr);
    REQUIRE (proc.getPreRenderCapacity() == 16 + 12);
    REQUIRE (proc.getKeyTrackMask() == (1u << 1));

    proc.setSlotKeyTracked (1, false);
    REQUIRE (proc.getKeyTrackMask() == 0);
    REQUIRE (proc.getPreRenderCapacity() == 16);
}

TEST_CASE ("KeyTrack Phase 2: Plan-Wechsel im laufenden Betrieb gibt alte Plaene nach dem Audio-Takt frei",
           "[keytrack][live]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 1);

    // Aufwaermen veroeffentlicht je Tick einen neuen Plan; der Audio-Thread laeuft mit.
    for (int guard = 0; guard < 64 && proc.keyTrackWarmupPending() > 0; ++guard)
    {
        play (proc, 69, 2);   // Bloecke vorantreiben (Takt) und Note melden
        proc.keyTrackTick();
    }

    REQUIRE (proc.keyTrackWarmupPending() == 0);

    // Noch ein Takt, dann ist nichts Altes mehr uebrig (die Voice liest den aktuellen Plan).
    play (proc, 69, 2);
    proc.keyTrackTick();
    play (proc, 60, 2);
    proc.keyTrackTick();

    REQUIRE (proc.getKeyTrackRetiredCount (1) <= 1);

    // Der aktuelle Plan ist vollstaendig und lesbar.
    const auto* plan = proc.getKeyTrackPlan (1);
    REQUIRE (plan != nullptr);
    REQUIRE (plan->entries.size() == 12);

    for (const auto& entry : plan->entries)
        if (entry.data != nullptr)
            REQUIRE (entry.data->buffer.getNumSamples() > 0);
}

TEST_CASE ("KeyTrack Phase 2 F6: Miss spielt nie die Transposition der vorigen Note", "[keytrack][live]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 1);
    proc.flushKeyTrackWarmup();

    // Note 69 trifft den warmen Eintrag -3.
    play (proc, 69);
    REQUIRE (proc.getSlotKeyOffset (1) == -3);

    // Note 20: Oktav-Angleich ergibt Offset +8, nicht aufgewaermt -> Miss.
    const auto plan = proc.getKeyTrackPlan (1);
    REQUIRE (plan->find (plan->offsetForNote (20)) == nullptr);

    const auto renders = proc.getPreRenderRenderCount();
    const auto out = play (proc, 20);

    REQUIRE (proc.getPreRenderRenderCount() == renders);          // Audio rendert nie
    REQUIRE (proc.getSlotKeyOffset (1) == 8);                     // nicht -3
    REQUIRE_THAT (estimateFrequency (out, 1024, 5000), WithinAbs (kC4 * std::pow (2.0, 8.0 / 12.0), 6.0));
}

TEST_CASE ("KeyTrack Phase 2 F7: hoechstens ein Rendering je Tick, Noten-Fehlgriffe zuerst", "[keytrack][live]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);

    juce::String error;
    REQUIRE (proc.setSlotSample (1, writeSine ("f7-a.wav", kC4), error));
    REQUIRE (proc.setSlotSample (2, writeSine ("f7-b.wav", 2.0 * kC4), error));
    proc.setKeyMode (KeyChipMode::fixed);
    proc.setKeyFixedRoot (0);
    proc.setSlotKeyTracked (1, true);
    proc.setSlotKeyTracked (2, true);

    play (proc, 69, 2);   // beide Slots verfehlen -3

    const auto renders = proc.getPreRenderRenderCount();

    proc.keyTrackTick();
    REQUIRE (proc.getPreRenderRenderCount() == renders + 1);
    proc.keyTrackTick();
    REQUIRE (proc.getPreRenderRenderCount() == renders + 2);

    REQUIRE (proc.getKeyTrackPlan (1)->find (-3) != nullptr);
    REQUIRE (proc.getKeyTrackPlan (2)->find (-3) != nullptr);
}

TEST_CASE ("KeyTrack Phase 2 F4: Offline-Rendering zaehlt die Epoche nicht, processBlock schon",
           "[keytrack][live]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 1);

    const auto before = proc.getKeyTrackEpoch();

    juce::String error;
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getChildFile ("bfka-keytrack-live-tests").getChildFile ("f4-export.wav");
    REQUIRE (proc.exportKickToFile (file, error));
    REQUIRE (proc.getKeyTrackEpoch() == before);

    play (proc, 60, 3);
    REQUIRE (proc.getKeyTrackEpoch() == before + 3);
}

TEST_CASE ("KeyTrack Phase 2 F1/F2: Zustand aus einem fremden Thread - Timer baut auf dem Message-Thread auf",
           "[keytrack][live]")
{
    JuceGuiScope gui;

    juce::MemoryBlock block;
    {
        PluginProcessor source;
        source.prepareToPlay (48000.0, 512);
        setUpTrackedC (source, 1);
        source.getStateInformation (block);
    }

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);

    // Host-Worker: setStateInformation() nicht auf dem Message-Thread.
    std::thread worker ([&] { proc.setStateInformation (block.getData(), (int) block.getSize()); });
    worker.join();

    // Die Plaene wurden nicht im Worker angefasst: nur vorgemerkt.
    REQUIRE (proc.getKeyTrackPlan (1) == nullptr);

    // Nachrichtenschleife pumpen: der Timer (30 Hz) verarbeitet das Flag und waermt auf.
    for (int i = 0; i < 100 && ! (proc.getKeyTrackPlan (1) != nullptr && proc.keyTrackWarmupPending() == 0
                                  && proc.getKeyTrackPlan (1)->entries.size() == 12); ++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (100);

    REQUIRE (proc.getKeyTrackMask() == (1u << 1));
    REQUIRE (proc.getKeyTrackPlan (1) != nullptr);
    REQUIRE (proc.getKeyTrackPlan (1)->entries.size() == 12);
}

// ---------------------------------------------------------------------------
// Host-Automation von Pitch/Stretch (Listener -> Merker -> entprellter Timer-Durchlauf)
// ---------------------------------------------------------------------------
namespace
{
    /** Schreibt einen Parameter in Nutzereinheiten auf einem fremden Thread (wie ein Host-Worker). */
    void automateFromThread (PluginProcessor& proc, const juce::String& id, float engineeringValue)
    {
        const auto* desc = ParameterRegistry::get().find (id);
        REQUIRE (desc != nullptr);
        auto* parameter = proc.parameters().getParameter (id);
        REQUIRE (parameter != nullptr);

        const auto normalised = desc->toNormalised (engineeringValue);
        std::thread ([parameter, normalised] { parameter->setValueNotifyingHost (normalised); }).join();
    }

    void pumpTicks (PluginProcessor& proc, int ticks)
    {
        for (int i = 0; i < ticks; ++i)
            proc.keyTrackTick();
    }
}

TEST_CASE ("KeyTrack Automation: lN_pitch am KEY-TRACK-Slot baut den Plan nach der Beruhigungszeit neu",
           "[keytrack][live][automation]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 1);
    proc.flushKeyTrackWarmup();

    const auto* planBefore = proc.getKeyTrackPlan (1);
    REQUIRE (planBefore != nullptr);
    REQUIRE (planBefore->entries.size() == 12);

    for (const auto& entry : planBefore->entries)
        REQUIRE_THAT (entry.effectivePitch - (double) entry.offset, WithinAbs (0.0, 1.0e-6));

    // Automation von einem fremden Thread: noch keine Arbeit, nur ein Merker.
    const auto captureBefore = proc.getCaptureStateCount();
    automateFromThread (proc, "l1_pitch", 5.0f);
    REQUIRE (proc.getCaptureStateCount() == captureBefore);

    // Innerhalb der Beruhigungszeit (5 Ticks) bleibt der Plan unveraendert.
    pumpTicks (proc, 5);
    REQUIRE (proc.getCaptureStateCount() == captureBefore);

    for (const auto& entry : proc.getKeyTrackPlan (1)->entries)
        REQUIRE_THAT (entry.effectivePitch - (double) entry.offset, WithinAbs (0.0, 1.0e-6));

    // Danach: ein Durchlauf (ein captureState), Plan zum neuen Nutzer-Pitch, Aufwaermen laeuft.
    pumpTicks (proc, 3);
    REQUIRE (proc.getCaptureStateCount() == captureBefore + 1);
    REQUIRE_THAT (proc.getSlotVoiceSettings (1).pitchSemitones, WithinAbs (5.0, 0.01));

    proc.flushKeyTrackWarmup();
    const auto* plan = proc.getKeyTrackPlan (1);
    REQUIRE (plan != nullptr);
    REQUIRE (plan->entries.size() == 12);

    for (const auto& entry : plan->entries)
        REQUIRE_THAT (entry.effectivePitch - (double) entry.offset, WithinAbs (5.0, 0.01));

    // Ohne weitere Aenderung kein weiterer Durchlauf.
    pumpTicks (proc, 30);
    REQUIRE (proc.getCaptureStateCount() == captureBefore + 1);
}

TEST_CASE ("KeyTrack Automation: lN_stretch am KEY-TRACK-Slot wird nachgefuehrt",
           "[keytrack][live][automation]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 1);
    proc.flushKeyTrackWarmup();

    automateFromThread (proc, "l1_stretch", 1.5f);
    pumpTicks (proc, 8);
    proc.flushKeyTrackWarmup();

    const auto* plan = proc.getKeyTrackPlan (1);
    REQUIRE (plan != nullptr);
    REQUIRE (plan->entries.size() == 12);
    REQUIRE_FALSE (plan->rawFallback);

    for (const auto& entry : plan->entries)
    {
        REQUIRE (entry.data != nullptr);   // Stretch != 1: jeder Eintrag ist ein WSOLA-Puffer
        REQUIRE (entry.data->buffer.getNumSamples() > 0);
    }

    REQUIRE_THAT (proc.getSlotVoiceSettings (1).stretchFactor, WithinAbs (1.5, 0.01));
}

TEST_CASE ("KeyTrack Automation: Dauerfahrt innerhalb der Beruhigungszeit rendert nicht je Tick",
           "[keytrack][live][automation]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);

    // Untrackter KEEP-PITCH-Slot: applySlotSettings rendert genau ein Mal (WSOLA).
    setUpTrackedC (proc, 0, false);
    REQUIRE (proc.getSlotPreRenderKey (0) == nullptr);

    const auto rendersBefore  = proc.getPreRenderRenderCount();
    const auto captureBefore  = proc.getCaptureStateCount();

    // Neuer Wert in jedem Tick (10 Ticks): nie 5 ruhige Ticks, nie 15 Ticks Wartezeit.
    for (int i = 1; i <= 10; ++i)
    {
        automateFromThread (proc, "l0_pitch", 0.5f * (float) i);
        proc.keyTrackTick();
    }

    REQUIRE (proc.getPreRenderRenderCount() == rendersBefore);
    REQUIRE (proc.getCaptureStateCount() == captureBefore);
    REQUIRE (proc.getSlotPreRenderKey (0) == nullptr);

    // Ruhe: genau ein Durchlauf mit dem Endwert, genau ein Rendering.
    pumpTicks (proc, 20);

    REQUIRE (proc.getPreRenderRenderCount() == rendersBefore + 1);
    REQUIRE (proc.getCaptureStateCount() == captureBefore + 1);

    const auto* key = proc.getSlotPreRenderKey (0);
    REQUIRE (key != nullptr);
    REQUIRE_THAT (key->pitchSemitones, WithinAbs (5.0, 0.01));
    REQUIRE_THAT (proc.getSlotVoiceSettings (0).pitchSemitones, WithinAbs (5.0, 0.01));
}

TEST_CASE ("KeyTrack Automation: eine endlose Fahrt wird spaetestens nach der Maximalwartezeit angewendet",
           "[keytrack][live][automation]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 0, false);

    const auto captureBefore = proc.getCaptureStateCount();

    for (int i = 1; i <= 40; ++i)
    {
        automateFromThread (proc, "l0_pitch", 0.1f * (float) i);
        proc.keyTrackTick();
    }

    const auto applied = proc.getCaptureStateCount() - captureBefore;
    REQUIRE (applied >= 1);
    REQUIRE (applied <= 3);   // ~alle 15 Ticks, nicht je Tick
}

// ---------------------------------------------------------------------------
// Host-Automation der billigen Slot-Parameter (Vol, Mute, Trim, Fades, ...)
// ---------------------------------------------------------------------------
namespace
{
    void runEmptyBlock (PluginProcessor& proc)
    {
        juce::AudioBuffer<float> buffer (2, 512);
        buffer.clear();
        juce::MidiBuffer midi;
        proc.processBlock (buffer, midi);
    }
}

TEST_CASE ("Slot-Automation: lN_vol erreicht die Voice nach einem Tick, ohne Rendering und ohne captureState",
           "[keytrack][live][automation]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 0, false);

    REQUIRE_THAT (proc.getSlotVoiceSettings (0).gainLinear, WithinAbs (1.0, 1.0e-4));

    const auto rendersBefore = proc.getPreRenderRenderCount();
    const auto captureBefore = proc.getCaptureStateCount();

    automateFromThread (proc, "l0_vol", -12.0f);
    proc.keyTrackTick();   // Audio steht (keine Bloecke): der Tick uebernimmt selbst

    REQUIRE_THAT (proc.getSlotVoiceSettings (0).gainLinear,
                  WithinAbs (std::pow (10.0, -12.0 / 20.0), 1.0e-3));
    REQUIRE (proc.getPreRenderRenderCount() == rendersBefore);
    REQUIRE (proc.getCaptureStateCount() == captureBefore);

    // Jeder weitere Wert wirkt wieder im naechsten Tick (kein Entprellen).
    automateFromThread (proc, "l0_vol", -6.0f);
    proc.keyTrackTick();
    REQUIRE_THAT (proc.getSlotVoiceSettings (0).gainLinear,
                  WithinAbs (std::pow (10.0, -6.0 / 20.0), 1.0e-3));
    REQUIRE (proc.getPreRenderRenderCount() == rendersBefore);
    REQUIRE (proc.getCaptureStateCount() == captureBefore);
}

TEST_CASE ("Slot-Automation: laeuft das Audio, uebernimmt der Audio-Thread am Blockanfang (kein Suspend)",
           "[keytrack][live][automation]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 0, false);

    runEmptyBlock (proc);   // Audio laeuft

    automateFromThread (proc, "l0_vol", -20.0f);
    proc.keyTrackTick();    // legt nur im Briefkasten ab

    REQUIRE_THAT (proc.getSlotVoiceSettings (0).gainLinear, WithinAbs (1.0, 1.0e-4));
    REQUIRE_FALSE (proc.isSuspended());

    runEmptyBlock (proc);   // Blockanfang uebernimmt

    REQUIRE_THAT (proc.getSlotVoiceSettings (0).gainLinear,
                  WithinAbs (std::pow (10.0, -20.0 / 20.0), 1.0e-3));
}

TEST_CASE ("Slot-Automation: Mute, Fade-In und Trim werden uebernommen",
           "[keytrack][live][automation]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 0, false);

    REQUIRE_FALSE (proc.getSlotVoiceSettings (0).mute);
    const auto rendersBefore = proc.getPreRenderRenderCount();
    const auto captureBefore = proc.getCaptureStateCount();

    automateFromThread (proc, "l0_mute", 1.0f);
    automateFromThread (proc, "l0_fadein", 40.0f);
    automateFromThread (proc, "l0_trimstart", 20.0f);
    proc.keyTrackTick();

    const auto& v = proc.getSlotVoiceSettings (0);
    REQUIRE (v.mute);
    REQUIRE (v.fadeIn.lengthSeconds > 0.0);
    REQUIRE (v.trimStartSeconds > 0.0);
    REQUIRE (proc.getPreRenderRenderCount() == rendersBefore);
    REQUIRE (proc.getCaptureStateCount() == captureBefore);
}

TEST_CASE ("Slot-Automation: veralteter Briefkasten-Eintrag ueberholt kein spaeteres direktes Schreiben",
           "[keytrack][live][automation]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 0, false);

    runEmptyBlock (proc);

    automateFromThread (proc, "l0_vol", -20.0f);
    proc.keyTrackTick();                 // im Briefkasten, Audio hat noch nicht uebernommen
    proc.applySlotSettings (0);          // UI-Weg schreibt direkt (gleicher Parameterstand)
    runEmptyBlock (proc);

    REQUIRE_THAT (proc.getSlotVoiceSettings (0).gainLinear,
                  WithinAbs (std::pow (10.0, -20.0 / 20.0), 1.0e-3));
}

TEST_CASE ("Slot-Automation: offener Eintrag ueberholt kein neu geladenes Sample (Trim-Ende)",
           "[keytrack][live][automation]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 512);
    setUpTrackedC (proc, 0, false);   // 0,5 s

    REQUIRE_THAT (proc.getSlotVoiceSettings (0).trimEndSeconds, WithinAbs (0.5, 0.01));

    runEmptyBlock (proc);   // Audio laeuft: der Tick legt nur im Briefkasten ab

    automateFromThread (proc, "l0_vol", -6.0f);
    proc.keyTrackTick();    // Eintrag mit Trim-Ende = alte Laenge steht aus

    // Neues, doppelt so langes Sample, noch bevor ein Block den Eintrag uebernimmt.
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile ("bfka-keytrack-live-tests");
    dir.createDirectory();
    const auto longFile = dir.getChildFile ("long-1s.wav");
    longFile.deleteFile();
    {
        juce::AudioBuffer<float> buffer (1, 48000);

        for (int i = 0; i < 48000; ++i)
            buffer.setSample (0, i, 0.25f * std::sin (0.05f * (float) i));

        std::unique_ptr<juce::FileOutputStream> stream (longFile.createOutputStream());
        REQUIRE (stream != nullptr);
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (format.createWriterFor (stream.get(), 48000.0, 1, 16, {}, 0));
        REQUIRE (writer != nullptr);
        stream.release();
        REQUIRE (writer->writeFromAudioSampleBuffer (buffer, 0, 48000));
    }

    juce::String error;
    REQUIRE (proc.setSlotSample (0, longFile, error));

    runEmptyBlock (proc);   // der Blockanfang darf keinen veralteten Eintrag mehr anwenden

    REQUIRE_THAT (proc.getSlotVoiceSettings (0).trimEndSeconds, WithinAbs (1.0, 0.01));
}
