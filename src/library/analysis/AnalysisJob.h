/*
 * B-27: Hintergrund-Analyse-Thread mit Fortschritt und Abbruch.
 *
 * Der Job nimmt eine Liste von Analyse-Aufgaben entgegen und arbeitet sie in
 * einem einzigen Hintergrund-Thread ab. Fortschritt (0..1) und Abbruch sind
 * thread-sicher; die Ergebnisse liegen in derselben Reihenfolge wie die
 * Aufgaben vor. Der Analyser laeuft immer im Worker-Thread und darf den
 * Message-Thread nicht blockieren.
 *
 * Lebenszeit: der Destruktor bricht ab und wartet hoechstens
 * `kDestructorWaitMs` auf das Ende des Threads (N10). Haengt ein Analyser
 * (z. B. ein WAV-Leser auf einem NAS), wird der Worker abgekoppelt: er besitzt
 * seinen Zustand selbst (`shared_ptr`) und beendet sich spaeter, ohne den
 * Message-Thread zu blockieren.
 */
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include "library/analysis/AnalysisCache.h"

namespace bfka
{

/** Eine Analyse-Aufgabe (Ticket B-27). */
struct AnalysisTask
{
    juce::String sampleKey;                 ///< Pfad oder stabile Kennung
    juce::AudioBuffer<float> audio;
    double sampleRate = 48000.0;
};

/**
 * Fuehrt Analyse-Aufgaben in einem Hintergrund-Thread aus (B-27).
 *
 * Fortschritt 0..1 und Abbruch sind thread-sicher. Ergebnisse kommen in
 * derselben Reihenfolge wie die Aufgaben. Der Job wird im Destruktor
 * gestoppt und beendet; `waitForCompletion()` blockiert bis fertig.
 */
class AnalysisJob
{
public:
    /** `analyser` wird fuer jede Aufgabe aufgerufen (Worker-Thread). */
    using Analyser = std::function<SampleAnalysis (const AnalysisTask&)>;

    /** Wie `Analyser`, mit Abbruch-Flag: lange Analysen sollten es abfragen (N10). */
    using AbortAwareAnalyser = std::function<SampleAnalysis (const AnalysisTask&,
                                                             const std::atomic<bool>& shouldAbort)>;

    /** Hoechstwartezeit des Destruktors auf den Worker (Millisekunden). */
    static constexpr int kDestructorWaitMs = 2000;

    explicit AnalysisJob (Analyser analyserToUse);
    explicit AnalysisJob (AbortAwareAnalyser analyserToUse);
    ~AnalysisJob();

    /** Startet die Liste im Hintergrund (vorheriger Lauf muss fertig sein). */
    void start (std::vector<AnalysisTask> tasks);

    /** Bittet um Abbruch; bereits fertige Ergebnisse bleiben erhalten. */
    void cancel();

    /**
     * Wartet bis der Thread fertig ist; `timeoutMs < 0` wartet unbegrenzt.
     * Rueckgabe: false, wenn die Zeit ablief und der Worker noch laeuft
     * (er bleibt dann zugeordnet; ein spaeterer Aufruf kann erneut warten).
     */
    bool waitForCompletion (int timeoutMs = -1);

    bool isRunning() const noexcept;
    bool wasCancelled() const noexcept;
    double progress() const noexcept;                  ///< 0..1
    int  completedCount() const noexcept;
    const std::vector<SampleAnalysis>& results() const noexcept;

private:
    /** Vom Worker mitbesessener Zustand: ueberlebt den AnalysisJob (N10). */
    struct Shared
    {
        AbortAwareAnalyser analyser;
        std::vector<AnalysisTask> queue;
        std::vector<SampleAnalysis> results;
        std::atomic<bool> cancelRequested { false };
        std::atomic<bool> running { false };
        std::atomic<bool> cancelled { false };
        std::atomic<double> progressValue { 0.0 };
        std::atomic<int> doneCount { 0 };
    };

    static void run (const std::shared_ptr<Shared>& state);

    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    std::thread worker;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AnalysisJob)
};

} // namespace bfka
