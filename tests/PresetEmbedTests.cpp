#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <cmath>
#include <memory>

#include "core/KickState.h"
#include "core/PresetIO.h"

using namespace bfka;

// Eingebettete Slot-Samples im Preset (B-95).
namespace
{
    /** Frischer Arbeitsordner je Test. */
    juce::File freshTempDir()
    {
        auto directory = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("bfka_preset_embed_test");

        directory.deleteRecursively();
        directory.createDirectory();
        return directory;
    }

    /** Schreibt einen kurzen Stereo-Sinus als 16-bit-WAV. */
    juce::File writeTestWav (const juce::File& directory)
    {
        constexpr double sampleRate = 48000.0;
        constexpr double seconds    = 0.25;
        constexpr int    numChannels = 2;

        const auto numSamples = (int) (seconds * sampleRate);

        juce::AudioBuffer<float> buffer (numChannels, numSamples);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* data = buffer.getWritePointer (ch);

            for (int n = 0; n < numSamples; ++n)
                data[n] = 0.6f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                   * 90.0 * (double) n / sampleRate);
        }

        const auto file = directory.getChildFile ("testkick.wav");
        file.deleteFile();

        std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());

        if (stream == nullptr)
            return {};

        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            format.createWriterFor (stream.get(), sampleRate, (unsigned int) numChannels, 16, {}, 0));

        if (writer == nullptr)
            return {};

        stream.release();   // der Writer uebernimmt den Stream

        if (! writer->writeFromAudioSampleBuffer (buffer, 0, numSamples))
            return {};

        writer.reset();
        return file;
    }

    PresetInfo makeInfo()
    {
        PresetInfo info;
        info.name    = "Embed Kick";
        info.styleId = "rawstyle";
        return info;
    }
} // namespace

// =========================================================================
// Einbetten und Wiederherstellen
// =========================================================================
TEST_CASE ("Preset: eingebettetes Sample ueberlebt das Loeschen der Quelle", "[preset][embed]")
{
    const auto tempDir = freshTempDir();

    const auto wav = writeTestWav (tempDir);
    REQUIRE (wav.existsAsFile());

    KickState state;
    SampleRef ref;
    ref.absPath  = wav.getFullPathName();
    ref.fileName = "testkick.wav";
    state.setSample (0, ref);

    const auto presetFile = tempDir.getChildFile ("Embed.bfkapreset");

    PresetWriteOptions opt;
    opt.embedSamples = true;

    juce::String error;
    REQUIRE (PresetIO::saveKickPreset (presetFile, state, makeInfo(), opt, error));
    INFO (error);
    REQUIRE (presetFile.existsAsFile());

    // Quelle verschwindet: das Preset muss allein tragen.
    REQUIRE (wav.deleteFile());

    auto loaded = PresetIO::loadKickPreset (presetFile, error);
    REQUIRE (loaded.has_value());
    INFO (error);

    REQUIRE (loaded->state.getSample (0).has_value());
    REQUIRE (loaded->state.getSample (0)->absPath.isNotEmpty());
    REQUIRE (juce::File (loaded->state.getSample (0)->absPath).existsAsFile());
    CHECK (loaded->state.getSample (0)->fileName == "testkick.wav");
}

TEST_CASE ("Preset: ohne Option steht kein <Samples> in der Datei", "[preset][embed]")
{
    const auto tempDir = freshTempDir();

    const auto wav = writeTestWav (tempDir);
    REQUIRE (wav.existsAsFile());

    KickState state;
    SampleRef ref;
    ref.absPath  = wav.getFullPathName();
    ref.fileName = "testkick.wav";
    state.setSample (0, ref);

    const auto presetFile = tempDir.getChildFile ("NoEmbed.bfkapreset");

    PresetWriteOptions opt;
    opt.embedSamples = false;

    juce::String error;
    REQUIRE (PresetIO::saveKickPreset (presetFile, state, makeInfo(), opt, error));
    INFO (error);

    auto xml = juce::XmlDocument::parse (presetFile);
    REQUIRE (xml != nullptr);
    REQUIRE (xml->getChildByName ("Samples") == nullptr);
}

TEST_CASE ("Preset: zu grosses Embed-Limit schreibt keine Datei", "[preset][embed]")
{
    const auto tempDir = freshTempDir();

    const auto wav = writeTestWav (tempDir);
    REQUIRE (wav.existsAsFile());

    KickState state;
    SampleRef ref;
    ref.absPath  = wav.getFullPathName();
    ref.fileName = "testkick.wav";
    state.setSample (0, ref);

    const auto presetFile = tempDir.getChildFile ("TooBig.bfkapreset");

    PresetWriteOptions opt;
    opt.embedSamples     = true;
    opt.maxEmbeddedBytes = 1;

    juce::String error;
    REQUIRE_FALSE (PresetIO::saveKickPreset (presetFile, state, makeInfo(), opt, error));
    REQUIRE (error.isNotEmpty());
    REQUIRE_FALSE (presetFile.existsAsFile());
}

