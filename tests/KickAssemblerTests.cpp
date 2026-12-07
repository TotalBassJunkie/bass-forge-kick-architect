#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

#include "core/ParameterRegistry.h"
#include "engine/KickAssembler.h"
#include "engine/KickRenderer.h"

using namespace bfka;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double kSampleRate = 48000.0;
    constexpr int    kBlockSize  = 512;

    /** Schreibt ein kurzes WAV (Sinus) an den angegebenen Ort. */
    juce::File writeSine (const juce::File& root, const juce::String& relPath,
                          double frequency, double seconds, float amplitude)
    {
        const auto file = root.getChildFile (relPath);
        file.getParentDirectory().createDirectory();

        const auto numSamples = (int) (seconds * kSampleRate);

        juce::AudioBuffer<float> buffer (2, numSamples);

        for (int ch = 0; ch < 2; ++ch)
        {
            auto* data = buffer.getWritePointer (ch);

            for (int n = 0; n < numSamples; ++n)
                data[n] = amplitude * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                        * frequency * n / kSampleRate);
        }

        juce::WavAudioFormat format;
        std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());

        if (stream == nullptr)
            return {};

        std::unique_ptr<juce::AudioFormatWriter> writer (
            format.createWriterFor (stream.get(), kSampleRate, 2, 24, {}, 0));

        if (writer == nullptr)
            return {};

        stream.release();   // der Writer besitzt den Stream jetzt
        writer->writeFromAudioSampleBuffer (buffer, 0, numSamples);
        writer.reset();

        return file;
    }

    /** Erzeugt eine Mini-Library mit der erwarteten Ordnerstruktur. */
    juce::File makeMiniLibrary()
    {
        auto root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getChildFile ("bfka-assembler-test");
        root.deleteRecursively();
        root.createDirectory();

        writeSine (root, "Main - Punches/Techno/Punch Test 1 150.wav", 80.0,  0.20, 0.5f);
        writeSine (root, "Main - Rumbles/Rumbles (Techno)/Rumble Test 1 150.wav", 50.0, 0.40, 0.4f);
        writeSine (root, "Transients (Clicks)/Transient Click Test 1 150.wav", 3000.0, 0.02, 0.6f);

        return root;
    }

    double peakOf (const juce::AudioBuffer<float>& buffer)
    {
        double peak = 0.0;

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            peak = juce::jmax (peak, (double) buffer.getMagnitude (ch, 0, buffer.getNumSamples()));

        return peak;
    }
}

TEST_CASE ("Assembler baut einen spielbaren Kick aus der Library", "[engine][assembler]")
{
    const auto root = makeMiniLibrary();
    REQUIRE (root.isDirectory());

    KickRenderer renderer;
    renderer.prepare (kSampleRate, kBlockSize);

    KickAssembler assembler;
    juce::StringArray warnings;

    const auto ok = assembler.buildDemoKick (root, renderer, warnings);

    INFO ("Warnungen: " << warnings.joinIntoString ("; "));
    REQUIRE (ok);
    REQUIRE (warnings.isEmpty());

    renderer.noteOn();
    REQUIRE (renderer.isPlaying());

    // Einen kompletten Beat rendern und pruefen, dass Ton herauskommt.
    // Der Renderer arbeitet blockweise (max. `maxBlockSize` Samples je Aufruf),
    // deshalb wird wie im Host in 512er-Blöcken gerendert.
    const auto beatSamples = (int) std::lround (renderer.beatLengthSeconds() * kSampleRate);
    REQUIRE (beatSamples > 0);

    juce::AudioBuffer<float> buffer (2, beatSamples);
    buffer.clear();

    for (int offset = 0; offset < beatSamples; offset += kBlockSize)
        renderer.renderNextBlock (buffer, offset, juce::jmin (kBlockSize, beatSamples - offset));

    const auto peak = peakOf (buffer);
    INFO ("Spitzenwert: " << peak);
    REQUIRE (peak > 0.01);
    REQUIRE (peak < 8.0);          // kein Ausreisser

    // Nach dem Beat laeuft er aus und ist danach still (KICK LENGTH = 1 BEAT).
    juce::AudioBuffer<float> after (2, 256);
    after.clear();
    renderer.renderNextBlock (after, 0, 256);
    INFO ("Peak nach dem Beat: " << peakOf (after));
    REQUIRE (peakOf (after) < 1.0e-4);
    REQUIRE_FALSE (renderer.isPlaying());

    root.deleteRecursively();
}

TEST_CASE ("Assembler meldet eine fehlende Library statt abzustuerzen", "[engine][assembler]")
{
    auto missing = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("bfka-gibt-es-nicht");

    KickRenderer renderer;
    renderer.prepare (kSampleRate, kBlockSize);

    KickAssembler assembler;
    juce::StringArray warnings;

    REQUIRE_FALSE (assembler.buildDemoKick (missing, renderer, warnings));
    REQUIRE_FALSE (warnings.isEmpty());
    REQUIRE_FALSE (renderer.isPlaying());
}

