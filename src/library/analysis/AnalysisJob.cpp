/*
 * B-27: Hintergrund-Analyse-Thread mit Fortschritt und Abbruch.
 *
 * Umsetzung: ein `std::thread` ruft `AnalysisJob::run()` auf. Der gesamte
 * Laufzeitzustand (Queue, Ergebnisse, Atomics, Analyser) liegt in einem
 * `Shared`, das der Worker per `shared_ptr` mitbesitzt (N10): Der Destruktor
 * wartet nur begrenzt; haengt ein Analyser, wird der Worker abgekoppelt und
 * beendet sich spaeter allein, ohne auf zerstoerten Speicher zuzugreifen.
 */
#include "library/analysis/AnalysisJob.h"

#include <chrono>

namespace bfka
{

AnalysisJob::AnalysisJob (Analyser analyserToUse)
{
    if (analyserToUse != nullptr)
        shared->analyser = [fn = std::move (analyserToUse)] (const AnalysisTask& task,
                                                             const std::atomic<bool>&)
        {
            return fn (task);
        };
}

AnalysisJob::AnalysisJob (AbortAwareAnalyser analyserToUse)
{
    shared->analyser = std::move (analyserToUse);
}

AnalysisJob::~AnalysisJob()
{
    cancel();

    // N10: begrenzt warten. Haengt der Analyser (NAS-Lesezugriff), den Worker
    // abkoppeln statt den Message-Thread unbegrenzt zu blockieren.
    if (! waitForCompletion (kDestructorWaitMs) && worker.joinable())
        worker.detach();
}

void AnalysisJob::start (std::vector<AnalysisTask> tasks)
{
    // Ein noch laufender (oder noch nicht abgeraeumter) Job wird erst
    // abgeschlossen, dann neu gestartet.
    if (worker.joinable())
    {
        if (! waitForCompletion (kDestructorWaitMs))
        {
            // Der alte Worker haengt: abkoppeln und mit frischem Zustand weiter.
            // Der alte Worker haelt sein eigenes `Shared`.
            shared->cancelRequested.store (true);
            worker.detach();

            auto fresh = std::make_shared<Shared>();
            fresh->analyser = shared->analyser;
            shared = std::move (fresh);
        }
    }

    shared->queue = std::move (tasks);
    shared->results.assign (shared->queue.size(), SampleAnalysis {});

    shared->cancelRequested.store (false);
    shared->cancelled.store (false);
    shared->doneCount.store (0);
    shared->progressValue.store (0.0);
    shared->running.store (true);

    try
    {
        worker = std::thread ([state = shared] { run (state); });
    }
    catch (...)
    {
        // Thread konnte nicht angelegt werden: der Job gilt als beendet.
        shared->running.store (false);
    }
}

void AnalysisJob::cancel()
{
    shared->cancelRequested.store (true);
}

bool AnalysisJob::waitForCompletion (int timeoutMs)
{
    if (! worker.joinable())
        return true;

    if (timeoutMs >= 0)
    {
        const auto deadline = std::chrono::steady_clock::now()
                              + std::chrono::milliseconds (timeoutMs);

        while (shared->running.load())
        {
            if (std::chrono::steady_clock::now() >= deadline)
                return false;

            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
    }

    worker.join();
    return true;
}

bool AnalysisJob::isRunning() const noexcept
{
    return shared->running.load();
}

bool AnalysisJob::wasCancelled() const noexcept
{
    return shared->cancelled.load();
}

double AnalysisJob::progress() const noexcept
{
    return shared->progressValue.load();
}

int AnalysisJob::completedCount() const noexcept
{
    return shared->doneCount.load();
}

const std::vector<SampleAnalysis>& AnalysisJob::results() const noexcept
{
    return shared->results;
}

void AnalysisJob::run (const std::shared_ptr<Shared>& state)
{
    const int total = (int) state->queue.size();

    for (int i = 0; i < total; ++i)
    {
        if (state->cancelRequested.load())
        {
            state->cancelled.store (true);
            break;
        }

        try
        {
            if (state->analyser != nullptr)
                state->results[(size_t) i] = state->analyser (state->queue[(size_t) i],
                                                              state->cancelRequested);
        }
        catch (...)
        {
            // Fehler in der Analyse: Ergebnis bleibt Standard, kein Abbruch.
        }

        state->doneCount.store (i + 1);
        state->progressValue.store ((double) (i + 1) / (double) total);
    }

    state->running.store (false);
}

} // namespace bfka
