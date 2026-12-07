#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include "core/PresetIO.h"
#include "core/KickState.h"
#include "engine/KickAssembler.h"
#include "engine/KickRenderer.h"
#include "fx/FxChainProcessor.h"
#include "plugin/PluginProcessor.h"

#include <cmath>
#include <memory>

using namespace bfka;

// B-133: Crash-Haertung. Jeder Fall muss ohne Absturz und ohne unbehandelte
// Ausnahme durchlaufen; die erwarteten Ergebnisse stehen im Test selbst.
namespace
{
    /** Fuer Tests, die GUI-Objekte anlegen (hier derzeit keiner). */
    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    /** Frisches Arbeitsverzeichnis je Test (wird am Ende geloescht). */
    struct TempDir
    {
        juce::File directory;

        TempDir()
        {
            directory = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("bfka-robust-tests")
                            .getChildFile (juce::String (juce::Random::getSystemRandom().nextInt64()));

            directory.deleteRecursively();
            directory.createDirectory();
        }

        ~TempDir()
        {
            if (directory.isDirectory())
                directory.deleteRecursively();
        }

        juce::File file (const juce::String& name) const
        {
            return directory.getChildFile (name);
        }
    };
} // namespace

// =========================================================================
// Preset-Dateien
// =========================================================================
TEST_CASE ("Haertung: Preset-Datei mit 0 Bytes", "[robust][preset]")
{
    TempDir temp;

    const auto file = temp.file ("leer.bfkapreset");
    REQUIRE (file.create());

    REQUIRE (file.existsAsFile());
    REQUIRE (file.getSize() == 0);

    juce::String error;
    auto data = PresetIO::loadKickPreset (file, error);

    REQUIRE_FALSE (data.has_value());
    REQUIRE (error.isNotEmpty());
}

TEST_CASE ("Haertung: Preset-Datei mit Muell", "[robust][preset]")
{
    TempDir temp;

    const auto file = temp.file ("muell.bfkapreset");
    file.replaceWithText ("<notxml");

    juce::String error;
    REQUIRE_FALSE (PresetIO::loadKickPreset (file, error).has_value());
    CHECK (error.isNotEmpty());
}

TEST_CASE ("Haertung: Preset ohne Endung", "[robust][preset]")
{
    REQUIRE_FALSE (PresetIO::hasPresetExtension (juce::File ("C:/x/foo.txt")));
    REQUIRE (PresetIO::hasPresetExtension (juce::File ("C:/x/foo.bfkapreset")));
}

// =========================================================================
// Engine: fehlende und kaputte Samples
// =========================================================================
TEST_CASE ("Haertung: KickAssembler mit fehlendem Content-Ordner", "[robust][engine]")
{
    KickState state;

    SampleRef ref;
    ref.relPath  = "Main - Punches/fehlt.wav";
    ref.fileName = "fehlt.wav";
    state.setSample (0, ref);

    KickRenderer renderer;
    renderer.prepare (48000.0, 128);

    KickAssembler assembler;
    juce::StringArray warnings;

    // Der Content-Ordner existiert nicht: Laden darf nur warnen, nicht werfen.
    REQUIRE_NOTHROW (assembler.loadFromState (state, juce::File ("C:/gibt/es/nicht"), renderer, warnings));

    REQUIRE (warnings.size() >= 1);
    REQUIRE_FALSE (renderer.isSlotFilled (0));
}

TEST_CASE ("Haertung: kaputte WAV-Datei wird abgelehnt", "[robust][engine]")
{
    TempDir temp;

    // 100 Bytes Muell mit WAV-Endung.
    juce::String garbage;
    for (int i = 0; i < 20; ++i)
        garbage += "MUELL";

    const auto file = temp.file ("kaputt.wav");
    file.replaceWithText (garbage);

    REQUIRE (file.existsAsFile());
    REQUIRE (file.getSize() == 100);

    juce::AudioFormatManager mgr;
    mgr.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> probe (mgr.createReaderFor (file));
    REQUIRE (probe == nullptr);

    KickState state;

    SampleRef ref;
    ref.absPath  = file.getFullPathName();
    ref.fileName = file.getFileName();
    state.setSample (0, ref);

    KickRenderer renderer;
    renderer.prepare (48000.0, 128);

    KickAssembler assembler;
    juce::StringArray warnings;

    // Oeffentlicher Weg: loadOneSlot() meldet "Nicht lesbar" als Warnung.
    bool loaded = true;
    REQUIRE_NOTHROW (loaded = assembler.loadOneSlot (0, state, temp.directory, renderer, warnings));

    CHECK_FALSE (loaded);
    CHECK_FALSE (renderer.isSlotFilled (0));
    CHECK (warnings.size() >= 1);
}

// =========================================================================
// Engine/FX: Aufrufe ohne Inhalt bzw. ohne prepare
// =========================================================================
TEST_CASE ("Haertung: leerer KickState rendert Stille", "[robust][engine]")
{
    KickState state;
    REQUIRE_FALSE (state.getSample (0).has_value()); // Ausgangslage: kein Sample

    KickRenderer renderer;
    renderer.prepare (48000.0, 128);
    renderer.noteOn();

    juce::AudioBuffer<float> out (2, 512);
    out.clear();

    // Block groesser als prepare(): renderNextBlock() klemmt intern.
    REQUIRE_NOTHROW (renderer.renderNextBlock (out, 0, 512));
    REQUIRE (out.getMagnitude (0, 512) == 0.0f);
}

