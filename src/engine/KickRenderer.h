#pragma once
// B-83b: FOLLOW DAW - das wirksame Tempo kommt aus dem Host-Playhead.

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>

#include "engine/KeyTrackHandoff.h"
#include "engine/SampleVoice.h"

namespace bfka
{

/**
 * Einstellungen des Kick-Renderers.
 *
 * `bpm` kommt aus dem Transport (FOLLOW DAW oder MANUAL), `cutToOneBeat`
 * entspricht dem Settings-Eintrag KICK LENGTH (1 BEAT vs. FULL SAMPLE).
 */
struct RenderSettings
{
    /** Tempo des Kicks; bestimmt die Beat-Laenge (60/bpm). */
    double bpm = 150.0;

    /** true = nach 60/bpm Sekunden ist der Kick zu Ende (KICK LENGTH 1 BEAT). */
    bool cutToOneBeat = true;

    /** Dauer des weichen Ausblendens am Beat-Ende (nur bei cutToOneBeat). */
    double tailFadeSeconds = 0.01;

    /** Autogain ein/aus (Settings-Eintrag AUTO GAIN). */
    bool autoGain = true;

    /** Zielpegel des "Bodys" in dBFS (0 dB = Vollaussteuerung). */
    float autoGainTargetDb = 0.0f;
};

/**
 * Der Kick-Renderer: summiert die zwoelf Sample-Voices zum fertigen Kick und
 * uebernimmt alles, was nicht Voice-DSP ist.
 *
 * Verantwortung je Block:
 * @code
 *   1. Scratch leeren, alle aktiven Voices additiv hineinrendern
 *   2. Body-RMS im Fenster 20..120 ms messen (VOR der Autogain-Stufe)
 *   3. Kick-Laenge (cutToOneBeat) und Autogain als Huelle aufmultiplizieren
 *   4. Scratch additiv in das Ziel addieren
 * @endcode
 *
 * Solo-Logik: Ist irgendein belegter Slot auf Solo, klingen nur Solo-Slots.
 * Mute schlaegt Solo (ein stummer Solo-Slot bleibt stumm).
 *
 * Threading-Vertrag:
 *  - `prepare()`, `reset()`, `setSlot()`, `clearSlot()`, `setRenderSettings()`
 *    und `noteOn()` laufen auf dem Message-Thread und duerfen allokieren; sie
 *    duerfen nicht parallel zu `renderNextBlock()` laufen.
 *  - `renderNextBlock()` laeuft auf dem Audio-Thread und allokiert nicht, loggt
 *    nicht und nimmt keine Sperre (der Scratch-Puffer wird in `prepare()`
 *    angelegt).
 *  - Ausnahme (B-83b): `setRenderSettings()` wird bei FOLLOW DAW aus
 *    `processBlock()` aufgerufen. Es allokiert nicht.
 *  - M1: `setRenderSettings()` ist von jedem Thread aus sicher. Die Felder der
 *    Einstellungen und die daraus abgeleitete Zeitachse sind einzelne Atomics;
 *    die Autogain-Rampe (Lese-/Schreibzustand des Audio-Threads) wird nie von
 *    aussen angefasst: ein Aufrufer hinterlaesst nur einen atomaren Wunsch
 *    (`autoGainRequest`), den `renderNextBlock()` zu Beginn des Blocks
 *    uebernimmt.
 */
class KickRenderer
{
public:
    /** Anzahl der Slots (wie KickState). */
    static constexpr int kNumSlots = 12;

    /** Interner Summenbus: der Kick ist stereo. */
    static constexpr int kChannels = 2;

    /** Plausibles Tempo-Fenster; schuetzt vor Division durch 0 und Unsinn. */
    static constexpr double kMinBpm = 20.0;
    static constexpr double kMaxBpm = 960.0;

    /** Messfenster des Autogains ("Body", bewusst ohne Transientenspitze). */
    static constexpr double kBodyWindowStartSeconds = 0.020;
    static constexpr double kBodyWindowEndSeconds   = 0.120;

    /** Mindestdauer der Autogain-Rampe (Glättung ueber Bloecke). */
    static constexpr double kAutoGainRampSeconds = 0.020;

