// B-110: Tests fuer den Offline-Renderer.

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>

#include <juce_events/juce_events.h>

#include "engine/OfflineRenderer.h"
#include "engine/KickRenderer.h"
#include "fx/FxChainProcessor.h"
#include "core/KickState.h"
#include "fx/FxFactory.h"
#include "fx/FxModule.h"

using namespace bfka;

namespace
{
    constexpr double kSampleRate = 48000.0;
    constexpr int    kBlockSize  = 512;

    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    /** Sinus-Sample mit `seconds` Dauer (60 Hz, 48 kHz). */
    [[maybe_unused]] juce::AudioBuffer<float> makeSample (double seconds)
    {
        const int samples = (int) std::lround (seconds * kSampleRate);
        juce::AudioBuffer<float> buffer (2, samples);

        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < samples; ++s)
                buffer.setSample (ch, s, (float) (0.5 * std::sin (2.0 * 3.14159265358979 * 60.0
                                                                  * (double) s / kSampleRate)));

        return buffer;
    }

    /** Renderer ohne Slots, aber einsatzbereit. */
    void prepareEmptyRenderer (KickRenderer& renderer)
    {
        renderer.prepare (kSampleRate, kBlockSize);
    }

    /** Settings mit benannten Zuweisungen (Feldreihenfolge im Header). */
    RenderSettings makeSettings()
    {
        RenderSettings settings;
        settings.bpm              = 150.0;
        settings.cutToOneBeat     = true;
        settings.tailFadeSeconds  = 0.01;
        settings.autoGain         = false;
        settings.autoGainTargetDb = 0.0f;
        return settings;
    }
} // namespace

TEST_CASE ("Offline: leere Kette liefert die Kick-Laenge", "[engine][offline]")
{
    JuceGuiScope gui;

    KickRenderer r;
    prepareEmptyRenderer (r);
    r.setRenderSettings (makeSettings());

    FxChainProcessor fx;
    fx.prepare (kSampleRate, kBlockSize);

    FxChain leer;
    fx.setChain (leer);

    auto res = OfflineRenderer::render (r, fx, kSampleRate, kBlockSize, 0.5);

    REQUIRE (res.ok);
    REQUIRE (res.buffer.getNumChannels() == 2);
    REQUIRE (res.buffer.getNumSamples() == 24000);
    REQUIRE (res.sampleRate == kSampleRate);
}

TEST_CASE ("Offline: Stille ohne Slots", "[engine][offline]")
{
    JuceGuiScope gui;

    KickRenderer r;
    prepareEmptyRenderer (r);
    r.setRenderSettings (makeSettings());

    FxChainProcessor fx;
    fx.prepare (kSampleRate, kBlockSize);

    FxChain leer;
    fx.setChain (leer);

    auto res = OfflineRenderer::render (r, fx, kSampleRate, kBlockSize, 0.2);

    REQUIRE (res.ok);

    bool allZero = true;

    for (int ch = 0; ch < res.buffer.getNumChannels() && allZero; ++ch)
        for (int s = 0; s < res.buffer.getNumSamples(); ++s)
            if (res.buffer.getSample (ch, s) != 0.0f)
            {
                allZero = false;
                break;
            }

    REQUIRE (allZero);
}

TEST_CASE ("Offline: Blockanzahl", "[engine][offline]")
{
    REQUIRE (OfflineRenderer::blockCountFor (0.5, 48000.0, 512) == 47);
    REQUIRE (OfflineRenderer::blockCountFor (0.0, 48000.0, 512) == 0);
}

TEST_CASE ("Offline: ungueltige Rate ist ein Fehler", "[engine][offline]")
{
    JuceGuiScope gui;

    KickRenderer r;
    prepareEmptyRenderer (r);

    FxChainProcessor fx;
    fx.prepare (kSampleRate, kBlockSize);

    REQUIRE_FALSE (OfflineRenderer::render (r, fx, 0.0, kBlockSize, 0.1).ok);
}

namespace
{
    constexpr int kDelay = 300;

    /** Echter Verzoegerer: meldet `delay` Samples Latenz und verzoegert auch so viel. */
    class DelayLatencyModule final : public FxModule
    {
    public:
        explicit DelayLatencyModule (int delaySamples)
            : delay (delaySamples), line (2, juce::jmax (1, delaySamples)) { line.clear(); }

        FxType type() const noexcept override { return FxType::distortion; }
        const std::vector<FxParamDesc>& params() const noexcept override { return descriptors; }
        void prepare (double, int) override { reset(); }
        void reset() override { line.clear(); writePos = 0; }
        void setParam (int, float) override {}
        float getParam (int) const override { return 0.0f; }
        int latencySamples() const noexcept override { return delay; }
        juce::String displayName() const override { return "Delay"; }

        void process (juce::AudioBuffer<float>& buffer) override
        {
            for (int ch = 0; ch < juce::jmin (2, buffer.getNumChannels()); ++ch)
            {
                auto* data = buffer.getWritePointer (ch);
                auto* ring = line.getWritePointer (ch);
                int pos = writePos;

                for (int n = 0; n < buffer.getNumSamples(); ++n)
                {
                    const float out = ring[pos];
                    ring[pos] = data[n];
                    data[n] = out;
                    pos = (pos + 1) % delay;
                }
            }

            writePos = (writePos + buffer.getNumSamples()) % delay;
        }

    private:
        int delay;
        int writePos = 0;
        juce::AudioBuffer<float> line;
        std::vector<FxParamDesc> descriptors;
    };

    int firstNonSilent (const juce::AudioBuffer<float>& buffer)
    {
        for (int n = 0; n < buffer.getNumSamples(); ++n)
            if (std::abs (buffer.getSample (0, n)) > 1.0e-6f)
                return n;

        return -1;
    }
}

TEST_CASE ("Offline N1: Export gleicht die Ketten-Latenz aus", "[engine][offline][audit]")
{
    JuceGuiScope gui;

    const auto renderWith = [] (bool withDelayChain)
    {
        KickRenderer r;
        prepareEmptyRenderer (r);
        r.setRenderSettings (makeSettings());

        auto sample = makeSample (0.3);
        VoiceSettings voice;
        r.setSlot (0, &sample, kSampleRate, voice);

        FxChainProcessor fx;
        fx.prepare (kSampleRate, kBlockSize);

        FxChain chain;

        if (withDelayChain)
        {
            FxModuleState module;
            module.type    = "dist";
            module.enabled = true;
            module.mix     = 1.0f;
            module.outGain = 1.0f;
            chain.modules.push_back (module);
        }

        fx.setChain (chain);
        REQUIRE (fx.totalLatencySamples() == (withDelayChain ? kDelay : 0));

        auto res = OfflineRenderer::render (r, fx, kSampleRate, kBlockSize, 0.4);
        REQUIRE (res.ok);
        return res;
    };

    const auto reference = renderWith (false);

    // Der Erzeuger wird erst fuer den zweiten Lauf getauscht.
    FxFactory::Creator previous = FxFactory::get().creatorFor (FxType::distortion);
    FxFactory::get().registerType (FxType::distortion,
                                   [] { return std::make_unique<DelayLatencyModule> (kDelay); });

    const auto compensated = renderWith (true);

    FxFactory::get().registerType (FxType::distortion, std::move (previous));

    REQUIRE (compensated.buffer.getNumSamples() == reference.buffer.getNumSamples());

    // Peak-Index-Differenz == 0: Anfang des Kicks liegt an derselben Stelle.
    REQUIRE (firstNonSilent (reference.buffer) >= 0);
    REQUIRE (firstNonSilent (compensated.buffer) == firstNonSilent (reference.buffer));
}