// M26: das Limit wird gegen die Schaetzung geprueft, nicht erst nach Base64.
TEST_CASE ("Preset: Embed-Limit gilt fuer die geschaetzte WAV-Groesse (M26)", "[preset][embed]")
{
    const auto tempDir = freshTempDir();
    const auto wav = writeTestWav (tempDir);
    REQUIRE (wav.existsAsFile());

    // 0,25 s Stereo @ 48 kHz, 16 Bit: 12000 Frames * 2 Kanaele * 2 Byte + 104 Byte JUCE-Kopf.
    const auto estimate = PresetIO::estimateEmbeddedWavBytes (wav);
    REQUIRE (estimate == 12000 * 2 * 2 + 104);
    REQUIRE (PresetIO::estimateEmbeddedWavBytes (tempDir.getChildFile ("gibtsnicht.wav")) == -1);

    KickState state;
    SampleRef ref;
    ref.absPath  = wav.getFullPathName();
    ref.fileName = "testkick.wav";
    state.setSample (0, ref);

    PresetWriteOptions opt;
    opt.embedSamples = true;
    juce::String error;

    opt.maxEmbeddedBytes = estimate - 1;
    REQUIRE_FALSE (PresetIO::saveKickPreset (tempDir.getChildFile ("zu.bfkapreset"), state, makeInfo(), opt, error));
    REQUIRE (error.isNotEmpty());
    REQUIRE_FALSE (tempDir.getChildFile ("zu.bfkapreset").existsAsFile());

    opt.maxEmbeddedBytes = estimate;
    error.clear();
    REQUIRE (PresetIO::saveKickPreset (tempDir.getChildFile ("passt.bfkapreset"), state, makeInfo(), opt, error));
}

// M27: gleichnamige eingebettete Samples zweier Presets ueberschreiben sich nicht.
TEST_CASE ("Preset: zwei Embeds gleichnamig -> Bytes bleiben verschieden (M27)", "[preset][embed]")
{
    const auto tempDir = freshTempDir();

    auto writeWav = [&] (const juce::String& folder, float amplitude) -> juce::File
    {
        const auto dir = tempDir.getChildFile (folder);
        dir.createDirectory();

        const auto file = dir.getChildFile ("Kick.wav");

        juce::AudioBuffer<float> buffer (1, 2400);

        for (int n = 0; n < 2400; ++n)
            buffer.setSample (0, n, amplitude * (float) std::sin (0.05 * (double) n));

        std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            format.createWriterFor (stream.get(), 48000.0, 1u, 16, {}, 0));
        REQUIRE (writer != nullptr);
        stream.release();
        REQUIRE (writer->writeFromAudioSampleBuffer (buffer, 0, 2400));
        writer.reset();
        return file;
    };

    auto savePreset = [&] (const juce::File& wav, const juce::String& presetName) -> juce::File
    {
        KickState state;
        SampleRef ref;
        ref.absPath  = wav.getFullPathName();
        ref.fileName = "Kick.wav";
        state.setSample (0, ref);

        PresetWriteOptions opt;
        opt.embedSamples = true;

        const auto file = tempDir.getChildFile (presetName + ".bfkapreset");
        juce::String error;
        REQUIRE (PresetIO::saveKickPreset (file, state, makeInfo(), opt, error));
        return file;
    };

    const auto presetA = savePreset (writeWav ("a", 0.2f), "A");
    const auto presetB = savePreset (writeWav ("b", 0.8f), "B");

    juce::String error;
    auto loadedA = PresetIO::loadKickPreset (presetA, error);
    auto loadedB = PresetIO::loadKickPreset (presetB, error);
    REQUIRE (loadedA.has_value());
    REQUIRE (loadedB.has_value());

    const juce::File cachedA (loadedA->state.getSample (0)->absPath);
    const juce::File cachedB (loadedB->state.getSample (0)->absPath);

    REQUIRE (cachedA.existsAsFile());
    REQUIRE (cachedB.existsAsFile());
    REQUIRE (cachedA != cachedB);

    // A bleibt nach dem Laden von B unveraendert (gleicher Name, anderer Inhalt).
    juce::MemoryBlock bytesA, bytesB;
    REQUIRE (cachedA.loadFileAsData (bytesA));
    REQUIRE (cachedB.loadFileAsData (bytesB));
    REQUIRE (bytesA != bytesB);

    // Erneutes Laden von A liefert denselben Pfad (idempotent).
    auto reloadA = PresetIO::loadKickPreset (presetA, error);
    REQUIRE (reloadA.has_value());
    REQUIRE (juce::File (reloadA->state.getSample (0)->absPath) == cachedA);
}
