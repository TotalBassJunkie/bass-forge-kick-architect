#include "engine/KickRenderer.h"

#include <cmath>

namespace bfka
{

namespace
{
    /** Lineare Verstaerkung zu einem dB-Wert. */
    float dbToGain (double decibels) noexcept
    {
        return (float) std::pow (10.0, decibels / 20.0);
    }
} // namespace

// ---------------------------------------------------------------------------
// Lebenszyklus
// ---------------------------------------------------------------------------
void KickRenderer::prepare (double newSampleRate, int maxBlockSize)
{
    preparedSampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;
    preparedBlockSize  = juce::jmax (1, maxBlockSize);

    // Einzige Allokation des Renderers; im Audio-Thread wird nie wieder
    // Speicher angefordert.
    scratch.setSize (kChannels, preparedBlockSize, false, true, true);

    prepared = true;

    updateTimeline();

    // Die Voices kennen die Ausgaberate; die Quellen bleiben erhalten.
    for (auto& voice : voices)
        voice.prepare (preparedSampleRate, preparedBlockSize);

    reset();
}

void KickRenderer::reset()
{
    playing             = false;
    samplesSinceTrigger = 0;

    // Eine evtl. laufende Rampe sofort abschliessen, damit nach einem Stop kein
    // halb ausgesteuerter Zustand stehen bleibt.
    applyPendingAutoGainRequest();

    autoGainRampRemaining = 0;
    autoGainRampStep      = 0.0f;
    autoGainCurrent       = autoGainTarget;

    resetBodyMeasurement();

    for (auto& voice : voices)
        voice.reset();
}

// ---------------------------------------------------------------------------
// Slots
// ---------------------------------------------------------------------------
void KickRenderer::setSlot (int slotIndex,
                            const juce::AudioBuffer<float>* sample,
                            double sourceSampleRate,
                            const VoiceSettings& newSettings)
{
    if (slotIndex < 0 || slotIndex >= kNumSlots)
        return;

    const auto index = (size_t) slotIndex;

    voiceSettings[index] = newSettings;
    slotHasSample[index] = (sample != nullptr);

    forgetKeyAdoption (slotIndex);   // KEY TRACK: neue Quelle, alter Puffer/Offset gilt nicht mehr
    baseBuffer[index] = nullptr;
    baseRate[index]   = 0.0;

    auto& voice = voices[index];
    voice.prepare (preparedSampleRate, preparedBlockSize);
    // H1: ein alter vorgerenderter Puffer gehoert zur alten Quelle.
    voice.setPreRendered (nullptr, sourceSampleRate);
    voice.setSource (sample, sourceSampleRate);
    voice.setSettings (newSettings);

    updateSoloState();

    // Die Belegung hat sich geaendert: der Autogain-Messwert ist ungueltig.
    // Die Verstaerkung selbst bleibt stehen (kein Pegelsprung); der naechste
    // Kick misst neu und korrigiert ueber die Rampe.
    resetBodyMeasurement();
}

void KickRenderer::clearSlot (int slotIndex)
{
    if (slotIndex < 0 || slotIndex >= kNumSlots)
        return;

    const auto index = (size_t) slotIndex;

    voiceSettings[index] = VoiceSettings();
    slotHasSample[index] = false;

    forgetKeyAdoption (slotIndex);
    baseBuffer[index] = nullptr;
    baseRate[index]   = 0.0;

    voices[index].setPreRendered (nullptr, preparedSampleRate);
    voices[index].setSource (nullptr, preparedSampleRate);
    voices[index].reset();

    updateSoloState();
    resetBodyMeasurement();
}

void KickRenderer::setSlotPreRendered (int slotIndex,
                                       const juce::AudioBuffer<float>* buffer,
                                       double bufferSampleRate)
{
    if (slotIndex < 0 || slotIndex >= kNumSlots)
        return;

    // Direkter Weg (Message-Thread, Audio ausgesetzt): setzt die Basis. Eine
    // frueher uebernommene KEY-TRACK-Auswahl gilt nicht mehr; der naechste
    // Note-On uebernimmt den Eintrag des (ggf. neuen) Plans erneut.
    forgetKeyAdoption (slotIndex);
    baseBuffer[(size_t) slotIndex] = buffer;
    baseRate[(size_t) slotIndex]   = bufferSampleRate;
    voices[(size_t) slotIndex].setPreRendered (buffer, bufferSampleRate);
}

void KickRenderer::forgetKeyAdoption (int slotIndex) noexcept
{
    const auto index = (size_t) slotIndex;

    adoptedSerial[index].store (0, std::memory_order_relaxed);
    adoptedOffset[index].store (0, std::memory_order_relaxed);
    keyPlans.markInUse (slotIndex, nullptr);
    keyDiag[index].offset.store (kNoKeyOffset, std::memory_order_relaxed);
    keyDiag[index].pitch.store (0.0, std::memory_order_relaxed);
}

int KickRenderer::keyTrackAdoptedOffset (int slotIndex) const noexcept
{
    if (slotIndex < 0 || slotIndex >= kNumSlots)
        return kNoKeyOffset;

    return keyDiag[(size_t) slotIndex].offset.load (std::memory_order_relaxed);
}

double KickRenderer::keyTrackAdoptedPitch (int slotIndex) const noexcept
{
    if (slotIndex < 0 || slotIndex >= kNumSlots)
        return 0.0;

    return keyDiag[(size_t) slotIndex].pitch.load (std::memory_order_relaxed);
}

const VoiceSettings& KickRenderer::slotSettings (int slotIndex) const noexcept
{
    static const VoiceSettings empty;

    if (slotIndex < 0 || slotIndex >= kNumSlots)
        return empty;

    return voiceSettings[(size_t) slotIndex];
}

void KickRenderer::setSlotSettings (int slotIndex, const VoiceSettings& newSettings)
{
    if (slotIndex < 0 || slotIndex >= kNumSlots)
        return;

    const auto index = (size_t) slotIndex;

    voiceSettings[index] = newSettings;
    voices[index].setSettings (newSettings);

    updateSoloState();
}

bool KickRenderer::isSlotFilled (int slotIndex) const noexcept
{
    if (slotIndex < 0 || slotIndex >= kNumSlots)
        return false;

    return slotHasSample[(size_t) slotIndex];
}

void KickRenderer::updateSoloState() noexcept
{
    anySolo = false;

    for (size_t i = 0; i < (size_t) kNumSlots; ++i)
    {
        // Nur belegte Slots loesen Solo aus: ein leerer Solo-Slot darf den Kick
        // nicht stumm schalten.
        if (slotHasSample[i] && voiceSettings[i].solo)
        {
            anySolo = true;
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// Einstellungen und Zeitachse
// ---------------------------------------------------------------------------
// B-83b: `setRenderSettings()` laeuft auch aus `processBlock()` (FOLLOW DAW)
// und muss deshalb allokationsfrei bleiben. `updateTimeline()` rechnet nur,
// `startAutoGainRamp()` setzt Zaehler; keine der beiden Funktionen fordert
// Speicher an.
//
// M1: Der Aufruf ist thread-sicher. Jedes Feld ist ein eigenes Atomic, die
// abgeleitete Zeitachse ebenfalls; die Autogain-Rampe gehoert dem Audio-Thread
// und wird hier nur ueber `requestAutoGain()` angefordert.
void KickRenderer::setRenderSettings (const RenderSettings& newSettings)
{
    settings.bpm.store (newSettings.bpm, std::memory_order_relaxed);
    settings.cutToOneBeat.store (newSettings.cutToOneBeat, std::memory_order_relaxed);
    settings.tailFadeSeconds.store (newSettings.tailFadeSeconds, std::memory_order_relaxed);
    settings.autoGain.store (newSettings.autoGain, std::memory_order_relaxed);
    settings.autoGainTargetDb.store (newSettings.autoGainTargetDb, std::memory_order_relaxed);

    updateTimeline();

    // Autogain abgeschaltet: zurueck auf Einheitsverstaerkung (mit Rampe).
    if (! newSettings.autoGain)
        requestAutoGain (1.0f);
}

RenderSettings KickRenderer::renderSettings() const noexcept
{
    RenderSettings result;
    result.bpm              = settings.bpm.load (std::memory_order_relaxed);
    result.cutToOneBeat     = settings.cutToOneBeat.load (std::memory_order_relaxed);
    result.tailFadeSeconds  = settings.tailFadeSeconds.load (std::memory_order_relaxed);
    result.autoGain         = settings.autoGain.load (std::memory_order_relaxed);
    result.autoGainTargetDb = settings.autoGainTargetDb.load (std::memory_order_relaxed);
    return result;
}

void KickRenderer::updateTimeline() noexcept
{
    const auto rate = juce::jmax (1.0, preparedSampleRate);

    auto beat = (juce::int64) std::llround (beatLengthSeconds() * rate);

    if (beat < 1)
        beat = 1;

    const auto fadeSeconds = settings.tailFadeSeconds.load (std::memory_order_relaxed);
    auto fade = (juce::int64) std::llround (juce::jmax (0.0, fadeSeconds) * rate);
    fade = juce::jlimit ((juce::int64) 0, beat, fade);

    // Messfenster des Autogains (20 ms .. 120 ms nach dem Trigger).
    const auto bodyStart = (juce::int64) std::llround (kBodyWindowStartSeconds * rate);
    auto bodyEnd         = (juce::int64) std::llround (kBodyWindowEndSeconds * rate);

    if (bodyEnd <= bodyStart)
        bodyEnd = bodyStart + 1;

    beatSamples.store (beat, std::memory_order_relaxed);
    tailFadeSamples.store (fade, std::memory_order_relaxed);
    bodyStartSample.store (bodyStart, std::memory_order_relaxed);
    bodyEndSample.store (bodyEnd, std::memory_order_relaxed);
}

double KickRenderer::beatLengthSeconds() const noexcept
{
    auto tempo = settings.bpm.load (std::memory_order_relaxed);

    if (! (tempo > 0.0))          // faengt auch NaN ab
        tempo = 150.0;

    tempo = juce::jlimit (kMinBpm, kMaxBpm, tempo);

    return 60.0 / tempo;
}

double KickRenderer::kickLengthSeconds() const noexcept
{
    if (settings.cutToOneBeat.load (std::memory_order_relaxed))
        return beatLengthSeconds();

    // KICK LENGTH = FULL SAMPLE: die laengste belegte Voice bestimmt die Laenge.
    double longest = 0.0;

    for (size_t i = 0; i < voices.size(); ++i)
        if (slotHasSample[i] && voices[i].hasPlayableWindow())
            longest = juce::jmax (longest, voices[i].lengthSeconds());

    return longest > 0.0 ? longest : beatLengthSeconds();
}

// ---------------------------------------------------------------------------
// Wiedergabe
// ---------------------------------------------------------------------------
void KickRenderer::noteOn()
{
    if (! prepared)
        return;

    updateSoloState();
    applyPendingAutoGainRequest();

    playing             = true;
    samplesSinceTrigger = 0;

    resetBodyMeasurement();

    for (size_t i = 0; i < (size_t) kNumSlots; ++i)
    {
        auto& voice = voices[i];

        const auto audible = slotHasSample[i]
                                 && (! voiceSettings[i].mute)
                                 && ((! anySolo) || voiceSettings[i].solo);

        if (audible)
            voice.startAt (0);
        else
            voice.reset();
    }
}

void KickRenderer::noteOn (int midiNote)
{
    if (prepared)
        adoptKeyPlans (midiNote);

    noteOn();
}

void KickRenderer::adoptKeyPlans (int midiNote) noexcept
{
    if (midiNote < 0)
        return;

    for (int slot = 0; slot < kNumSlots; ++slot)
    {
        const auto* plan = keyPlans.planFor (slot);

        // Untracked: ein Atomic-Load, sonst nichts (kein Verhaltensunterschied).
        if (plan == nullptr || ! slotHasSample[(size_t) slot])
            continue;

        const auto index  = (size_t) slot;
        const int  offset = plan->offsetForNote (midiNote);

        if (plan->serial == adoptedSerial[index].load (std::memory_order_relaxed)
            && offset == adoptedOffset[index].load (std::memory_order_relaxed))
            continue;   // schon uebernommen

        const juce::AudioBuffer<float>* buffer = nullptr;
        double bufferRate = 0.0;
        double rawOffset  = (double) offset;
        double pitch      = voiceSettings[index].pitchSemitones + (double) offset;

        if (! plan->repitch)
        {
            const auto* entry = plan->find (offset);

            if (entry == nullptr)
            {
                // Kalter Cache: nie die Transposition der VORIGEN Note weiterspielen.
                // Stretch == 1: Rohquelle mit Offset am Leseschritt (richtige
                // Tonhoehe, ohne Rendering). Sonst die untransponierte Basis.
                // Der Plan wird NICHT als uebernommen vermerkt, damit der naechste
                // Note-On mit nachgerendertem Eintrag neu waehlt.
                if (plan->rawFallback)
                {
                    voices[index].adoptKeyTrack (nullptr, 0.0, rawOffset);
                    keyDiag[index].offset.store (offset, std::memory_order_relaxed);
                    keyDiag[index].pitch.store (pitch, std::memory_order_relaxed);
                }
                else
                {
                    voices[index].adoptKeyTrack (baseBuffer[index], baseRate[index], 0.0);
                    keyDiag[index].offset.store (0, std::memory_order_relaxed);
                    keyDiag[index].pitch.store (voiceSettings[index].pitchSemitones, std::memory_order_relaxed);
                }

                adoptedSerial[index].store (0, std::memory_order_relaxed);
                keyPlans.markInUse (slot, nullptr);   // die Voice liest keinen Plan-Puffer mehr
                continue;
            }

            pitch = entry->effectivePitch;

            if (entry->data != nullptr)
            {
                buffer     = &entry->data->buffer;
                bufferRate = entry->data->sampleRate;
                rawOffset  = 0.0;   // der Offset steckt im Puffer
            }
        }

        voices[index].adoptKeyTrack (buffer, bufferRate, rawOffset);

        // Erst jetzt als benutzt melden; die Lebensdauer-Regel in KeyPlanHandoff
        // deckt das Fenster dazwischen ab (Epoche).
        keyPlans.markInUse (slot, plan);
        adoptedSerial[index].store (plan->serial, std::memory_order_relaxed);
        adoptedOffset[index].store (offset, std::memory_order_relaxed);
        keyDiag[index].offset.store (offset, std::memory_order_relaxed);
        keyDiag[index].pitch.store (pitch, std::memory_order_relaxed);
    }
}

void KickRenderer::allNotesOff() noexcept
{
    playing             = false;
    samplesSinceTrigger = 0;

    resetBodyMeasurement();

    for (auto& voice : voices)
        voice.reset();
}

void KickRenderer::renderNextBlock (juce::AudioBuffer<float>& target, int startSample, int numSamples)
{
    if (! prepared)
        return;

    // M1: offenen Autogain-Wunsch der UI am Blockanfang uebernehmen.
    applyPendingAutoGainRequest();

    // M2: JUCE garantiert keine feste Blockgroesse. Ein Block, der groesser ist
    // als der in `prepare()` angelegte Summenpuffer, wird in Stuecken gerendert,
    // statt hinten abgeschnitten zu werden.
    const auto chunkSize = juce::jmax (1, scratch.getNumSamples());
    const auto targetSamples = target.getNumSamples();

    while (numSamples > 0 && playing && startSample >= 0 && startSample < targetSamples)
    {
        const auto chunk = juce::jmin (numSamples, chunkSize);

        renderChunk (target, startSample, chunk);

        startSample += chunk;
        numSamples  -= chunk;
    }
}

void KickRenderer::renderChunk (juce::AudioBuffer<float>& target, int startSample, int numSamples)
{
    if ((! playing) || numSamples <= 0)
        return;

    const auto targetChannels = target.getNumChannels();
    const auto targetSamples  = target.getNumSamples();

    if (targetChannels <= 0 || targetSamples <= 0)
        return;

    if (startSample < 0 || startSample >= targetSamples)
        return;

    auto samples = juce::jmin (numSamples, targetSamples - startSample, scratch.getNumSamples());

    if (samples <= 0)
        return;

    const auto cutToOneBeat = settings.cutToOneBeat.load (std::memory_order_relaxed);
    const auto beat         = beatSamples.load (std::memory_order_relaxed);

    // KICK LENGTH = 1 BEAT: hinter dem Beat traegt der Renderer nichts mehr bei.
    if (cutToOneBeat)
    {
        const auto remaining = beat - samplesSinceTrigger;

        samples = (int) juce::jlimit ((juce::int64) 0, (juce::int64) samples, remaining);
    }

    if (samples <= 0)
    {
        finishKick();
        return;
    }

    // --- 1) Summe der Voices ----------------------------------------------
    scratch.clear (0, samples);

    for (auto& voice : voices)
        if (voice.isActive())
            voice.renderNextBlock (scratch, 0, samples);

    // --- 2) Body-Pegel messen (bewusst VOR der Autogain-Stufe) -------------
    accumulateBodyEnergy (samples);

    // --- 3) Kick-Laenge und Autogain ---------------------------------------
    applyOutputGain (samples);

    // --- 4) Additiv in das Ziel --------------------------------------------
    addToTarget (target, startSample, samples);

    samplesSinceTrigger += (juce::int64) samples;

    if ((! bodyFinalised) && samplesSinceTrigger >= bodyEndSample.load (std::memory_order_relaxed))
        finaliseBodyMeasurement();

    if (cutToOneBeat && samplesSinceTrigger >= beat)
        finishKick();
    else if (! anyVoiceActive())
        finishKick();
}

void KickRenderer::finishKick() noexcept
{
    finaliseBodyMeasurement();

    playing = false;

    for (auto& voice : voices)
        voice.reset();
}

bool KickRenderer::anyVoiceActive() const noexcept
{
    return numActiveVoices() > 0;
}

int KickRenderer::numActiveVoices() const noexcept
{
    int count = 0;

    for (const auto& voice : voices)
        if (voice.isActive())
            ++count;

    return count;
}

// ---------------------------------------------------------------------------
// Autogain
// ---------------------------------------------------------------------------
void KickRenderer::resetAutoGain() noexcept
{
    resetBodyMeasurement();
    requestAutoGain (1.0f);
}

void KickRenderer::resetBodyMeasurement() noexcept
{
    bodySumSquares = 0.0;
    bodyValues     = 0;
    bodyFinalised  = false;
    bodyMeasured   = false;
    bodyRmsDbValue = 0.0f;
}

void KickRenderer::accumulateBodyEnergy (int numSamples) noexcept
{
    if (bodyFinalised || numSamples <= 0)
        return;

    const auto from = juce::jmax (samplesSinceTrigger, bodyStartSample.load (std::memory_order_relaxed));
    const auto to   = juce::jmin (samplesSinceTrigger + (juce::int64) numSamples,
                                  bodyEndSample.load (std::memory_order_relaxed));

    if (to <= from)
        return;

    const auto offset   = (int) (from - samplesSinceTrigger);
    const auto count    = (int) (to - from);
    const auto channels = scratch.getNumChannels();

    double sum = 0.0;

    for (int ch = 0; ch < channels; ++ch)
    {
        const auto* data = scratch.getReadPointer (ch, offset);

        for (int n = 0; n < count; ++n)
        {
            const auto value = (double) data[n];
            sum += value * value;
        }
    }

    bodySumSquares += sum;
    bodyValues     += (juce::int64) count * (juce::int64) channels;
}

void KickRenderer::finaliseBodyMeasurement() noexcept
{
    if (bodyFinalised)
        return;

    bodyFinalised = true;

    const auto targetDb = settings.autoGainTargetDb.load (std::memory_order_relaxed);

    if ((! settings.autoGain.load (std::memory_order_relaxed)) || targetDb != targetDb)
        return;

    if (bodyValues <= 0)
        return;

    const auto meanSquare = bodySumSquares / (double) bodyValues;

    if (! (meanSquare > 0.0))
        return;   // Stille: keine Korrektur, keine Division durch 0

    // 20 * log10 (rms) == 10 * log10 (meanSquare)
    bodyRmsDbValue = (float) (10.0 * std::log10 (meanSquare));
    bodyMeasured   = true;

    const auto correctionDb = juce::jlimit (-(double) kMaxAutoGainDb,
                                            (double) kMaxAutoGainDb,
                                            (double) targetDb
                                                - (double) bodyRmsDbValue);

    startAutoGainRamp (dbToGain (correctionDb));
}

void KickRenderer::requestAutoGain (float targetLinear) noexcept
{
    // Nie von aussen rampen: nur den Wunsch hinterlegen (M1).
    autoGainRequest.store (targetLinear > 0.0f ? targetLinear : 0.0f, std::memory_order_release);
}

void KickRenderer::applyPendingAutoGainRequest() noexcept
{
    const auto request = autoGainRequest.exchange (-1.0f, std::memory_order_acq_rel);

    if (request >= 0.0f)
        startAutoGainRamp (request);
}

void KickRenderer::startAutoGainRamp (float targetLinear) noexcept
{
    autoGainTarget = (targetLinear > 0.0f) ? targetLinear : 0.0f;

    const auto rampSamples = juce::jmax (1,
                                         (int) std::lround (kAutoGainRampSeconds
                                                                * juce::jmax (1.0, preparedSampleRate)));

    const auto delta = autoGainTarget - autoGainCurrent;

    if (std::abs (delta) <= 1.0e-6f)
    {
        autoGainCurrent       = autoGainTarget;
        autoGainRampStep      = 0.0f;
        autoGainRampRemaining = 0;
        return;
    }

    autoGainRampStep      = delta / (float) rampSamples;
    autoGainRampRemaining = rampSamples;
}

// ---------------------------------------------------------------------------
// Huelle und Summenausgabe
// ---------------------------------------------------------------------------
void KickRenderer::applyOutputGain (int numSamples) noexcept
{
    juce::int64 fadeLength = 0;
    juce::int64 fadeStart  = 0;

    const auto tailFade = tailFadeSamples.load (std::memory_order_relaxed);

    if (settings.cutToOneBeat.load (std::memory_order_relaxed) && tailFade > 0)
    {
        fadeLength = tailFade;
        fadeStart  = juce::jmax ((juce::int64) 0,
                                 beatSamples.load (std::memory_order_relaxed) - fadeLength);
    }

    const auto channels = scratch.getNumChannels();

    for (int n = 0; n < numSamples; ++n)
    {
        auto gain = 1.0f;

        // Weiches Ausblenden am Beat-Ende: raised cosine von 1 auf 0. Das letzte
        // Sample vor dem Beat landet exakt auf 0, damit der Schnitt klicktfrei ist.
        if (fadeLength > 0)
        {
            const auto position = samplesSinceTrigger + (juce::int64) n + 1;

            if (position > fadeStart)
            {
                const auto u = juce::jlimit (0.0, 1.0,
                                             (double) (position - fadeStart) / (double) fadeLength);

                gain = (float) (0.5 * (1.0 + std::cos (juce::MathConstants<double>::pi * u)));
            }
        }

        // Autogain: lineare Rampe ueber mindestens kAutoGainRampSeconds.
        if (autoGainRampRemaining > 0)
        {
            autoGainCurrent += autoGainRampStep;
            --autoGainRampRemaining;

            if (autoGainRampRemaining == 0)
                autoGainCurrent = autoGainTarget;
        }

        gain *= autoGainCurrent;

        if (gain == 1.0f)
            continue;

        for (int ch = 0; ch < channels; ++ch)
            scratch.getWritePointer (ch)[n] *= gain;
    }
}

void KickRenderer::addToTarget (juce::AudioBuffer<float>& target,
                                int startSample,
                                int numSamples) const noexcept
{
    const auto targetChannels  = target.getNumChannels();
    const auto scratchChannels = scratch.getNumChannels();

    if (targetChannels <= 0 || scratchChannels <= 0)
        return;

    if (targetChannels == 1)
    {
        // Mono-Ziel: Mittelwert aus links und rechts (der Kick ist stereo).
        const auto* left  = scratch.getReadPointer (0);
        const auto* right = (scratchChannels > 1) ? scratch.getReadPointer (1) : left;
        auto* output      = target.getWritePointer (0);

        for (int n = 0; n < numSamples; ++n)
            output[startSample + n] += 0.5f * (left[n] + right[n]);

        return;
    }

    for (int ch = 0; ch < targetChannels; ++ch)
    {
        const auto sourceChannel = juce::jmin (ch, scratchChannels - 1);

        const auto* input = scratch.getReadPointer (sourceChannel);
        auto* output      = target.getWritePointer (ch);

        for (int n = 0; n < numSamples; ++n)
            output[startSample + n] += input[n];
    }
}

} // namespace bfka
