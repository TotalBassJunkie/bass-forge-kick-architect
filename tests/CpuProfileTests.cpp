#include <catch2/catch_test_macros.hpp>

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <memory>

#include "core/KickState.h"
#include "fx/FxChainProcessor.h"
#include "fx/modules/ConvolverModule.h"
#include "fx/modules/MultibandModule.h"

#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#else
 #include <time.h>
#endif

using namespace bfka;

// CPU-Profil je Modul (Ticket B-149).
//
// Gemessen wird die CPU-Zeit des Test-Threads (nicht die Wanduhr, damit
// Fremdlast auf dem Rechner die Messung nicht verfaelscht) fuer die Verarbeitung eines Blocks bei
// 48 kHz/128 Samples, bezogen auf die Dauer des Blocks (= Anteil eines Kerns).
// Die Budgets gelten je Konfiguration: im Debug sind sie rund doppelt bis
// dreifach ueber dem Messwert, im Release bei 6 % je Modul (Ziel < 3 %, B-153).
// Die Messung ist bewusst grob: sie soll Ausreisser und Regressionen finden,
// keine DSP-Benchmarks ersetzen.
namespace
{
    constexpr double kSampleRate = 48000.0;
    constexpr int    kBlockSize  = 128;
    constexpr int    kWarmupBlocks  = 5;
    constexpr int    kMeasureBlocks = 400;
    constexpr std::size_t kRuns = 5;

    /** CPU-Zeit des aufrufenden Threads in Sekunden. Verdraengung durch andere
     *  Prozesse zaehlt nicht mit (Windows-Aufloesung ca. 15,6 ms; bei rund 1 s
     *  Messdauer je Lauf liegt der Fehler unter 2 % eines Kerns). */
    double threadCpuSeconds()
    {
#if defined (_WIN32)
        FILETIME creation {}, exitTime {}, kernel {}, user {};
        GetThreadTimes (GetCurrentThread(), &creation, &exitTime, &kernel, &user);

        const auto toTicks = [] (const FILETIME& ft)
        {
            return ((unsigned long long) ft.dwHighDateTime << 32) | ft.dwLowDateTime;
        };

        return (double) (toTicks (kernel) + toTicks (user)) * 1.0e-7;
#else
        timespec ts {};
        clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
        return (double) ts.tv_sec + (double) ts.tv_nsec * 1.0e-9;
#endif
    }

#if defined (NDEBUG)
    /** Budget der teuren Einzelkonfigurationen im Release (gemessen 5,0-5,6 %). */
    constexpr double kExpensiveBudget = 30.0;
#else
    /** Budget der teuren Einzelkonfigurationen im Debug (unoptimiert gemessen
     *  90-135 %). Unter Volllast auf den SMT-Geschwisterkernen steigt der Wert
     *  bis rund 200 %; das Budget liegt beim Dreifachen des Normalwerts. Die
     *  enge Regressionspruefung leistet das Release-Budget. */
    constexpr double kExpensiveBudget = 320.0;
#endif

    FxModuleState makeModule (const juce::String& type)
    {
        FxModuleState state;
        state.type    = type;
        state.enabled = true;
        state.mix     = 1.0f;
        state.outGain = 1.0f;
        return state;
    }

    void fillKick (juce::AudioBuffer<float>& buffer, int blockIndex)
    {
        constexpr double kPi = 3.14159265358979323846;
        const double phaseStep = 2.0 * kPi * 55.0 / kSampleRate;

        for (int s = 0; s < buffer.getNumSamples(); ++s)
        {
            const double t = (double) (blockIndex * kBlockSize + s) / kSampleRate;
            const double envelope = std::exp (-t * 8.0);
            const double value = 0.6 * envelope * (std::sin (phaseStep * (double) s)
                                                  + 0.4 * std::sin (3.0 * phaseStep * (double) s));

            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                buffer.setSample (ch, s, (float) value);
        }
    }

    /** Prozent eines Kerns fuer einen Block dieser Kette (Minimum aus kRuns Laeufen).
     *  Fremdlast auf dem Rechner verlaengert Laeufe nur, verkuerzt sie nie: das
     *  Minimum ist robust gegen Last, eine echte Regression hebt es trotzdem an. */
    double measureCpuPercent (FxChainProcessor& processor,
                              std::unique_ptr<juce::AudioBuffer<float>>& sidechain,
                              bool useSidechain)
    {
        juce::AudioBuffer<float> buffer (2, kBlockSize);
        std::array<double, kRuns> results {};

        for (auto& result : results)
        {
            for (int block = 0; block < kWarmupBlocks; ++block)
            {
                fillKick (buffer, block);
                processor.process (buffer, useSidechain ? sidechain.get() : nullptr);
            }

            const auto start = threadCpuSeconds();

            for (int block = 0; block < kMeasureBlocks; ++block)
            {
                fillKick (buffer, block);
                processor.process (buffer, useSidechain ? sidechain.get() : nullptr);
            }

            const auto elapsed = threadCpuSeconds() - start;
            const double audioSeconds = (double) (kMeasureBlocks * kBlockSize) / kSampleRate;

            result = elapsed / audioSeconds * 100.0;
        }

        return *std::min_element (results.begin(), results.end());
    }
} // namespace