    /** Grenzen der Autogain-Korrektur; ausserhalb wird geklemmt. */
    static constexpr float kMaxAutoGainDb = 24.0f;

    KickRenderer() = default;

    // --- Lebenszyklus ------------------------------------------------------
    /** Audio-Vorbereitung; legt den Summenpuffer an. */
    void prepare (double sampleRate, int maxBlockSize);

    /** Haelt die Wiedergabe an und setzt die Messung zurueck (kein Allokieren). */
    void reset();

    bool   isPrepared() const noexcept { return prepared; }
    double sampleRate() const noexcept { return preparedSampleRate; }

    // --- Slots -------------------------------------------------------------
    /**
     * Belegt einen Slot. Der Quellbuffer wird NICHT kopiert und muss die Voice
     * ueberleben (nullptr = Slot leeren).
     */
    void setSlot (int slotIndex,
                  const juce::AudioBuffer<float>* sample,
                  double sourceSampleRate,
                  const VoiceSettings& settings);

    /** Leert einen Slot. */
    void clearSlot (int slotIndex);

    /**
     * Haengt einen vorgerenderten Puffer (KEEP PITCH, H1) an einen Slot.
     * Der Puffer wird NICHT besessen und muss die Voice ueberleben; `nullptr`
     * schaltet auf die Rohquelle zurueck. Message-Thread, allokiert nicht.
     */
    void setSlotPreRendered (int slotIndex,
                             const juce::AudioBuffer<float>* buffer,
                             double bufferSampleRate);

    /** Einstellungen eines Slots (ungueltiger Index liefert eine leere Vorlage). */
    const VoiceSettings& slotSettings (int slotIndex) const noexcept;

    /**
     * Aendert nur die Einstellungen eines belegten Slots (B-154).
     *
     * Fuer Regler-Aenderungen aus der KICK-Seite: die Quelle bleibt, nur Vol,
     * Position, Trims, Fades und Mute/Solo werden uebernommen. Eine laufende
     * Voice rechnet ab dem naechsten Sample mit dem neuen Fenster; `mute` und
     * `solo` wirken beim naechsten `noteOn()`.
     *
     * Laeuft auf dem Message-Thread, allokiert nicht.
     */
    void setSlotSettings (int slotIndex, const VoiceSettings& newSettings);

    /** Ist der Slot belegt? */
    bool isSlotFilled (int slotIndex) const noexcept;

    // --- Einstellungen -----------------------------------------------------
    void setRenderSettings (const RenderSettings& newSettings);
    /** Momentaufnahme der Einstellungen (M1: Kopie, jedes Feld atomar gelesen). */
    RenderSettings renderSettings() const noexcept;

    /** Aktuell wirksames Tempo in BPM. */
    double bpm() const noexcept { return settings.bpm.load (std::memory_order_relaxed); }

    // --- Wiedergabe --------------------------------------------------------
    /** Startet alle klingenden Voices bei 0 (Trigger des Kicks). */
    void noteOn();

    /**
     * Wie `noteOn()`, mit der gespielten MIDI-Note (N2, KEY TRACK Phase 2).
     *
     * Audio-Thread-tauglich (allokiert nicht, ohne Sperre, rendert nie): vor dem
     * Start uebernimmt jede Voice mit veroeffentlichtem `SlotKeyPlan` den
     * passenden Eintrag (vorgerenderter Puffer bzw. Offset) fuer diese Note.
     * Ohne Plan (kein KEY-TRACK-Slot) ist das genau `noteOn()`. Fehlt der
     * Eintrag (kalter Cache, Note ausserhalb der aufgewaermten Offsets), spielt
     * die Voice nie die Transposition der vorigen Note: bei Stretch == 1 die
     * Rohquelle mit dem Offset am Leseschritt (richtige Tonhoehe, ohne Rendering,
     * Laenge/Klang wie REPITCH), sonst die untransponierte Basis. Der
     * Message-Thread rendert nach, die naechste Note trifft.
     * Mitten in einer laufenden Voice wird nie getauscht.
     */
    void noteOn (int midiNote);