TEST_CASE ("Haertung: Renderer ohne prepare ist harmlos", "[robust][engine]")
{
    KickRenderer renderer;

    juce::AudioBuffer<float> out (2, 128);
    out.clear();

    REQUIRE_NOTHROW (renderer.renderNextBlock (out, 0, 128));
    REQUIRE (out.getMagnitude (0, 128) == 0.0f);
}

TEST_CASE ("Haertung: FX-Kette ohne prepare ist harmlos", "[robust][fx]")
{
    FxChainProcessor fx;

    juce::AudioBuffer<float> out (2, 128);
    out.clear();

    REQUIRE_NOTHROW (fx.process (out));
    REQUIRE (out.getMagnitude (0, 128) == 0.0f);
}

// =========================================================================
// K1: Audio-Thread-Klammer (ScopedAudioSuspend)
// =========================================================================
namespace
{
    /** Schreibt eine kurze Sinus-WAV (0,1 s, 48 kHz, mono). */
    juce::File writeSuspendTestWav (const TempDir& temp, const juce::String& name)
    {
        const auto sampleRate = 48000.0;
        const auto numSamples = 4800;

        juce::AudioBuffer<float> buffer (1, numSamples);

        for (int i = 0; i < numSamples; ++i)
            buffer.setSample (0, i, 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                                             * 220.0 * (double) i / sampleRate));

        const auto file = temp.file (name);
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
} // namespace

TEST_CASE ("K1: ScopedAudioSuspend verschachtelt korrekt", "[plugin][threading]")
{
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    REQUIRE_FALSE (proc.isSuspended());

    {
        ScopedAudioSuspend outer (proc);
        CHECK (proc.isSuspended());

        {
            ScopedAudioSuspend inner (proc);
            CHECK (proc.isSuspended());
        }

        // Der innere Waechter darf den aeusseren Bereich nicht freigeben.
        CHECK (proc.isSuspended());

        // Auch die Prozessor-Pfade, die selbst klammern, bleiben darin gesperrt.
        proc.applyState (proc.captureState());
        CHECK (proc.isSuspended());

        proc.loadFxDemoChain();
        CHECK (proc.isSuspended());
    }

    CHECK_FALSE (proc.isSuspended());
}

TEST_CASE ("K1: ScopedAudioSuspend gibt einen vorher gesperrten Prozessor nicht frei",
           "[plugin][threading]")
{
    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    proc.suspendProcessing (true);

    {
        ScopedAudioSuspend guard (proc);
        CHECK (proc.isSuspended());
    }

    CHECK (proc.isSuspended());
    proc.suspendProcessing (false);
}

TEST_CASE ("K1: Message-Thread-Pfade lassen den Prozessor nicht gesperrt zurueck",
           "[plugin][threading]")
{
    TempDir temp;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    const auto wav = writeSuspendTestWav (temp, "k1.wav");
    REQUIRE (wav.existsAsFile());

    juce::String error;

    // Slot belegen und leeren.
    REQUIRE (proc.setSlotSample (2, wav, error));
    CHECK_FALSE (proc.isSuspended());

    proc.applySlotSettings (2);
    CHECK_FALSE (proc.isSuspended());

    proc.applyAllSlotSettings();
    CHECK_FALSE (proc.isSuspended());

    proc.triggerKick();
    CHECK_FALSE (proc.isSuspended());

    proc.clearSlotSample (2);
    CHECK_FALSE (proc.isSuspended());
    CHECK_FALSE (proc.isSlotFilled (2));

    // Fehlerpfad: ungueltiger Slot / fehlende Datei darf nichts sperren.
    CHECK_FALSE (proc.setSlotSample (99, wav, error));
    CHECK_FALSE (proc.setSlotSample (0, temp.file ("fehlt.wav"), error));
    CHECK_FALSE (proc.isSuspended());

    // Undo/Redo ueber einen echten Zustandsschritt.
    proc.beginStateEdit ("Slot laden");
    REQUIRE (proc.setSlotSample (4, wav, error));
    proc.endStateEdit();
    CHECK_FALSE (proc.isSuspended());

    CHECK (proc.undo());
    CHECK_FALSE (proc.isSuspended());

    CHECK (proc.redo());
    CHECK_FALSE (proc.isSuspended());

    // Projekt-Recall.
    juce::MemoryBlock block;
    proc.getStateInformation (block);
    REQUIRE (block.getSize() > 0);

    proc.setStateInformation (block.getData(), (int) block.getSize());
    CHECK_FALSE (proc.isSuspended());

    // Kette und Presets.
    proc.loadFxDemoChain();
    CHECK_FALSE (proc.isSuspended());

    const auto presetFile = temp.file ("preset-k1");
    PresetInfo info;
    info.name = "K1";
    REQUIRE (proc.savePreset (presetFile, info, error));

    const auto saved = temp.directory.findChildFiles (juce::File::findFiles, false, "preset-k1*");
    REQUIRE (saved.size() == 1);
    CHECK (proc.loadPreset (saved.getReference (0), error));
    CHECK_FALSE (proc.isSuspended());

    proc.storeComparisonState (0);
    CHECK (proc.restoreComparisonState (0));
    CHECK_FALSE (proc.isSuspended());

    CHECK (proc.exportKickToFile (temp.file ("k1-export.wav"), error));
    CHECK_FALSE (proc.isSuspended());
}