TEST_CASE ("Slot-Parameter werden in Anzeigewerte uebersetzt", "[engine][assembler]")
{
    KickState state;

    // Werkseinstellungen: 0 dB, kein Trim, keine Fades.
    const auto defaults = KickAssembler::voiceSettingsForSlot (state, 0, 1.0);
    REQUIRE_THAT (defaults.gainLinear, WithinAbs (1.0f, 1.0e-3));
    REQUIRE_THAT (defaults.trimStartSeconds, WithinAbs (0.0, 1.0e-9));
    REQUIRE_FALSE (defaults.mute);
    REQUIRE_FALSE (defaults.solo);

    // Mute und Solo werden durchgereicht.
    state.setParam ("l2_mute", 1.0f);
    state.setParam ("l2_solo", 1.0f);

    const auto muted = KickAssembler::voiceSettingsForSlot (state, 2, 1.0);
    REQUIRE (muted.mute);
    REQUIRE (muted.solo);

    // Trim-Ende 50 % einer 2-Sekunden-Datei = 1 Sekunde.
    state.setParam ("l3_trimend", 0.5f);
    const auto trimmed = KickAssembler::voiceSettingsForSlot (state, 3, 2.0);
    REQUIRE_THAT (trimmed.trimEndSeconds, WithinAbs (1.0, 1.0e-6));
}

TEST_CASE ("Sample-Referenzen werden relativ zur Library aufgeloest", "[engine][assembler]")
{
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getChildFile ("bfka-resolve-test");
    root.deleteRecursively();
    root.createDirectory();

    const auto relative = writeSine (root, "Main - Punches/Techno/P 1 150.wav", 100.0, 0.05, 0.5f);
    REQUIRE (relative.existsAsFile());

    SampleRef ref;
    ref.relPath = "Main - Punches/Techno/P 1 150.wav";
    REQUIRE (KickAssembler::resolveSampleFile (ref, root) == relative);

    // Unbekannter Pfad -> leere Datei.
    SampleRef missing;
    missing.relPath = "gibt/es/nicht.wav";
    REQUIRE_FALSE (KickAssembler::resolveSampleFile (missing, root).existsAsFile());

    // Absolute Referenz gewinnt, wenn der relative Pfad nicht existiert.
    SampleRef absolute;
    absolute.relPath = "gibt/es/nicht.wav";
    absolute.absPath = relative.getFullPathName();
    REQUIRE (KickAssembler::resolveSampleFile (absolute, root) == relative);

    root.deleteRecursively();
}

// ---------------------------------------------------------------------------
// H1: KEEP PITCH ist ueber den Assembler angeschlossen
// ---------------------------------------------------------------------------
namespace
{
    /** Nulldurchgaenge mit Hysterese in den ersten `numSamples` Samples. */
    int countCrossings (const juce::AudioBuffer<float>& buffer, int numSamples, float threshold)
    {
        int crossings = 0;
        int lastSign = 0;

        for (int i = 0; i < numSamples; ++i)
        {
            const auto v = buffer.getSample (0, i);
            const int sign = v > threshold ? 1 : (v < -threshold ? -1 : 0);

            if (sign == 0)
                continue;

            if (lastSign != 0 && sign != lastSign)
                ++crossings;

            lastSign = sign;
        }

        return crossings;
    }

    struct SlotMeasurement
    {
        int    crossings = 0;   ///< Nulldurchgaenge in den ersten 0,25 s
        double earlyRms  = 0.0; ///< Pegel bei 0,05 ... 0,15 s
        double lateRms   = 0.0; ///< Pegel im Fenster `lateStart` ... +0,1 s
    };

    double rmsOf (const juce::AudioBuffer<float>& buffer, double fromSeconds, double toSeconds)
    {
        const int start = juce::jlimit (0, buffer.getNumSamples(), (int) (fromSeconds * kSampleRate));
        const int end   = juce::jlimit (start, buffer.getNumSamples(), (int) (toSeconds * kSampleRate));

        if (end <= start)
            return 0.0;

        double sum = 0.0;

        for (int i = start; i < end; ++i)
            sum += (double) buffer.getSample (0, i) * buffer.getSample (0, i);

        return std::sqrt (sum / (double) (end - start));
    }