    /** Uebergabe der KEY-TRACK-Plaene (Message -> Audio); siehe `KeyPlanHandoff`. */
    KeyPlanHandoff& keyTrackHandoff() noexcept { return keyPlans; }
    const KeyPlanHandoff& keyTrackHandoff() const noexcept { return keyPlans; }

    /** Zuletzt uebernommener KEY-TRACK-Offset eines Slots (`kNoKeyOffset` = keiner). Diagnose/Test. */
    static constexpr int kNoKeyOffset = 9999;
    int    keyTrackAdoptedOffset (int slotIndex) const noexcept;

    /** Wirksamer Pitch (Nutzer + Offset) des zuletzt uebernommenen Eintrags (Diagnose/Test). */
    double keyTrackAdoptedPitch (int slotIndex) const noexcept;

    /** Liest die Voice eines Slots (Diagnose/Test, z. B. `keyTrackOffset()`). */
    const SampleVoice* voiceAt (int slotIndex) const noexcept
    {
        return (slotIndex >= 0 && slotIndex < kNumSlots) ? &voices[(size_t) slotIndex] : nullptr;
    }

    /**
     * M14: All-Notes-Off/All-Sound-Off. Haelt den laufenden Kick an und setzt die
     * Voices zurueck (kein Allokieren; auch aus dem Audio-Thread zulaessig).
     * Die laufende Autogain-Messung wird verworfen, weil sie nur einen
     * abgebrochenen Kick sehen wuerde.
     */
    void allNotesOff() noexcept;

    /** Addiert den naechsten Block des Kicks in `target` (additiv). */
    void renderNextBlock (juce::AudioBuffer<float>& target, int startSample, int numSamples);

    /** Laeuft gerade ein Kick? */
    bool isPlaying() const noexcept { return playing; }

    /** Anzahl der gerade klingenden Voices. */
    int numActiveVoices() const noexcept;

    // --- Laenge ------------------------------------------------------------
    /** Beat-Laenge in Sekunden (60/bpm), geklemmt auf [kMinBpm, kMaxBpm]. */
    double beatLengthSeconds() const noexcept;

    /**
     * Laenge des Kicks in Sekunden, wie er gerade klingt (B-147).
     *
     * Bei `cutToOneBeat` ist das die Beat-Laenge; bei KICK LENGTH = FULL SAMPLE
     * die laengste belegte Voice (mindestens die Beat-Laenge, damit die
     * Hüllkurven von `shaper` nicht in die Stille laufen).
     */
    double kickLengthSeconds() const noexcept;

    /** Beat-Laenge in Ausgabe-Samples. */
    juce::int64 beatLengthSamples() const noexcept { return beatSamples.load (std::memory_order_relaxed); }

    // --- Autogain ----------------------------------------------------------
    /** Aktuell angewandte Kick-Verstaerkung (linear, rampenbehaftet). */
    float autoGainLinear() const noexcept { return autoGainCurrent; }

    /** Zielverstaerkung der laufenden Rampe (linear); ein offener Wunsch zaehlt mit. */
    float autoGainTargetLinear() const noexcept
    {
        const auto request = autoGainRequest.load (std::memory_order_acquire);
        return request >= 0.0f ? request : autoGainTarget;
    }

    /** Wurde fuer den letzten Kick ein Body-Pegel gemessen? */
    bool hasBodyMeasurement() const noexcept { return bodyMeasured; }

    /** Gemessener Body-RMS des letzten Kicks in dBFS (0, wenn nicht gemessen). */
    float bodyRmsDb() const noexcept { return bodyRmsDbValue; }

    /** Setzt die Autogain-Kalibrierung zurueck (Verstaerkung bleibt). */
    void resetAutoGain() noexcept;

private:
    void adoptKeyPlans (int midiNote) noexcept;
    void forgetKeyAdoption (int slotIndex) noexcept;
    void updateTimeline() noexcept;
    void updateSoloState() noexcept;
    void resetBodyMeasurement() noexcept;
    void accumulateBodyEnergy (int numSamples) noexcept;
    void finaliseBodyMeasurement() noexcept;
    void startAutoGainRamp (float targetLinear) noexcept;
    void requestAutoGain (float targetLinear) noexcept;
    void applyPendingAutoGainRequest() noexcept;
    void renderChunk (juce::AudioBuffer<float>& target, int startSample, int numSamples);
    void applyOutputGain (int numSamples) noexcept;
    void addToTarget (juce::AudioBuffer<float>& target, int startSample, int numSamples) const noexcept;
    void finishKick() noexcept;
    bool anyVoiceActive() const noexcept;