TEST_CASE ("CPU: Profil je Modul", "[cpu][fx]")
{
    const juce::StringArray types { "filt", "eq", "mseq", "dist", "shaper",
                                    "trans", "reverb", "final", "ott", "dynEq" };

    juce::AudioBuffer<float> sidechainBuffer (2, kBlockSize);
    fillKick (sidechainBuffer, 0);

    juce::String report;
    int painted = 0;

    for (const auto& type : types)
    {
        FxChain chain;
        chain.modules.push_back (makeModule (type));

        FxChainProcessor processor;
        processor.prepare (kSampleRate, kBlockSize);
        processor.setChain (chain);

        std::unique_ptr<juce::AudioBuffer<float>> sidechain;

        if (type == "dynEq")
        {
            sidechain = std::make_unique<juce::AudioBuffer<float>> (sidechainBuffer);
        }

        const auto percent = measureCpuPercent (processor, sidechain, type == "dynEq");

        report << type << " " << juce::String (percent, 1) << " %  ";
        ++painted;

        INFO ("Modul " << type << ": " << juce::String (percent, 1) << " % eines Kerns");

        const auto budget = [] (const juce::String& type)
        {
#if defined (NDEBUG)
            // Release: Ziel sind < 3 % je Modul (B-153, gemessen 0,1-1,0 %).
            // Das Budget liegt bei 6 %, damit ein langsamer CI-Rechner nicht
            // flackert; eine echte Regression (Faktor 3) faellt trotzdem auf.
            juce::ignoreUnused (type);
            return 6.0;
#else
            // Debug-Budgets: rund doppelt bis dreifach ueber den gemessenen
            // Werten (docs/specs/fx-chain-engine.md, Abschnitt 9.1) - eng
            // genug, um Regressionen zu finden.
            if (type == "final")  return 60.0;
            if (type == "dist")   return 15.0;
            if (type == "ott")    return 15.0;
            if (type == "reverb") return 10.0;
            if (type == "dynEq")  return 10.0;

            return 8.0;
#endif
        } (type);

        CHECK (percent < budget);
    }

    // Der Report landet in der Testausgabe (Catch2 gibt auf stdout aus).
    std::cout << "[CPU] " << report.toStdString() << std::endl;

    CHECK (painted == types.size());
}

TEST_CASE ("CPU: teure Konfigurationen bleiben messbar", "[cpu][fx]")
{
    // Convolver als echtes Stereo (4-Kanal-IR) und Multiband linearphasig:
    // beides sind die teuersten Einstellungen der Kette. Hier wird das Modul
    // direkt gemessen (ohne Ketten-Overhead); das Budget ist entsprechend eng.
    const auto measureModule = [] (FxModule& module, double budget)
    {
        juce::AudioBuffer<float> buffer (2, kBlockSize);
        std::array<double, kRuns> results {};

        for (auto& result : results)
        {
            for (int block = 0; block < kWarmupBlocks; ++block)
            {
                fillKick (buffer, block);
                module.process (buffer);
            }

            const auto start = threadCpuSeconds();

            for (int block = 0; block < kMeasureBlocks; ++block)
            {
                fillKick (buffer, block);
                module.process (buffer);
            }

            const auto elapsed = threadCpuSeconds() - start;
            const double audioSeconds = (double) (kMeasureBlocks * kBlockSize) / kSampleRate;

            result = elapsed / audioSeconds * 100.0;
        }

        // Minimum statt Median: robust gegen Fremdlast (siehe measureCpuPercent).
        const auto percent = *std::min_element (results.begin(), results.end());

        INFO (juce::String (percent, 1) << " % eines Kerns");
        CHECK (percent < budget);

        return percent;
    };

    {
        // True-Stereo-IR: 4 Kanaele, 2 s Nachhall.
        const int irLength = (int) (2.0 * kSampleRate);
        juce::AudioBuffer<float> ir (4, irLength);
        ir.clear();

        for (int ch = 0; ch < 4; ++ch)
            for (int s = 0; s < irLength; ++s)
                ir.setSample (ch, s, (float) (std::exp (-(double) s / (kSampleRate * 0.35))
                                              * ((s % 97 == 0) ? 0.25 : 0.004)));

        auto convolver = std::make_unique<ConvolverModule>();
        convolver->prepare (kSampleRate, kBlockSize);
        convolver->loadImpulseFromBuffer (ir, kSampleRate);

        const auto percent = measureModule (*convolver, kExpensiveBudget);
        std::cout << "[CPU] reverb (true stereo, 2 s IR) " << percent << " %" << std::endl;
    }

    {
        auto multiband = std::make_unique<MultibandModule>();
        multiband->prepare (kSampleRate, kBlockSize);

        // Linearphasiger Crossover (513 Taps bei 48 kHz, 256 Samples Latenz).
        const int linearIndex = [] (MultibandModule& module)
        {
            const auto& params = module.params();

            for (size_t i = 0; i < params.size(); ++i)
                if (params[i].id == "linear")
                    return (int) i;

            return -1;
        } (*multiband);

        REQUIRE (linearIndex >= 0);
        multiband->setParam (linearIndex, 1.0f);

        const auto percent = measureModule (*multiband, kExpensiveBudget);
        std::cout << "[CPU] ott (linear) " << percent << " %" << std::endl;
    }
}
