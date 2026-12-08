#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

#include "engine/SampleVoice.h"
#include "core/KickState.h"

using namespace bfka;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

// ---------------------------------------------------------------------------
// Pitch (B-42) und Stretch (B-42/B-43) in der Sample-Voice
//
// REPITCH: Pitch und Stretch wirken als Resampling auf Leseschritt UND Laenge.
// KEEP PITCH: ein vorgerenderter Puffer enthaelt Pitch/Stretch bereits; die
// Voice wendet beide Faktoren dann nicht erneut an. Ohne Puffer faellt KEEP
// PITCH auf REPITCH zurueck (kein stiller Klang, aber keine Tonhoehenhaltung).
// ---------------------------------------------------------------------------

namespace
{
    /** Stereo-Sinus, beide Kanaele identisch. */
    juce::AudioBuffer<float> makeSine (double seconds, double freqHz, double sampleRate)
    {
        const auto numSamples = juce::jmax (1, (int) std::lround (sampleRate * seconds));

        juce::AudioBuffer<float> buffer (2, numSamples);

        const auto step = 2.0 * 3.14159265358979323846 * freqHz / sampleRate;

        for (int n = 0; n < numSamples; ++n)
        {
            const auto value = (float) std::sin (step * (double) n);

            buffer.setSample (0, n, value);
            buffer.setSample (1, n, value);
        }

        return buffer;
    }
} // namespace

TEST_CASE ("Pitch: +12 Halbtoene halbiert die Laenge (REPITCH)", "[engine][pitch]")
{
    auto buf = makeSine (1.0, 100.0, 48000.0);

    SampleVoice v;
    v.prepare (48000.0, 128);
    v.setSource (&buf, 48000.0);

    VoiceSettings s;
    s.mode           = StretchMode::repitch;
    s.pitchSemitones = 12.0;
    v.setSettings (s);

    REQUIRE_THAT (v.lengthSeconds(), WithinRel (0.5, 0.02));
}

TEST_CASE ("Stretch: Faktor 2 verdoppelt die Laenge (REPITCH)", "[engine][pitch]")
{
    auto buf = makeSine (1.0, 100.0, 48000.0);

    SampleVoice v;
    v.prepare (48000.0, 128);
    v.setSource (&buf, 48000.0);

    VoiceSettings s;
    s.mode           = StretchMode::repitch;
    s.pitchSemitones = 0.0;
    s.stretchFactor  = 2.0;
    v.setSettings (s);

    REQUIRE_THAT (v.lengthSeconds(), WithinRel (2.0, 0.02));
}

TEST_CASE ("KEEP PITCH ohne Puffer faellt auf REPITCH zurueck", "[engine][pitch]")
{
    auto buf = makeSine (1.0, 100.0, 48000.0);

    SampleVoice v;
    v.prepare (48000.0, 128);
    v.setSource (&buf, 48000.0);

    VoiceSettings s;
    s.mode           = StretchMode::keepPitch;
    s.pitchSemitones = 12.0;
    v.setSettings (s);

    // Ohne vorgerenderten Puffer bleibt nur Resampling: Laenge halbiert.
    REQUIRE_THAT (v.lengthSeconds(), WithinRel (0.5, 0.02));
    REQUIRE_FALSE (v.isPitchAccurate());
}

TEST_CASE ("KEEP PITCH mit Puffer haelt Laenge und Tonhoehe", "[engine][pitch]")
{
    auto buf = makeSine (1.0, 100.0, 48000.0);
    auto pre = makeSine (1.0, 100.0, 48000.0);

    SampleVoice v;
    v.prepare (48000.0, 128);
    v.setSource (&buf, 48000.0);
    v.setPreRendered (&pre, 48000.0);

    VoiceSettings s;
    s.mode           = StretchMode::keepPitch;
    s.pitchSemitones = 12.0;
    v.setSettings (s);

    REQUIRE (v.isPitchAccurate());
    REQUIRE_THAT (v.lengthSeconds(), WithinRel (1.0, 0.02));

    // Nulldurchgaenge vor/nach vergleichen: renderNextBlock in einen Puffer,
    // zaehlen. 100 Hz ueber 1 s ergeben rund 200 Nulldurchgaenge.
    juce::AudioBuffer<float> out (2, 48000);
    out.clear();
    v.startAt (0);
    v.renderNextBlock (out, 0, 48000);

    int crossings = 0;

    for (int i = 1; i < out.getNumSamples(); ++i)
        if ((out.getSample (0, i - 1) < 0.0f) != (out.getSample (0, i) < 0.0f))
            ++crossings;

    REQUIRE (crossings >= 190);   // Toleranz nach unten
    REQUIRE (crossings <= 210);
}