    // --- Slots -------------------------------------------------------------
    std::array<SampleVoice, (size_t) kNumSlots>   voices;
    std::array<VoiceSettings, (size_t) kNumSlots> voiceSettings {};
    std::array<bool, (size_t) kNumSlots>          slotHasSample {};
    bool anySolo = false;

    // --- KEY TRACK (N2, Phase 2) ---------------------------------------------
    KeyPlanHandoff keyPlans;

    /** Nur der Audio-Thread: zuletzt uebernommener Plan (Folgenummer) und Offset je Slot. */
    /** Atomar (relaxed): `forgetKeyAdoption()` schreibt sie vom Message-Thread (Audio ausgesetzt). */
    std::array<std::atomic<std::uint64_t>, (size_t) kNumSlots> adoptedSerial {};
    std::array<std::atomic<int>, (size_t) kNumSlots>           adoptedOffset {};

    /** Basis-Puffer des direkten Wegs (`setSlotPreRendered`, nur im ausgesetzten Zustand geschrieben). */
    std::array<const juce::AudioBuffer<float>*, (size_t) kNumSlots> baseBuffer {};
    std::array<double, (size_t) kNumSlots>                          baseRate {};

    struct KeyDiag
    {
        std::atomic<int>    offset { kNoKeyOffset };
        std::atomic<double> pitch  { 0.0 };
    };

    std::array<KeyDiag, (size_t) kNumSlots> keyDiag;

    // --- Konfiguration -----------------------------------------------------
    /** M1: Einstellungen als einzelne Atomics (Schreiber: UI und Audio-Thread). */
    struct AtomicSettings
    {
        std::atomic<double> bpm              { 150.0 };
        std::atomic<bool>   cutToOneBeat     { true };
        std::atomic<double> tailFadeSeconds  { 0.01 };
        std::atomic<bool>   autoGain         { true };
        std::atomic<float>  autoGainTargetDb { 0.0f };
    };

    AtomicSettings settings;

    /** Offener Autogain-Wunsch (linear, < 0 = keiner); nur der Audio-Thread rampt. */
    std::atomic<float> autoGainRequest { -1.0f };

    /** Summenpuffer, in prepare() angelegt; nie im Audio-Thread vergroessert. */
    juce::AudioBuffer<float> scratch;

    double preparedSampleRate = 48000.0;
    int    preparedBlockSize  = 512;
    bool   prepared           = false;

    // --- Laufzeit ----------------------------------------------------------
    bool        playing             = false;
    juce::int64 samplesSinceTrigger = 0;

    // Zeitachse (M1: atomar, weil `setRenderSettings()` sie neu berechnet).
    std::atomic<juce::int64> beatSamples      { 0 };   ///< Laenge des Kicks in Samples
    std::atomic<juce::int64> tailFadeSamples  { 0 };   ///< Dauer des Ausblendens am Beat-Ende
    std::atomic<juce::int64> bodyStartSample  { 0 };   ///< Beginn des Messfensters
    std::atomic<juce::int64> bodyEndSample    { 0 };   ///< Ende des Messfensters (exklusiv)

    // --- Autogain-Messung --------------------------------------------------
    double      bodySumSquares = 0.0;   ///< Summe der Quadrate (alle Kanaele)
    juce::int64 bodyValues     = 0;     ///< Anzahl ausgewerteter Werte
    bool        bodyFinalised  = false; ///< Messung abgeschlossen
    bool        bodyMeasured   = false; ///< gueltiger Messwert vorhanden
    float       bodyRmsDbValue = 0.0f;  ///< Messwert des letzten Kicks

    // --- Autogain-Stufe ----------------------------------------------------
    float autoGainCurrent       = 1.0f;
    float autoGainTarget        = 1.0f;
    float autoGainRampStep      = 0.0f;
    int   autoGainRampRemaining = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KickRenderer)
};

} // namespace bfka