    SlotMeasurement measureSlotZero (const juce::String& paramId, float engineeringValue,
                                     StretchMode mode, double lateStart)
    {
        auto root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getChildFile ("bfka-keeppitch-test");
        root.deleteRecursively();
        root.createDirectory();

        // 100-Hz-Sinus, 1 s.
        writeSine (root, "Main - Punches/Techno/Keep 1 150.wav", 100.0, 1.0, 0.5f);

        KickState state;
        SampleRef ref;
        ref.relPath  = "Main - Punches/Techno/Keep 1 150.wav";
        ref.fileName = "Keep 1 150.wav";
        state.setSample (0, ref);
        state.stretchMode() = mode;

        const auto* desc = ParameterRegistry::get().find (paramId);
        REQUIRE (desc != nullptr);
        state.setParam (paramId, desc->toNormalised (engineeringValue));

        KickRenderer renderer;
        renderer.prepare (kSampleRate, kBlockSize);

        auto renderSettings = renderer.renderSettings();
        renderSettings.cutToOneBeat = false;   // FULL SAMPLE: Laenge nicht auf einen Beat kuerzen
        renderer.setRenderSettings (renderSettings);

        KickAssembler assembler;
        juce::StringArray warnings;
        REQUIRE (assembler.loadOneSlot (0, state, root, renderer, warnings));

        renderer.noteOn();

        const int numSamples = (int) (2.5 * kSampleRate);
        juce::AudioBuffer<float> out (2, numSamples);
        out.clear();

        for (int offset = 0; offset < numSamples; offset += kBlockSize)
            renderer.renderNextBlock (out, offset, juce::jmin (kBlockSize, numSamples - offset));

        SlotMeasurement result;
        result.crossings = countCrossings (out, (int) (0.25 * kSampleRate), 0.005f);
        result.earlyRms  = rmsOf (out, 0.05, 0.15);
        result.lateRms   = rmsOf (out, lateStart, lateStart + 0.1);

        root.deleteRecursively();
        return result;
    }
}

TEST_CASE ("Assembler + keepPitch: Grundton unveraendert bei Stretch, Laenge unveraendert bei Pitch", "[engine][assembler][pitch]")
{
    // Quelle: 100 Hz, 1 s. Erwartung nach 0,25 s: 100 Hz = ~50 Nulldurchgaenge.

    // KEEP PITCH + Stretch 2: Grundton bleibt (50), Laenge verdoppelt (Ton bei 1,5 s).
    const auto stretched = measureSlotZero ("l0_stretch", 2.0f, StretchMode::keepPitch, 1.5);
    INFO ("keepPitch, Stretch 2: " << stretched.crossings << " / " << stretched.lateRms);
    REQUIRE (stretched.crossings >= 44);
    REQUIRE (stretched.crossings <= 56);
    REQUIRE (stretched.lateRms > 0.3 * stretched.earlyRms);

    // REPITCH + Stretch 2: Tonhoehe faellt eine Oktave (~25) - das war der Fehler H1.
    const auto repitchStretched = measureSlotZero ("l0_stretch", 2.0f, StretchMode::repitch, 1.5);
    INFO ("repitch, Stretch 2: " << repitchStretched.crossings);
    REQUIRE (repitchStretched.crossings <= 32);

    // KEEP PITCH + Pitch +12: Oktave hoeher (~100), Laenge bleibt (Ton bei 0,7 s).
    const auto pitched = measureSlotZero ("l0_pitch", 12.0f, StretchMode::keepPitch, 0.7);
    INFO ("keepPitch, Pitch +12: " << pitched.crossings << " / " << pitched.lateRms);
    REQUIRE (pitched.crossings >= 90);
    REQUIRE (pitched.crossings <= 110);
    REQUIRE (pitched.lateRms > 0.3 * pitched.earlyRms);

    // REPITCH + Pitch +12: Oktave hoeher, aber nur halb so lang (kein Ton bei 0,7 s).
    const auto repitched = measureSlotZero ("l0_pitch", 12.0f, StretchMode::repitch, 0.7);
    INFO ("repitch, Pitch +12: " << repitched.crossings << " / " << repitched.lateRms);
    REQUIRE (repitched.crossings >= 90);
    REQUIRE (repitched.lateRms < 0.01 * repitched.earlyRms);
}

// ---------------------------------------------------------------------------
// Audit M5: Fade-Laengen beziehen sich auf die getrimmte Laenge
// ---------------------------------------------------------------------------
TEST_CASE ("Assembler M5: trimstart=50, fadein=50 -> halbe Restlaenge", "[engine][assembler][audit]")
{
    KickState state;
    state.setParam ("l0_trimstart", 0.5f);   // 50 %
    state.setParam ("l0_fadein", 0.5f);      // 50 %
    state.setParam ("l0_fadeout", 0.25f);    // 25 %

    const auto settings = KickAssembler::voiceSettingsForSlot (state, 0, 2.0);

    // Fenster = 50 % von 2 s = 1 s; Fade-In = 50 % davon, Fade-Out = 25 %.
    REQUIRE_THAT (settings.trimStartSeconds, WithinAbs (1.0, 1.0e-6));
    REQUIRE_THAT (settings.fadeIn.lengthSeconds, WithinAbs (0.5, 1.0e-6));
    REQUIRE_THAT (settings.fadeOut.lengthSeconds, WithinAbs (0.25, 1.0e-6));

    // Mit Trim-Ende: Fenster 25 %..75 % = 1 s.
    state.setParam ("l1_trimstart", 0.25f);
    state.setParam ("l1_trimend", 0.75f);
    state.setParam ("l1_fadein", 1.0f);

    const auto windowed = KickAssembler::voiceSettingsForSlot (state, 1, 2.0);
    REQUIRE_THAT (windowed.fadeIn.lengthSeconds, WithinAbs (1.0, 1.0e-6));
}