// ---------------------------------------------------------------------------
// Pegel-Glaettung: ein Pegelwechsel waehrend der Wiedergabe rampt (kein Zipper),
// der Start springt direkt aufs Ziel.
// ---------------------------------------------------------------------------
TEST_CASE ("Voice: Pegelwechsel waehrend der Wiedergabe rampt ueber 32 Samples (kein Sprung)",
           "[engine][gain]")
{
    juce::AudioBuffer<float> dc (1, 48000);

    for (int n = 0; n < dc.getNumSamples(); ++n)
        dc.setSample (0, n, 1.0f);

    SampleVoice v;
    v.prepare (48000.0, 2048);
    v.setSource (&dc, 48000.0);

    VoiceSettings s;
    s.mode = StretchMode::repitch;
    s.gainLinear = 1.0f;
    v.setSettings (s);
    v.startAt (0);

    juce::AudioBuffer<float> out (2, 2000);
    out.clear();

    v.renderNextBlock (out, 0, 1000);
    REQUIRE_THAT (out.getSample (0, 999), WithinAbs (1.0, 1.0e-6));

    s.gainLinear = 0.25f;
    v.setSettings (s);
    v.renderNextBlock (out, 1000, 1000);

    float maxStep = 0.0f;

    for (int n = 999; n < 1100; ++n)
        maxStep = juce::jmax (maxStep, std::abs (out.getSample (0, n + 1) - out.getSample (0, n)));

    // Ohne Glaettung waere der Sprung 0,75; mit 32 Samples hoechstens 0,75/32.
    REQUIRE (maxStep <= 0.75f / 32.0f + 1.0e-4f);

    // Nach der Rampe steht der Pegel exakt auf dem Ziel.
    REQUIRE_THAT (out.getSample (0, 1000 + 32), WithinAbs (0.25, 1.0e-5));
    REQUIRE_THAT (out.getSample (0, 1500), WithinAbs (0.25, 1.0e-6));
}

TEST_CASE ("Voice: der Start springt direkt auf den Zielpegel (keine Rampe aus dem alten Pegel)",
           "[engine][gain]")
{
    juce::AudioBuffer<float> dc (1, 48000);

    for (int n = 0; n < dc.getNumSamples(); ++n)
        dc.setSample (0, n, 1.0f);

    SampleVoice v;
    v.prepare (48000.0, 2048);
    v.setSource (&dc, 48000.0);

    VoiceSettings s;
    s.mode = StretchMode::repitch;
    s.gainLinear = 1.0f;
    v.setSettings (s);

    s.gainLinear = 0.5f;   // Voice steht: wirkt sofort
    v.setSettings (s);
    v.startAt (0);

    juce::AudioBuffer<float> out (2, 256);
    out.clear();
    v.renderNextBlock (out, 0, 256);

    // Erste Samples: nur die bekannte 32-Sample-Anstiegsrampe des Starts, skaliert mit dem Ziel.
    REQUIRE_THAT (out.getSample (0, 0), WithinAbs (0.5 / 32.0, 1.0e-6));
    REQUIRE_THAT (out.getSample (0, 15), WithinAbs (0.5 * 16.0 / 32.0, 1.0e-6));
    REQUIRE_THAT (out.getSample (0, 40), WithinAbs (0.5, 1.0e-6));
}
