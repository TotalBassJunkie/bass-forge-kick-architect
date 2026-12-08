// B-83b: FOLLOW DAW - Host-BPM aus dem Playhead, gedrosselt auf 4/Sekunde.
#include "plugin/PluginProcessor.h"
#include "plugin/PluginEditor.h"

#include <algorithm>
#include <cmath>

#include "core/FxChainIO.h"
#include "core/ParameterRegistry.h"
#include "core/Version.h"
#include "core/Log.h"
#include "core/WavWriter.h"
#include "engine/OfflineRenderer.h"
#include "fx/FxParamBridge.h"
#include "fx/modules/KickShaperModule.h"
#include "library/SampleLibrary.h"

namespace bfka
{

PluginProcessor::PluginProcessor()
    : juce::AudioProcessor (BusesProperties()
                                // Detektor-Quellen (B-146), beide optional:
                                // `Input` ist der Haupt-Eingang, den der Host
                                // in-place mit dem Ausgang teilt; `Sidechain`
                                // ist der VST3-Aux-Bus und hat Vorrang.
                                .withInput ("Input", juce::AudioChannelSet::stereo(), false)
                                .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createLayout())
{
    // Wurzel `BFKAKick`: enthaelt Slots, `<FxChain>` und die Metadaten. Die
    // Parameterwerte kommen beim Capture ohnehin aus dem APVTS und werden dort
    // ueberschrieben; so gibt es nur ein Schema fuer den Gesamt-Zustand (B-143).
    extraState = KickState{}.toValueTree();

    // M16: Content-Root hier aufloesen (Message-Thread beim Instanziieren).
    // `prepareToPlay()` laeuft je nach Host-Wrapper nicht auf dem Message-Thread
    // und soll keine Dateisystem-Zugriffe (`isDirectory()`) machen.
    contentRoot = defaultContentRoot();
    log::i ("Content-Root: " + contentRoot.getFullPathName()
            + (contentRoot.isDirectory() ? " (vorhanden)" : " (fehlt)"));

    // K2: Host-Automation der FX-Proxy-Parameter auf die Module spiegeln.
    const auto& registry = ParameterRegistry::get();

    for (int slot = 0; slot < registry.numFxSlots(); ++slot)
        for (int proxy = 0; proxy < FxParamBridge::kNumProxies; ++proxy)
            apvts.addParameterListener (FxParamBridge::parameterId (slot, proxy), this);

    // N2: Host-Automation von Pitch/Stretch je Slot (nur Merker, siehe `parameterChanged()`).
    for (const auto& d : registry.all())
        if (d.domain == ParamDomain::slot)
            apvts.addParameterListener (d.id, this);

    // N2 (KEY TRACK): der Timer laeuft immer (Tick ist ohne KEY-TRACK-Slots fast leer),
    // damit auch Zustaende, die ein Host von einem anderen Thread einspielt, ihr
    // Aufwaermen bekommen. Ohne Message-Thread (anderer Aufrufer) holt es der AsyncUpdater nach.
    if (isKeyTrackThread())
        ensureKeyTrackTimer();
    else
        triggerAsyncUpdate();

    log::i (juce::String (Version::productName) + " " + Version::get() + " gestartet");
}

PluginProcessor::~PluginProcessor()
{
    stopTimer();
    cancelPendingUpdate();

    const auto& registry = ParameterRegistry::get();

    for (int slot = 0; slot < registry.numFxSlots(); ++slot)
        for (int proxy = 0; proxy < FxParamBridge::kNumProxies; ++proxy)
            apvts.removeParameterListener (FxParamBridge::parameterId (slot, proxy), this);

    for (const auto& d : registry.all())
        if (d.domain == ParamDomain::slot)
            apvts.removeParameterListener (d.id, this);
}

juce::AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    const auto& registry = ParameterRegistry::get();

    // M15: Parameter in Gruppen je Slot / Globals / FX-Slot legen. Die Registry-
    // Reihenfolge bleibt erhalten (Gruppen entstehen aus aufeinanderfolgenden
    // Eintraegen), IDs und Automation bleiben unveraendert.
    std::unique_ptr<juce::AudioProcessorParameterGroup> group;
    juce::String groupKey;

    const auto groupKeyFor = [] (const ParamDesc& d)
    {
        switch (d.domain)
        {
            case ParamDomain::slot:   return "slot" + juce::String (d.slot);
            case ParamDomain::global: return juce::String ("global");
            case ParamDomain::fx:     return "fx" + juce::String (d.slot);
        }

        return juce::String();
    };

    const auto groupTitleFor = [] (const ParamDesc& d)
    {
        switch (d.domain)
        {
            case ParamDomain::slot:   return "Slot " + juce::String (d.slot + 1);
            case ParamDomain::global: return juce::String ("Global");
            case ParamDomain::fx:     return "FX " + juce::String (d.slot + 1);
        }

        return juce::String();
    };

    for (const auto& d : registry.all())
    {
        const auto key = groupKeyFor (d);

        if (key != groupKey)
        {
            if (group != nullptr)
                layout.add (std::move (group));

            group    = std::make_unique<juce::AudioProcessorParameterGroup> (key, groupTitleFor (d), " | ");
            groupKey = key;
        }

        // Anzeige-Text ueber die Registry (dB, st, %, ON/OFF, ...). Die Registry
        // ist ein Singleton und lebt laenger als der Parameter, daher Zeiger.
        const auto* desc = &d;
        const juce::ParameterID pid { d.id, 1 };

        if (d.curve == ParamCurve::boolean)
        {
            // Mute/Solo sind diskret (zwei Stufen, ON/OFF). Die Speicherung bleibt
            // der normierte Wert 0/1 wie bisher, IDs und Reihenfolge sind gleich.
            const auto attributes = juce::AudioParameterBoolAttributes()
                                        .withStringFromValueFunction ([desc] (bool value, int)
                                        {
                                            return desc->format (value ? 1.0f : 0.0f);
                                        });

            group->addChild (std::make_unique<juce::AudioParameterBool> (
                pid,
                d.displayName,
                d.normalisedDefault() >= 0.5f,
                attributes));
        }
        else
        {
            const auto attributes = juce::AudioParameterFloatAttributes()
                                        .withStringFromValueFunction ([desc] (float value, int)
                                        {
                                            return desc->format (value);
                                        });

            group->addChild (std::make_unique<juce::AudioParameterFloat> (
                pid,
                d.displayName,
                juce::NormalisableRange<float> (0.0f, 1.0f),
                d.normalisedDefault(),
                attributes));
        }
    }

    if (group != nullptr)
        layout.add (std::move (group));

    return layout;
}

const juce::String PluginProcessor::getName() const
{
    return Version::productName;
}

void PluginProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    currentBlockSize  = samplesPerBlock;

    // Bezugsrate der Tempo-Drosselung (B-83b): hoechstens 4 Uebernahmen/Sekunde.
    preparedSampleRateForTempo = (sampleRate > 0.0) ? sampleRate : 48000.0;

    renderer.prepare (sampleRate, samplesPerBlock);
    fxChain.prepare (sampleRate, samplesPerBlock);
    MidiModes::allNotesOff (midiState);   // N2: keine haengende Note aus dem Vorlauf

    // Arbeitskopie fuer den externen Detektor (B-146). Wird im Audio-Thread
    // nur beschrieben, nie vergroessert.
    sidechainInput.setSize (FxChainProcessor::kMaxChannels, juce::jmax (1, samplesPerBlock),
                            false, true, true);
    sidechainInput.clear();

    // Kette aus dem Zustand bauen und die Latenz an den Host melden (B-143).
    //
    // M16 (bewusst unveraendert): Der Kettenbau allokiert, und `setLatencySamples()`
    // ruft bei geaenderter Latenz `updateHostDisplay()`. Der Host liest die
    // Latenz direkt nach `prepareToPlay()`; sie jetzt nur ueber einen
    // AsyncUpdater zu setzen, wuerde ihm erst einmal 0 melden. Das exakte
    // Threading des VST3-Wrappers (JUCE 8.0.7) ist am Quelltext nicht belegt,
    // `prepareToPlay()` ist aber ausdruecklich nicht echtzeitkritisch.
    // Dateisystem-Zugriffe sind dagegen entfernt (Content-Root im Konstruktor).
    rebuildEngineChain();

    log::d ("prepareToPlay: " + juce::String (sampleRate) + " Hz, "
            + juce::String (samplesPerBlock) + " Samples");
}

void PluginProcessor::releaseResources()
{
    renderer.reset();
    fxChain.reset();
    MidiModes::allNotesOff (midiState);   // N2
}

bool PluginProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();

    if (! (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono()))
        return false;

    if (layouts.outputBuses.size() != 1)
        return false;

    // Der Sidechain-Eingang (B-146) ist optional: aus, mono oder stereo.
    for (int i = 0; i < layouts.inputBuses.size(); ++i)
    {
        const auto& bus = layouts.inputBuses.getReference (i);

        if (! (bus.isDisabled() || bus == juce::AudioChannelSet::mono()
               || bus == juce::AudioChannelSet::stereo()))
            return false;
    }

    return true;
}

int PluginProcessor::getSidechainChannels() const noexcept
{
    const auto index = sidechainBusIndex.load();

    if (index < 0)
        return 0;

    if (auto* bus = getBus (true, index); bus != nullptr && bus->isEnabled())
        return bus->getNumberOfChannels();

    return 0;
}

bool PluginProcessor::exportKickToFile (const juce::File& file, juce::String& error)
{
    const double rate = juce::jmax (8000.0, getSampleRate() > 0.0 ? getSampleRate() : 48000.0);

    OfflineRenderResult rendered;
    {
        ScopedAudioSuspend suspend (*this);
        rendered = OfflineRenderer::render (renderer, fxChain, rate, 512, 0.0);
    }

    if (! rendered.ok)
    {
        error = rendered.error.isNotEmpty() ? rendered.error
                                            : juce::String ("Render fehlgeschlagen.");
        return false;
    }

    updateModuleRenderLength();
    return WavWriter::write (file, rendered.buffer, rate, 24, error);
}

void PluginProcessor::commitExtraState (const KickState& state)
{
    extraState = state.toValueTree();
    bumpStateVersion();
}

void PluginProcessor::beginStateEdit (const juce::String& name)
{
    undoHistory.beginEdit (name, captureState());
}

void PluginProcessor::endStateEdit()
{
    undoHistory.endEdit();
}

bool PluginProcessor::canUndo() const { return undoHistory.canUndo(); }
bool PluginProcessor::canRedo() const { return undoHistory.canRedo(); }

juce::String PluginProcessor::undoName() const { return undoHistory.undoName(); }
juce::String PluginProcessor::redoName() const { return undoHistory.redoName(); }

bool PluginProcessor::undo()
{
    // `undo()` braucht den AKTUELLEN Zustand, um ihn fuer Redo zu sichern.
    KickState current = captureState();

    if (! undoHistory.undo (current))
        return false;

    applyState (current);
    return true;
}

bool PluginProcessor::redo()
{
    KickState current = captureState();

    if (! undoHistory.redo (current))
        return false;

    applyState (current);
    return true;
}

double PluginProcessor::getTailLengthSeconds() const
{
    // B-150: Kick-Laenge plus der Nachhall der FX-Kette. Der Host nutzt den
    // Wert, um die Spur nach dem letzten Event nicht abzuschneiden. Die Kette
    // ist seriell, deshalb addieren sich die Modul-Tails.
    const double total = renderer.kickLengthSeconds() + fxChain.tailSeconds();

    return juce::jlimit (0.05, 60.0, total);
}

void PluginProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    // KEY TRACK: Lebensdauer-Takt der Plaene. Nur `processBlock()` zaehlt (nicht der
    // Offline-Renderer, der den Renderer unter Suspend vom Message-Thread aus treibt).
    struct BlockScope
    {
        explicit BlockScope (KeyPlanHandoff& h) noexcept : handoff (h) { handoff.enterBlock(); }
        ~BlockScope() { handoff.leaveBlock(); }
        KeyPlanHandoff& handoff;
    } blockScope (renderer.keyTrackHandoff());

    // Slot-Automation (billige Parameter): am Blockanfang uebernehmen, sperrfrei.
    audioBlockCounter.fetch_add (1, std::memory_order_relaxed);
    drainCheapSlotSettings();

    // Nur den Ausgangsbus beschreiben. Mit aktivem Sidechain traegt `buffer`
    // vorne die Eingangs- und danach die Ausgangskanaele; ein `clear()` auf dem
    // ganzen Buffer wuerde den Detektor loeschen (B-146).
    auto outBuffer = getBusBuffer (buffer, false, 0);

    if (outBuffer.getNumChannels() == 0 || outBuffer.getNumSamples() == 0)
        outBuffer = buffer;

    const auto numSamples = outBuffer.getNumSamples();

    // Detektor-Quelle bestimmen: Aux-Bus (Index 1) vor Haupt-Eingang (Index 0).
    // Der Haupt-Eingang teilt sich die Kanaele mit dem Ausgang (In-Place-
    // Verarbeitung); deshalb wird er **vor** dem Leeren kopiert.
    int busIndex = -1;

    for (int i = getBusCount (true) - 1; i >= 0; --i)
    {
        auto* bus = getBus (true, i);

        if (bus == nullptr || ! bus->isEnabled() || bus->getNumberOfChannels() <= 0)
            continue;

        // H15: Ist der Haupt-Eingang aus, liegt der Aux-Bus auf denselben
        // Kanaelen wie der Ausgang. Das ist unkritisch, weil der Detektor
        // unten vor `outBuffer.clear()` kopiert wird.
        busIndex = i;
        break;
    }

    const juce::AudioBuffer<float>* sidechain = nullptr;

    const bool canCopySidechain = busIndex >= 0
                                  && sidechainInput.getNumSamples() >= numSamples
                                  && sidechainInput.getNumChannels() > 0;

    if (canCopySidechain)
    {
        auto scBuffer = getBusBuffer (buffer, true, busIndex);

        if (scBuffer.getNumChannels() > 0 && scBuffer.getNumSamples() >= numSamples)
        {
            const auto channels = juce::jmin (sidechainInput.getNumChannels(),
                                             scBuffer.getNumChannels());

            for (int ch = 0; ch < channels; ++ch)
                sidechainInput.copyFrom (ch, 0, scBuffer, ch, 0, numSamples);

            for (int ch = channels; ch < sidechainInput.getNumChannels(); ++ch)
                sidechainInput.copyFrom (ch, 0, scBuffer, 0, 0, numSamples);

            sidechain = &sidechainInput;
        }
    }

    sidechainBusIndex.store (sidechain != nullptr ? busIndex : -1, std::memory_order_relaxed);
    sidechainActive.store (sidechain != nullptr, std::memory_order_relaxed);

    outBuffer.clear();

    if (auto* masterParam = apvts.getRawParameterValue ("master_vol"))
        masterGain.store (masterParam->load (std::memory_order_relaxed),
                          std::memory_order_relaxed);

    // --- FOLLOW DAW (B-83b) ------------------------------------------------
    // Tempo aus dem Host-Playhead. Nur wenn der Zustand FOLLOW DAW verlangt;
    // Uebernahmen sind auf vier pro Sekunde gedrosselt (kein Allokieren).
    if (hostFollowEnabled.load (std::memory_order_relaxed))
    {
        if (auto* ph = getPlayHead())
        {
            if (auto pos = ph->getPosition())
            {
                if (auto bpmOpt = pos->getBpm())
                {
                    const double bpm = *bpmOpt;

                    if (bpm > 0.0)
                    {
                        lastHostBpm.store (bpm, std::memory_order_relaxed);

                        const juce::int64 blockStart = totalSamplesProcessed.load (std::memory_order_relaxed);

                        if (blockStart - lastHostBpmSampleTime
                                >= (juce::int64) (preparedSampleRateForTempo / 4.0))
                        {
                            lastHostBpmSampleTime = blockStart;
                            applyEffectiveBpm (bpm);
                            hostBpmApplyCounter.fetch_add (1, std::memory_order_relaxed);
                        }
                    }
                }
            }
        }
    }

    // 1) Kick rendern (additiv) und MIDI sample-genau einhaengen (M14).
    //
    // Jede Note-On startet den Kick neu - an ihrem Sample-Offset im Block, nicht
    // erst im Folgeblock: bis zum Event wird der laufende Kick weitergerendert,
    // dann `noteOn()`, danach der Rest. Ereignisse sind nach Zeit sortiert.
    {
        int renderedUpTo = 0;

        // N2: MIDI-Modus (B-123) einmal je Block lesen (atomar, ohne Allokation).
        float modeNormalised = 0.0f;

        if (auto* modeParam = apvts.getRawParameterValue ("midi_mode"))
            modeNormalised = modeParam->load (std::memory_order_relaxed);

        const auto midiMode = MidiModes::fromNormalised (modeNormalised);

        const auto renderUpTo = [this, &outBuffer, &renderedUpTo, numSamples] (int position)
        {
            const auto target = juce::jlimit (0, numSamples, position);

            if (target > renderedUpTo)
            {
                renderer.renderNextBlock (outBuffer, renderedUpTo, target - renderedUpTo);
                renderedUpTo = target;
            }
        };

        for (const auto meta : midi)
        {
            const auto message = meta.getMessage();

            if (message.isNoteOn())
            {
                const int note = message.getNoteNumber();

                // N2: Der Modus entscheidet, ob diese Note den Kick ausloest
                // (SINGLE: nur die erste, bis alle losgelassen sind). Der
                // Halte-Zustand wird immer mitgefuehrt.
                const bool fires = MidiModes::shouldTrigger (midiMode, note, midiState);

                MidiModes::onNoteOn (midiMode, note, (int) message.getVelocity(), midiState);
                lastNote.store (note);

                if (fires)
                {
                    renderUpTo (meta.samplePosition);

                    // N2 (KEY TRACK, Phase 2): die Stimmen uebernehmen den zur
                    // Note passenden Eintrag ihres Plans (nur Zeigerwahl, kein
                    // Rendering). Die Note geht per Atomic an den Message-Thread,
                    // aber nur, wenn ueberhaupt ein Slot KEY-TRACK-gefuehrt ist.
                    renderer.noteOn (note);

                    if (keyTrackMask.load (std::memory_order_relaxed) != 0)
                        keyNoteMailbox.publish (note);
                }
            }
            else if (message.isNoteOff())
            {
                MidiModes::onNoteOff (midiMode, message.getNoteNumber(), midiState);
            }
            else if (message.isAllNotesOff() || message.isAllSoundOff())
            {
                renderUpTo (meta.samplePosition);
                lastNote.store (-1);
                MidiModes::allNotesOff (midiState);
                renderer.allNotesOff();
            }
        }

        renderUpTo (numSamples);

        // Das Instrument erzeugt kein MIDI; verarbeitete Ereignisse nicht
        // weiterreichen.
        midi.clear();
    }

    // 2) FX-Kette (in-place, Module in Reihenfolge, optional mit Sidechain).
    if (fxChain.numModules() > 0)
        fxChain.process (outBuffer, sidechain);

    // 3) Master-Fader.
    const auto gain = juce::jlimit (0.0f, 2.0f, masterGain.load (std::memory_order_relaxed));

    if (! juce::approximatelyEqual (gain, 1.0f))
        outBuffer.applyGain (0, numSamples, gain);

    // Sample-Zaehler fuer die Tempo-Drosselung (B-83b), audio-thread-lokal.
    totalSamplesProcessed.fetch_add ((juce::int64) buffer.getNumSamples(),
                                     std::memory_order_relaxed);
}

void PluginProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    // M13: Der Standard (`AudioProcessor::processBypassed`) loest bei gemeldeter
    // Latenz > 0 ein `jassert` aus und leert nur die Kanaele hinter dem
    // Haupt-Eingang. Das Plug-in ist ein Instrument: bypassed ist der Ausgang
    // stumm (der Kick wird nicht gespielt, die Kette nicht gerechnet). Es gibt
    // kein Nutzsignal, das gegenueber der gemeldeten Latenz versetzt werden
    // koennte; ein Eingangssignal wird bewusst nicht durchgereicht.
    //
    // Nur den Ausgangsbus leeren: der Sidechain-Eingang teilt sich den Buffer.
    auto outBuffer = getBusBuffer (buffer, false, 0);

    if (outBuffer.getNumChannels() == 0 || outBuffer.getNumSamples() == 0)
        buffer.clear();
    else
        outBuffer.clear();

    midi.clear();

    // Ein laufender Kick wird beendet, damit er beim Wiedereinschalten nicht
    // mitten im Verlauf weiterklingt.
    renderer.allNotesOff();
    MidiModes::allNotesOff (midiState);   // N2
    sidechainActive.store (false, std::memory_order_relaxed);

    totalSamplesProcessed.fetch_add ((juce::int64) buffer.getNumSamples(),
                                     std::memory_order_relaxed);
}

void PluginProcessor::triggerKick()
{
    // K1a: `noteOn()` schreibt in die Voice-Strukturen des Audio-Threads.
    ScopedAudioSuspend suspend (*this);

    renderer.noteOn();
}

void PluginProcessor::updateModuleRenderLength()
{
    const auto seconds = renderer.kickLengthSeconds();

    for (int slot = 0; slot < fxChain.numModules(); ++slot)
    {
        if (auto* shaper = dynamic_cast<KickShaperModule*> (fxChain.moduleAt (slot)))
            shaper->setRenderLength (seconds);
    }
}

// ---------------------------------------------------------------------------
// KICK-Seite: Slots (B-154)
// ---------------------------------------------------------------------------
bool PluginProcessor::setSlotSample (int slot, const juce::File& file, juce::String& error)
{
    if (! juce::isPositiveAndBelow (slot, KickState::kNumSlots))
    {
        error = "Slot " + juce::String (slot) + " liegt ausserhalb von 1..12.";
        return false;
    }

    if (! file.existsAsFile())
    {
        error = "Datei nicht gefunden: " + file.getFileName();
        return false;
    }

    if (! contentRoot.isDirectory())
        contentRoot = defaultContentRoot();

    // K1a: Puffer tauschen, waehrend die Voice sie lesen kann.
    ScopedAudioSuspend suspend (*this);

    // Ein offener Automations-Eintrag gehoert noch zum alten Sample (Trim-Ende = alte Laenge):
    // erst uebernehmen, dann laedt das neue Sample seine eigenen Einstellungen.
    cheapAutomationDirty.fetch_and (~((std::uint32_t) 1 << slot), std::memory_order_acq_rel);
    drainCheapSlotSettings();

    SampleRef ref;
    ref.fileName = file.getFileName();
    ref.absPath  = file.getFullPathName();

    // Innerhalb der Library relativ ablegen: nur so ueberlebt das Preset einen
    // Umzug der Library.
    if (contentRoot.isDirectory() && file.isAChildOf (contentRoot))
        ref.relPath = file.getRelativePathFrom (contentRoot);

    auto state = captureState();
    state.setSample (slot, ref);
    state.setSampleRoot (slot, -1);   // der alte Grundton gehoert zum alten Sample
    commitExtraState (state);

    juce::StringArray warnings;
    const auto ok = assembler.loadOneSlot (slot, state, contentRoot, renderer, warnings);

    if (! ok)
    {
        error = warnings.isEmpty() ? "Sample konnte nicht geladen werden: " + ref.fileName
                                   : warnings.joinIntoString ("; ");
        log::w ("setSlotSample(" + juce::String (slot) + "): " + error);
        republishCheapFromRenderer (slot);
        return false;
    }

    republishCheapFromRenderer (slot);   // Briefkasten auf den Stand des neuen Samples

    // N2 (KEY TRACK, Phase 1): Grundton des neuen Samples erkennen und im
    // Zustand ablegen. Die Erkennung wertet nur die ersten 0,5 s aus (Goertzel
    // auf dezimiertem Block) und laeuft hier auf dem Message-Thread. -1 heisst
    // "nichts belastbar erkannt".
    state.setSampleRoot (slot, assembler.detectSlotRoot (slot));
    commitExtraState (state);

    rebuildKeyTrackPlans (true);   // N2: neues Sample, neuer Grundton -> Plaene neu

    log::i ("Slot " + juce::String (slot) + " geladen: " + ref.fileName);
    return true;
}

void PluginProcessor::clearSlotSample (int slot)
{
    if (! juce::isPositiveAndBelow (slot, KickState::kNumSlots))
        return;

    // K1a: der Slot-Puffer wird freigegeben, waehrend die Voice ihn lesen kann.
    ScopedAudioSuspend suspend (*this);

    cheapAutomationDirty.fetch_and (~((std::uint32_t) 1 << slot), std::memory_order_acq_rel);
    drainCheapSlotSettings();

    auto state = captureState();
    state.clearSample (slot);
    commitExtraState (state);

    assembler.clearSlot (slot, renderer);
    republishCheapFromRenderer (slot);

    rebuildKeyTrackPlans (true);
}

void PluginProcessor::applySlotSettings (int slot)
{
    if (! juce::isPositiveAndBelow (slot, KickState::kNumSlots))
        return;

    // K1a: Voice-Einstellungen werden live in den Audio-Thread geschrieben.
    ScopedAudioSuspend suspend (*this);

    // Dieser Aufruf deckt eine ausstehende Automation des Slots ab (vor dem Lesen loeschen:
    // ein spaeterer Wert setzt das Bit neu).
    bumpStateVersion();
    slotAutomationDirty.fetch_and (~((std::uint32_t) 1 << slot), std::memory_order_acq_rel);
    cheapAutomationDirty.fetch_and (~((std::uint32_t) 1 << slot), std::memory_order_acq_rel);
    drainCheapSlotSettings();   // unter Suspend: nichts Aelteres darf das neue Schreiben ueberholen

    // Der Zustand traegt die Parameterwerte (APVTS ist die Wahrheit).
    const auto state = captureState();
    assembler.applySlotSettings (slot, state, renderer);
    republishCheapFromRenderer (slot);

    // N2: Das war der abschliessende Aufruf nach einem Reglerzug (oder Wechsel von
    // Stretch-Modus/Slot-Parametern): die Voice steht wieder auf der Basis (ohne
    // KEY-TRACK-Offset); die Plaene werden zum neuen Nutzer-Pitch/Stretch neu
    // gebaut und das Aufwaermen laeuft im Timer an. Rendert hier nie. Der Zustand
    // wird mitgegeben: ein Zugende liest den vollen Zustand genau einmal (M18).
    rebuildKeyTrackPlans (false, &state);
}

void PluginProcessor::applySlotSettingsLive (int slot)
{
    if (! juce::isPositiveAndBelow (slot, KickState::kNumSlots))
        return;

    // Nur die Parameter dieses Slots und der Dehnungsmodus: kein Parsen von
    // `extraState` (Slots, FX-Kette) und kein Spiegeln der FX-Module.
    KickState light;
    const auto prefix = "l" + juce::String (slot) + "_";

    for (const auto& d : ParameterRegistry::get().all())
        if (d.id.startsWith (prefix))
            if (auto* p = apvts.getRawParameterValue (d.id))
                light.setParam (d.id, p->load());

    light.stretchMode() = (StretchMode) (int) extraState.getProperty ("stretchMode", 0);

    // Die UI fuehrt diesen Slot gerade: kein zusaetzlicher Automations-Durchlauf.
    bumpStateVersion();
    slotAutomationDirty.fetch_and (~((std::uint32_t) 1 << slot), std::memory_order_acq_rel);
    cheapAutomationDirty.fetch_and (~((std::uint32_t) 1 << slot), std::memory_order_acq_rel);

    ScopedAudioSuspend suspend (*this);
    drainCheapSlotSettings();
    assembler.applySlotSettings (slot, light, renderer, false);
    republishCheapFromRenderer (slot);
}

void PluginProcessor::applyAllSlotSettings()
{
    ScopedAudioSuspend suspend (*this);

    bumpStateVersion();
    slotAutomationDirty.store (0, std::memory_order_release);
    cheapAutomationDirty.store (0, std::memory_order_release);
    drainCheapSlotSettings();

    const auto state = captureState();

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
    {
        assembler.applySlotSettings (slot, state, renderer);
        republishCheapFromRenderer (slot);
    }

    rebuildKeyTrackPlans (false, &state);
}

bool PluginProcessor::isSlotFilled (int slot) const
{
    return renderer.isSlotFilled (slot);
}

const KickAssembler::SampleEnvelope& PluginProcessor::getSlotEnvelope (int slot) const
{
    return assembler.envelope (slot);
}

void PluginProcessor::setSlotRole (int slot, Role role)
{
    if (! juce::isPositiveAndBelow (slot, KickState::kNumSlots))
        return;

    auto state = captureState();
    state.setRole (slot, role);
    commitExtraState (state);

    rebuildKeyTrackPlans (false);   // die Rolle bestimmt den Oktav-Angleich des Offsets
}

void PluginProcessor::setSlotLocked (int slot, bool shouldBeLocked)
{
    if (! juce::isPositiveAndBelow (slot, KickState::kNumSlots))
        return;

    auto state = captureState();
    state.setLocked (slot, shouldBeLocked);
    commitExtraState (state);
}

void PluginProcessor::setSlotKeyTracked (int slot, bool shouldTrack)
{
    if (! juce::isPositiveAndBelow (slot, KickState::kNumSlots))
        return;

    auto state = captureState();
    state.setKeyTracked (slot, shouldTrack);
    commitExtraState (state);

    rebuildKeyTrackPlans (false);
}

KeyStateHolder PluginProcessor::getKeyState() const
{
    return KeyStateHolder::fromState (captureState());
}

void PluginProcessor::setKeyMode (KeyChipMode mode)
{
    auto state = captureState();
    state.setKeyMode ((int) mode);
    commitExtraState (state);

    rebuildKeyTrackPlans (false);
}

void PluginProcessor::setKeyFixedRoot (int rootNote)
{
    auto state = captureState();
    state.setKeyFixedRoot (rootNote);
    commitExtraState (state);

    rebuildKeyTrackPlans (false);
}

int PluginProcessor::getSlotRoot (int slot) const
{
    return captureState().getSampleRoot (slot);
}

// ---------------------------------------------------------------------------
// KEY TRACK, Phase 2 (N2): Plaene, Aufwaermen, Timer
// ---------------------------------------------------------------------------
namespace
{
    /** Gleiche Regel wie `KickAssembler::updatePreRender()`: nur dann ist ein WSOLA-Rendering noetig. */
    bool needsPreRender (double effectivePitch, double stretch) noexcept
    {
        return std::abs (effectivePitch) > 1.0e-6 || std::abs (stretch - 1.0) > 1.0e-6;
    }

    /**
     * Die Offsets, die das Aufwaermen abdeckt: ein Offset je Tonklasse (die
     * zwoelf Noten der Oktave 4, dort greift kein Oktav-Angleich), die zuletzt
     * gespielte Note zuerst. Das sind alle zwoelf moeglichen Transpositionen
     * (-5..+6 Halbtoene); Noten in Extremlagen koennen durch den Oktav-Angleich
     * weitere Offsets (+-12) ergeben, die erst beim ersten Anschlag nachgerendert werden.
     */
    std::vector<int> warmupOffsets (int root, Role role, int lastNote)
    {
        std::vector<int> offsets;

        const auto add = [&offsets] (int offset)
        {
            if (std::find (offsets.begin(), offsets.end(), offset) == offsets.end())
                offsets.push_back (offset);
        };

        if (lastNote >= 0)
            add (KeyTracker::transpositionForPart (root, lastNote, role));

        for (int pitchClass = 0; pitchClass < 12; ++pitchClass)
            add (KeyTracker::transpositionForPart (root, 60 + pitchClass, role));

        return offsets;
    }
} // namespace

const SlotKeyPlan* PluginProcessor::getKeyTrackPlan (int slot) const noexcept
{
    if (! juce::isPositiveAndBelow (slot, KickState::kNumSlots))
        return nullptr;

    return renderer.keyTrackHandoff().current (slot);
}

int PluginProcessor::keyTrackWarmupPending() const noexcept
{
    int pending = 0;

    for (const auto& ks : keySlots)
        pending += (int) ks.warmQueue.size();

    return pending;
}

void PluginProcessor::publishKeyTrackPlan (int slot)
{
    const auto& ks = keySlots[(size_t) slot];

    auto plan = std::make_unique<SlotKeyPlan>();
    plan->root    = ks.root;
    plan->role    = ks.role;
    plan->repitch = ks.repitch;
    plan->rawFallback = ! ks.repitch && std::abs (ks.stretch - 1.0) <= 1.0e-6;
    plan->entries = ks.entries;

    renderer.keyTrackHandoff().publish (slot, std::move (plan));
}

bool PluginProcessor::isKeyTrackThread() noexcept
{
    const auto* manager = juce::MessageManager::getInstanceWithoutCreating();
    return manager == nullptr || manager->isThisTheMessageThread();
}

void PluginProcessor::ensureKeyTrackTimer()
{
    if (! isTimerRunning())
        if (auto* manager = juce::MessageManager::getInstanceWithoutCreating())
            if (manager->isThisTheMessageThread())
                startTimerHz (30);
}

void PluginProcessor::rebuildKeyTrackPlans (bool forceAll, const KickState* knownState)
{
    // Plaene, Warteschlangen und der Vorab-Cache gehoeren dem Message-Thread. Ein
    // anderer Aufrufer (Host-Worker via setStateInformation) merkt nur vor; der
    // Timer baut dann komplett neu.
    if (! isKeyTrackThread())
    {
        keyTrackDirty.store (true, std::memory_order_release);
        return;
    }

    // Hat der Aufrufer den Zustand schon gelesen, nicht noch einmal parsen.
    std::optional<KickState> captured;

    if (knownState == nullptr)
        captured = captureState();

    const KickState& state = knownState != nullptr ? *knownState : *captured;
    auto& handoff = renderer.keyTrackHandoff();

    std::uint32_t mask = 0;
    int keepPitchSlots = 0;
    std::vector<int> toRestore;

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
    {
        auto& ks = keySlots[(size_t) slot];

        const int root = KeyTracker::effectiveSlotRoot (state, slot);
        const bool active = state.isKeyTracked (slot) && renderer.isSlotFilled (slot) && root >= 0;

        if (! active)
        {
            if (ks.active)
            {
                handoff.publish (slot, nullptr);
                toRestore.push_back (slot);   // Voice zurueck auf die Basis (ohne Offset)
            }

            ks = KeyTrackSlot {};
            continue;
        }

        mask |= (std::uint32_t) 1 << slot;

        const auto voice = KickAssembler::voiceSettingsForSlot (state, slot, assembler.slotLengthSeconds (slot));
        const bool repitch = voice.mode == StretchMode::repitch;
        const auto sampleId = assembler.slotSampleId (slot);

        if (! repitch)
            ++keepPitchSlots;

        const bool unchanged = ks.active
                               && ks.root == root
                               && ks.role == state.getRole (slot)
                               && ks.repitch == repitch
                               && ks.userPitch == voice.pitchSemitones
                               && ks.stretch == voice.stretchFactor
                               && ks.sampleId == sampleId;

        if (unchanged && ! forceAll)
            continue;

        ks.active    = true;
        ks.root      = root;
        ks.role      = state.getRole (slot);
        ks.repitch   = repitch;
        ks.userPitch = voice.pitchSemitones;
        ks.stretch   = voice.stretchFactor;
        ks.sampleId  = sampleId;
        ks.entries.clear();
        ks.warmQueue.clear();

        // KEEP PITCH: Eintraege, die schon im Cache liegen, sofort uebernehmen
        // (kein Rendern); den Rest legt der Timer nach und nach an.
        if (! repitch)
        {
            for (const int offset : warmupOffsets (root, ks.role, lastNote.load()))
            {
                const double effective = juce::jlimit (-24.0, 24.0, ks.userPitch + (double) offset);

                KeyPlanEntry entry;
                entry.offset         = offset;
                entry.effectivePitch = effective;

                if (! needsPreRender (effective, ks.stretch))
                {
                    ks.entries.push_back (std::move (entry));   // Rohquelle, nichts zu rendern
                    continue;
                }

                entry.data = assembler.findPreRender (slot, effective, ks.stretch);

                if (entry.data != nullptr)
                    ks.entries.push_back (std::move (entry));
                else
                    ks.warmQueue.push_back (offset);
            }
        }

        publishKeyTrackPlan (slot);
    }

    keyTrackMask.store (mask, std::memory_order_relaxed);

    // Kapazitaet: Basisbedarf 16 + je KEEP-PITCH-Slot alle zwoelf Transpositionen.
    assembler.setPreRenderCapacity (16 + 12 * keepPitchSlots);

    ensureKeyTrackTimer();

    handoff.collect();

    for (const int slot : toRestore)
        applySlotSettings (slot);
}

bool PluginProcessor::renderKeyTrackEntry (int slot, int offset)
{
    auto& ks = keySlots[(size_t) slot];

    if (! ks.active || ks.repitch)
        return false;

    for (const auto& existing : ks.entries)
        if (existing.offset == offset)
            return false;

    KeyPlanEntry entry;
    entry.offset         = offset;
    entry.effectivePitch = juce::jlimit (-24.0, 24.0, ks.userPitch + (double) offset);

    if (needsPreRender (entry.effectivePitch, ks.stretch))
    {
        entry.data = assembler.findPreRender (slot, entry.effectivePitch, ks.stretch);

        if (entry.data == nullptr)
            entry.data = assembler.renderPreRender (slot, entry.effectivePitch, ks.stretch);   // WSOLA, teuer

        if (entry.data != nullptr && entry.data->buffer.getNumSamples() <= 0)
            entry.data = nullptr;
    }

    ks.entries.push_back (std::move (entry));
    return true;
}

bool PluginProcessor::fillKeyTrackMissesForNote (int note)
{
    bool added = false;

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
    {
        auto& ks = keySlots[(size_t) slot];

        if (! ks.active || ks.repitch)
            continue;

        const int offset = KeyTracker::transpositionForPart (ks.root, note, ks.role);

        ks.warmQueue.erase (std::remove (ks.warmQueue.begin(), ks.warmQueue.end(), offset),
                            ks.warmQueue.end());

        if (renderKeyTrackEntry (slot, offset))
        {
            publishKeyTrackPlan (slot);
            return true;   // ein Rendering je Tick; der Rest folgt im naechsten Tick
        }
    }

    return added;
}

bool PluginProcessor::warmKeyTrackOne()
{
    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
    {
        auto& ks = keySlots[(size_t) slot];

        while (! ks.warmQueue.empty())
        {
            const int offset = ks.warmQueue.front();
            ks.warmQueue.erase (ks.warmQueue.begin());

            if (renderKeyTrackEntry (slot, offset))
            {
                publishKeyTrackPlan (slot);
                return true;   // ein Rendering je Tick: kein UI-Haenger
            }
        }
    }

    return false;
}

void PluginProcessor::keyTrackTick()
{
    // Ein Rendering darf nie aus dem Timer herausfliegen (WSOLA/Allokation): loggen, weiter.
    try
    {
        if (keyTrackDirty.exchange (false, std::memory_order_acq_rel))
            rebuildKeyTrackPlans (true);

        consumeSlotAutomation();

        renderer.keyTrackHandoff().collect();

        if (keyTrackMask.load (std::memory_order_relaxed) == 0)
            return;

        int note = -1;

        if (keyNoteMailbox.poll (note, keyNoteSeen))
            keyPendingNote = note;

        // Hoechstens EIN Rendering je Tick; Noten-Fehlgriffe gehen dem Aufwaermen vor.
        bool worked = false;

        if (keyPendingNote >= 0)
        {
            worked = fillKeyTrackMissesForNote (keyPendingNote);

            if (! worked)
                keyPendingNote = -1;   // alles da (oder nichts mehr zu tun)
        }

        if (! worked)
            warmKeyTrackOne();
    }
    catch (const std::exception& e)
    {
        log::w (juce::String ("keyTrackTick: ") + e.what());
    }
    catch (...)
    {
        log::w ("keyTrackTick: unbekannte Ausnahme");
    }
}

void PluginProcessor::publishCheapSlotSettings (int slot)
{
    jassert (isKeyTrackThread());   // Briefkasten: einziger Schreiber ist der Message-Thread

    // Nur die Parameter dieses Slots lesen (wie `applySlotSettingsLive`), kein captureState.
    bumpStateVersion();
    KickState light;
    const auto prefix = "l" + juce::String (slot) + "_";

    for (const auto& d : ParameterRegistry::get().all())
        if (d.id.startsWith (prefix))
            if (auto* p = apvts.getRawParameterValue (d.id))
                light.setParam (d.id, p->load());

    VoiceSettings effective;

    if (! assembler.effectiveSettingsForSlot (slot, light, effective))
        return;

    CheapSlotFields f;
    f.positionSeconds  = effective.positionSeconds;
    f.trimStartSeconds = effective.trimStartSeconds;
    f.trimEndSeconds   = effective.trimEndSeconds;
    f.fadeIn           = effective.fadeIn;
    f.fadeOut          = effective.fadeOut;
    f.gainLinear       = effective.gainLinear;
    f.mute             = effective.mute;
    f.solo             = effective.solo;

    cheapMailboxes[(size_t) slot].publish (f);
    cheapPending.fetch_or ((std::uint32_t) 1 << slot, std::memory_order_release);
}

void PluginProcessor::republishCheapFromRenderer (int slot)
{
    if (! juce::isPositiveAndBelow (slot, KickState::kNumSlots))
        return;

    // Jeder Pfad, der Slot-Einstellungen in die Voice schreibt (Sample laden/leeren,
    // applySlotSettings*, Recall), meldet hier den neuen Stand der Anzeige.
    bumpStateVersion();

    const auto& v = renderer.slotSettings (slot);

    CheapSlotFields f;
    f.positionSeconds  = v.positionSeconds;
    f.trimStartSeconds = v.trimStartSeconds;
    f.trimEndSeconds   = v.trimEndSeconds;
    f.fadeIn           = v.fadeIn;
    f.fadeOut          = v.fadeOut;
    f.gainLinear       = v.gainLinear;
    f.mute             = v.mute;
    f.solo             = v.solo;

    // Nichts mehr ausstehend: wer direkt geschrieben hat, hat den neuesten Stand schon im Renderer.
    // Das Ablegen haelt den Briefkasten nur konsistent (kein veralteter Eintrag spaeter).
    cheapMailboxes[(size_t) slot].publish (f);
    cheapPending.fetch_or ((std::uint32_t) 1 << slot, std::memory_order_release);
}

void PluginProcessor::drainCheapSlotSettings() noexcept
{
    auto mask = cheapPending.exchange (0, std::memory_order_acq_rel);

    for (int slot = 0; mask != 0 && slot < KickState::kNumSlots; ++slot, mask >>= 1)
    {
        if ((mask & 1u) == 0)
            continue;

        CheapSlotFields f;

        if (! cheapMailboxes[(size_t) slot].fetch (f))
            continue;

        auto settings = renderer.slotSettings (slot);
        settings.positionSeconds  = f.positionSeconds;
        settings.trimStartSeconds = f.trimStartSeconds;
        settings.trimEndSeconds   = f.trimEndSeconds;
        settings.fadeIn           = f.fadeIn;
        settings.fadeOut          = f.fadeOut;
        settings.gainLinear       = f.gainLinear;
        settings.mute             = f.mute;
        settings.solo             = f.solo;
        renderer.setSlotSettings (slot, settings);
    }
}

void PluginProcessor::consumeSlotAutomation()
{
    // Billige Parameter: ohne Entprellen, jeder Tick. Kein captureState, kein Rendering,
    // kein Suspend im Normalbetrieb (der Audio-Thread uebernimmt am Blockanfang).
    {
        auto cheap = cheapAutomationDirty.exchange (0, std::memory_order_acq_rel);

        for (int slot = 0; cheap != 0 && slot < KickState::kNumSlots; ++slot, cheap >>= 1)
            if ((cheap & 1u) != 0)
                publishCheapSlotSettings (slot);

        // Steht das Audio (keine Bloecke seit dem letzten Tick), selbst uebernehmen: kein Gap moeglich.
        const auto blocks = audioBlockCounter.load (std::memory_order_relaxed);
        const bool audioIdle = (blocks == lastSeenAudioBlocks);
        lastSeenAudioBlocks = blocks;

        if (audioIdle && cheapPending.load (std::memory_order_acquire) != 0)
        {
            ScopedAudioSuspend suspend (*this);
            drainCheapSlotSettings();
        }
    }

    // ~150 ms (5 Ticks bei 30 Hz) ohne neuen Wert -> anwenden; spaetestens nach ~500 ms
    // auch mitten in einer laufenden Fahrt, damit lange Automationsspuren nachgefuehrt werden.
    constexpr int kStableTicks = 5;
    constexpr int kMaxTicks    = 15;

    const auto dirty = slotAutomationDirty.load (std::memory_order_acquire);

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
    {
        auto& st = slotAutomationState[(size_t) slot];

        if ((dirty & ((std::uint32_t) 1 << slot)) == 0)
        {
            st = SlotAutomationDebounce {};
            continue;
        }

        const auto seq = slotAutomationSeq[(size_t) slot].load (std::memory_order_relaxed);

        if (! st.pending)
        {
            st = SlotAutomationDebounce {};
            st.pending = true;
            st.seenSeq = seq;
        }
        else if (seq != st.seenSeq)
        {
            st.seenSeq = seq;
            st.stable  = 0;
            ++st.waited;
        }
        else
        {
            ++st.stable;
            ++st.waited;
        }

        if (st.stable >= kStableTicks || st.waited >= kMaxTicks)
        {
            st = SlotAutomationDebounce {};
            applySlotSettings (slot);   // loescht das Bit; baut den KEY-TRACK-Plan neu
        }
    }
}

void PluginProcessor::flushKeyTrackWarmup()
{
    for (int guard = 0; guard < 4096 && keyTrackWarmupPending() > 0; ++guard)
        keyTrackTick();

    renderer.keyTrackHandoff().collect();
}

int PluginProcessor::getNumFilledSlots() const
{
    auto count = 0;

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
        if (renderer.isSlotFilled (slot))
            ++count;

    return count;
}

double PluginProcessor::getBpm() const
{
    juce::String error;

    if (auto stored = KickState::fromValueTree (extraState, error))
    {
        // FOLLOW DAW mit bekanntem Host-Tempo: das Host-BPM ist wirksam (B-83b).
        if (stored->bpmMode() == BpmMode::syncBpm)
        {
            const auto host = lastHostBpm.load (std::memory_order_relaxed);

            if (host > 0.0)
                return host;
        }

        return stored->getBpm();
    }

    return 150.0;
}

double PluginProcessor::hostBpm() const noexcept
{
    return lastHostBpm.load (std::memory_order_relaxed);
}

bool PluginProcessor::isFollowingHost() const noexcept
{
    return hostFollowEnabled.load (std::memory_order_relaxed);
}

int PluginProcessor::hostBpmApplyCount() const noexcept
{
    return hostBpmApplyCounter.load (std::memory_order_relaxed);
}

void PluginProcessor::applyEffectiveBpm (double bpm)
{
    // Klemmen wie `setBpm()`, aber ohne den Zustand anzufassen: das wirksame
    // Tempo ist eine Laufzeitgroesse, kein Presetwert (B-83b).
    const auto tempo = juce::jlimit (KickRenderer::kMinBpm, KickRenderer::kMaxBpm, bpm);

    auto settings = renderer.renderSettings();
    settings.bpm = tempo;
    renderer.setRenderSettings (settings);

    // Die Kick-Laenge haengt am Tempo (B-147). Iteriert nur ueber die Module.
    updateModuleRenderLength();
}

void PluginProcessor::setBpm (double bpm)
{
    auto state = captureState();
    state.setBpm (juce::jlimit (KickRenderer::kMinBpm, KickRenderer::kMaxBpm, bpm));
    commitExtraState (state);

    auto settings = renderer.renderSettings();
    settings.bpm = state.getBpm();
    renderer.setRenderSettings (settings);

    // Die Kick-Laenge haengt am Tempo (B-147).
    updateModuleRenderLength();
}

namespace
{
    /** Demo-Kettenplatz: gemeinsame Fabrik (N22), `data` als leerer Baum zum Befuellen. */
    FxModuleState makeDemoModule (const juce::String& type)
    {
        return makeDefaultSlot (type, true);
    }

    /** Setzt ein Attribut in Anzeige-Einheiten (wie im Referenz-XML). */
    void setDemoAttribute (FxModuleState& state, const juce::String& id, double value)
    {
        if (! state.data.isValid())
            state.data = juce::ValueTree (juce::Identifier ("Module"));

        state.data.setProperty (juce::Identifier (id), juce::var (value), nullptr);
    }
} // namespace

void PluginProcessor::loadFxDemoChain()
{
    // K1b: `setFxChain()` baut die Module neu; nicht parallel zum Rendern.
    ScopedAudioSuspend suspend (*this);

    FxChain chain;

    // 1) Multiband: deutliche Dynamik, Linearphase aus (Latenz 0).
    auto multiband = makeDemoModule ("ott");
    setDemoAttribute (multiband, "depth",   80.0);
    setDemoAttribute (multiband, "time",    45.0);
    setDemoAttribute (multiband, "upwdStr", 60.0);
    setDemoAttribute (multiband, "dnwdStr", 100.0);
    setDemoAttribute (multiband, "thL",     -30.0);
    setDemoAttribute (multiband, "thM",     -28.0);
    setDemoAttribute (multiband, "thH",     -26.0);
    chain.modules.push_back (std::move (multiband));

    // 2) Convolver nur, wenn eine IR vorhanden ist. IRs werden nicht
    //    mitgeliefert; eine bereits gewaehlte IR der aktuellen Kette wird
    //    weiterverwendet.
    juce::String irPath;

    for (const auto& module : currentChain.modules)
    {
        if (module.type != "reverb")
            continue;

        const auto ir = module.data.getProperty (juce::Identifier ("ir"));

        if (ir.isString() && ir.toString().isNotEmpty())
        {
            irPath = ir.toString();
            break;
        }
    }

    if (irPath.isNotEmpty())
    {
        auto convolver = makeDemoModule ("reverb");
        convolver.data.setProperty (juce::Identifier ("ir"), irPath, nullptr);
        setDemoAttribute (convolver, "wet",      30.0);
        setDemoAttribute (convolver, "predelay", 20.0);
        setDemoAttribute (convolver, "stereo",   110.0);
        chain.modules.push_back (std::move (convolver));
    }

    // 3) Dynamic EQ: Low-Shelf an, eine Bell-Absenkung und eine Bell-Anhebung
    //    mit Dynamik, High-Shelf leicht an.
    auto dynamicEq = makeDemoModule ("dynEq");

    setDemoAttribute (dynamicEq, "b1_active", 1.0);
    setDemoAttribute (dynamicEq, "b1_type",   1.0);      // Low-Shelf
    setDemoAttribute (dynamicEq, "b1_freq",   60.0);
    setDemoAttribute (dynamicEq, "b1_gain",   5.0);

    setDemoAttribute (dynamicEq, "b2_active",  1.0);
    setDemoAttribute (dynamicEq, "b2_type",    0.0);     // Bell
    setDemoAttribute (dynamicEq, "b2_freq",    400.0);
    setDemoAttribute (dynamicEq, "b2_gain",    -4.0);
    setDemoAttribute (dynamicEq, "b2_dyn",     1.0);
    setDemoAttribute (dynamicEq, "b2_split",   1.0);
    setDemoAttribute (dynamicEq, "b2_thresh",  -24.0);
    setDemoAttribute (dynamicEq, "b2_ratio",   3.0);

    setDemoAttribute (dynamicEq, "b3_active", 1.0);
    setDemoAttribute (dynamicEq, "b3_type",   0.0);
    setDemoAttribute (dynamicEq, "b3_freq",   3000.0);
    setDemoAttribute (dynamicEq, "b3_gain",   4.0);
    setDemoAttribute (dynamicEq, "b3_dyn",    1.0);
    setDemoAttribute (dynamicEq, "b3_thresh", -26.0);
    setDemoAttribute (dynamicEq, "b3_ratio",  2.0);

    setDemoAttribute (dynamicEq, "b4_active", 1.0);
    setDemoAttribute (dynamicEq, "b4_type",   2.0);      // High-Shelf
    setDemoAttribute (dynamicEq, "b4_freq",   8000.0);
    setDemoAttribute (dynamicEq, "b4_gain",   3.0);

    setDemoAttribute (dynamicEq, "outGain", 0.0);
    chain.modules.push_back (std::move (dynamicEq));

    setFxChain (chain);

    // K2: die Demo-Attribute sind jetzt der Engine-Stand; die Host-Proxys
    // sollen denselben Wert zeigen, damit Automation und Preset zusammenpassen.
    syncProxiesFromChain();

    log::i ("FX-Demo-Kette: " + juce::String ((int) chain.modules.size())
            + " Module, Latenz " + juce::String (getLatencySamples()) + " Samples");
}

bool PluginProcessor::startDemoKick()
{
    if (! contentRoot.isDirectory())
        contentRoot = defaultContentRoot();

    if (! contentRoot.isDirectory())
    {
        lastLoadReport = "Keine Sample-Library gefunden.";
        log::w (lastLoadReport);
        return false;
    }

    // Erst die Referenzen in den Zustand schreiben, dann laden: so zeigen die
    // Slot-Karten der KICK-Seite denselben Kick, den der Renderer spielt (B-154).
    std::array<juce::File, 3> demoFiles;
    KickAssembler::findDemoSamples (contentRoot, demoFiles);

    // Startpegel der Demo (dB) landen in den Slot-Parametern, nicht im Renderer.
    static const float demoGainDb[] { 0.0f, -6.0f, -12.0f };

    // Rollen passend zu den Demo-Ordnern, damit die Slot-Karten sie zeigen.
    static const Role demoRoles[] { Role::punch, Role::rumble, Role::click };

    auto state = captureState();
    juce::StringArray warnings;
    auto found = 0;

    for (size_t i = 0; i < demoFiles.size(); ++i)
    {
        if (! demoFiles[i].existsAsFile())
        {
            warnings.add ("Demo-Ordner " + juce::String ((int) i + 1) + " ist leer");
            continue;
        }

        const auto slot = (int) i;

        SampleRef ref;
        ref.fileName = demoFiles[i].getFileName();
        ref.absPath  = demoFiles[i].getFullPathName();

        if (demoFiles[i].isAChildOf (contentRoot))
            ref.relPath = demoFiles[i].getRelativePathFrom (contentRoot);

        state.setSample (slot, ref);
        state.setRole (slot, demoRoles[i]);

        if (const auto* volume = ParameterRegistry::get().find ("l" + juce::String (slot) + "_vol"))
            state.setParam (volume->id, volume->toNormalised (demoGainDb[i]));

        ++found;
    }

    if (found == 0)
    {
        lastLoadReport = "Demo-Kick: keine Samples in der Library gefunden.";
        log::w (lastLoadReport);
        return false;
    }

    // `applyState()` laedt die Sample-Referenzen selbst in den Renderer (B-154).
    // K1a/K1b: die Klammer deckt auch das abschliessende `noteOn()` mit ab.
    ScopedAudioSuspend suspend (*this);
    applyState (state);

    const auto loaded = getNumFilledSlots();

    // Ein neuer Kick bringt ein neues Tempo - die Shaper-Huellkurve laeuft
    // ueber die Kick-Laenge (B-147).
    updateModuleRenderLength();

    lastLoadReport = loaded > 0 ? ("Demo-Kick aus " + contentRoot.getFileName())
                                : "Demo-Kick konnte nicht gebaut werden.";

    if (! warnings.isEmpty())
        lastLoadReport << " | " << warnings.joinIntoString ("; ");

    log::i (lastLoadReport);

    if (loaded > 0)
        renderer.noteOn();

    return loaded > 0;
}

juce::AudioProcessorEditor* PluginProcessor::createEditor()
{
    return new PluginEditor (*this);
}

KickState PluginProcessor::captureState() const
{
    captureStateCounter.fetch_add (1);

    // Basis: der gespeicherte Nicht-Parameter-Zustand. Die Wurzel ist ein
    // `BFKAKick` (Konstruktor, `applyState()`, `setFxChain()`), damit Slots,
    // Rollen, Locks, Sample-Pfade und die FX-Kette verlustfrei zurueckkommen.
    KickState state;
    juce::String error;

    if (auto stored = KickState::fromValueTree (extraState, error))
        state = *stored;
    else
        log::w ("captureState: extraState nicht lesbar (" + error + ") - nur Parameter");

    // Parameter sind die Wahrheit im APVTS (Host-Automation, Editor).
    const auto& registry = ParameterRegistry::get();

    for (const auto& d : registry.all())
        if (auto* p = apvts.getRawParameterValue (d.id))
            state.setParam (d.id, p->load());

    // Live-Zug auf der FX-Seite: `extraState` kennt die Kette noch nicht; die
    // Wahrheit liegt in `currentChain`. Round-Trip statt Zuweisung, damit der
    // Snapshot eigene Baeume besitzt (kein Aliasing mit den Live-Werten).
    if (fxChainDirty)
        if (auto live = fxChainFromValueTree (fxChainToValueTree (currentChain)))
            state.fxChain() = std::move (*live);

    // K2: Skalare, MIX und OUT GAIN aus der Engine in den Snapshot spiegeln.
    // Die Engine ist der Klang-Stand (auch nach Host-Automation); geschrieben
    // wird nur, was wirklich abweicht, damit exakte Preset-Doubles erhalten
    // bleiben.
    auto& chain = state.fxChain();

    for (size_t slot = 0; slot < chain.modules.size(); ++slot)
    {
        auto& moduleState = chain.modules[slot];

        if (! moduleState.data.isValid())
            moduleState.data = juce::ValueTree (juce::Identifier ("Module"));

        if (const auto* module = fxChain.moduleAt ((int) slot))
        {
            const auto& descriptors = module->params();

            for (int proxy = 0; proxy < FxParamBridge::kNumProxies; ++proxy)
            {
                const auto* mapping = FxParamBridge::mapping (module->type(), proxy);

                if (mapping == nullptr)
                    continue;

                for (size_t i = 0; i < descriptors.size(); ++i)
                {
                    if (descriptors[i].id != mapping->attribute)
                        continue;

                    const juce::Identifier id (mapping->attribute);
                    const auto value = (double) module->getParam ((int) i);
                    const auto tolerance = juce::jmax (1.0e-6, std::abs (value) * 1.0e-7);

                    if (! moduleState.data.hasProperty (id)
                        || std::abs ((double) moduleState.data.getProperty (id) - value) > tolerance)
                        moduleState.data.setProperty (id, juce::var (value), nullptr);

                    break;
                }
            }
        }

        if (fxChain.isPrepared())
        {
            moduleState.mix     = fxChain.moduleMix ((int) slot);
            moduleState.outGain = fxChain.moduleOutGain ((int) slot);
        }
    }

    return state;
}

// ---------------------------------------------------------------------------
// FX-Proxy-Bridge (K2)
// ---------------------------------------------------------------------------
void PluginProcessor::parameterChanged (const juce::String& parameterID, float newValue)
{
    // Slot-Automation `l<N>_*`: nur Merker setzen (Audio-Thread-tauglich,
    // keine Allokation, keine Arbeit); der Timer entprellt und wendet an.
    if (parameterID.length() >= 5 && parameterID[0] == 'l')
    {
        int pos  = 1;
        int slot = 0;

        while (pos < parameterID.length() && parameterID[pos] >= '0' && parameterID[pos] <= '9')
        {
            slot = slot * 10 + (int) (parameterID[pos] - '0');
            ++pos;
        }

        if (pos > 1 && pos < parameterID.length() && parameterID[pos] == '_'
            && juce::isPositiveAndBelow (slot, KickState::kNumSlots))
        {
            // Die KICK-Seite zeigt Slot-Parameter: Version erhoehen (atomar, Audio-Thread-tauglich).
            bumpStateVersion();

            if (parameterID.endsWith ("_pitch") || parameterID.endsWith ("_stretch"))
            {
                slotAutomationSeq[(size_t) slot].fetch_add (1, std::memory_order_relaxed);
                slotAutomationDirty.fetch_or ((std::uint32_t) 1 << slot, std::memory_order_acq_rel);
            }
            else
            {
                cheapAutomationDirty.fetch_or ((std::uint32_t) 1 << slot, std::memory_order_acq_rel);
            }
        }

        return;
    }

    // Nur `fx<S>_p<M>`. Der Listener kann je nach Host auch auf dem
    // Audio-Thread laufen: hier wird deshalb nicht allokiert und kein Zustand
    // angefasst, nur der DSP-Parameter gesetzt.
    const auto length = parameterID.length();

    if (length < 6 || parameterID[0] != 'f' || parameterID[1] != 'x')
        return;

    if (proxySyncInProgress.load (std::memory_order_relaxed))
        return;

    int  pos  = 2;
    int  slot = 0;
    bool seen = false;

    while (pos < length && parameterID[pos] >= '0' && parameterID[pos] <= '9')
    {
        slot = slot * 10 + (int) (parameterID[pos] - '0');
        ++pos;
        seen = true;
    }

    if (! seen || pos + 2 > length || parameterID[pos] != '_' || parameterID[pos + 1] != 'p')
        return;

    pos += 2;
    int index = 0;
    seen = false;

    while (pos < length && parameterID[pos] >= '0' && parameterID[pos] <= '9')
    {
        index = index * 10 + (int) (parameterID[pos] - '0');
        ++pos;
        seen = true;
    }

    if (! seen || pos != length)
        return;

    applyProxyValueToModule (slot, index, newValue);
}

void PluginProcessor::applyProxyValueToModule (int slot, int proxyIndex, float normalised)
{
    const auto value = juce::jlimit (0.0f, 1.0f, normalised);

    if (proxyIndex == FxParamBridge::kMixIndex)
    {
        fxChain.setModuleMix (slot, value);
        return;
    }

    if (proxyIndex == FxParamBridge::kOutGainIndex)
    {
        fxChain.setModuleOutGain (slot, value * 2.0f);
        return;
    }

    auto* module = fxChain.moduleAt (slot);

    if (module == nullptr)
        return;

    const auto* mapping = FxParamBridge::mapping (module->type(), proxyIndex);

    if (mapping == nullptr)
        return;

    const auto& descriptors = module->params();

    for (size_t i = 0; i < descriptors.size(); ++i)
    {
        if (descriptors[i].id != mapping->attribute)
            continue;

        module->setParam ((int) i, FxParamBridge::toEngineering (*mapping, value));

        if (fxChain.latenciesChanged())
            refreshFxLatencyIfChanged();

        return;
    }
}

void PluginProcessor::syncProxyFromModule (int slot, int proxyIndex)
{
    if (slot < 0 || slot >= (int) currentChain.modules.size())
        return;

    if (proxyIndex < 0 || proxyIndex >= FxParamBridge::kNumProxies)
        return;

    // Rueckkopplung vermeiden: `setValueNotifyingHost` ruft den Listener
    // synchron, der das Flag sieht und aussteigt.
    bool expected = false;

    if (! proxySyncInProgress.compare_exchange_strong (expected, true))
        return;

    auto normalised = -1.0f;

    if (proxyIndex == FxParamBridge::kMixIndex)
        normalised = fxChain.isPrepared() ? fxChain.moduleMix (slot)
                                          : currentChain.modules[(size_t) slot].mix;
    else if (proxyIndex == FxParamBridge::kOutGainIndex)
        normalised = 0.5f * (fxChain.isPrepared()
                                 ? fxChain.moduleOutGain (slot)
                                 : currentChain.modules[(size_t) slot].outGain);
    else if (const auto* module = fxChain.moduleAt (slot))
    {
        if (const auto* mapping = FxParamBridge::mapping (module->type(), proxyIndex))
        {
            const auto& descriptors = module->params();

            for (size_t i = 0; i < descriptors.size(); ++i)
            {
                if (descriptors[i].id != mapping->attribute)
                    continue;

                normalised = FxParamBridge::toNormalised (*mapping, module->getParam ((int) i));
                break;
            }
        }
    }

    if (normalised >= 0.0f)
        if (auto* parameter = apvts.getParameter (FxParamBridge::parameterId (slot, proxyIndex)))
            parameter->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, normalised));

    proxySyncInProgress.store (false, std::memory_order_relaxed);
}

void PluginProcessor::syncProxiesFromChain()
{
    for (int slot = 0; slot < (int) currentChain.modules.size(); ++slot)
        for (int proxy = 0; proxy < FxParamBridge::kNumProxies; ++proxy)
            syncProxyFromModule (slot, proxy);
}

void PluginProcessor::applyState (const KickState& state)
{
    // K1: Parameter, Slots und FX-Kette werden hier komplett umgebaut. Die
    // Klammer deckt Undo/Redo, Preset-Laden, Projekt-Recall und den Demo-Kick
    // ab; verschachtelte Aufrufe bleiben durch den Waechter korrekt.
    ScopedAudioSuspend suspend (*this);

    const auto& registry = ParameterRegistry::get();
    const auto& all = registry.all();

    for (size_t i = 0; i < all.size(); ++i)
        if (auto* p = apvts.getParameter (all[i].id))
            p->setValueNotifyingHost (state.values()[i]);

    // Die Parameter oben haben die Automations-Merker gesetzt; der Umbau unten deckt sie ab.
    slotAutomationDirty.store (0, std::memory_order_release);
    cheapAutomationDirty.store (0, std::memory_order_release);
    drainCheapSlotSettings();   // Suspend aktiv; loadFromState schreibt die Voices direkt

    // Der komplette Zustand inklusive `<FxChain>`; danach die Engine bauen.
    commitExtraState (state);

    // Spiegel fuer den Audio-Thread (B-83b): `processBlock()` darf den Zustand
    // nicht lesen, weil `fromValueTree()` allokiert.
    hostFollowEnabled.store (state.bpmMode() == BpmMode::syncBpm,
                             std::memory_order_relaxed);

    // Samples des Zustands in den Renderer (B-154). Ohne diesen Schritt blieben
    // die Slots eines geladenen Presets stumm, obwohl die Karten sie zeigen.
    {
        juce::StringArray warnings;
        assembler.loadFromState (state, contentRoot, renderer, warnings);

        for (const auto& warning : warnings)
            log::d ("applyState: " + warning);

        for (int slot = 0; slot < KickState::kNumSlots; ++slot)
            republishCheapFromRenderer (slot);   // geladene Slots: Stand des neuen Samples
    }

    // N2: Zustand ersetzt (Preset, Undo, Recall) -> KEY-TRACK-Plaene neu.
    rebuildKeyTrackPlans (true);

    // Tempo aus dem Zustand an den Renderer: daraus ergibt sich die Kick-Laenge
    // fuer die Shaper-Huellkurve (B-147).
    auto renderSettings = renderer.renderSettings();
    renderSettings.bpm = state.getBpm();
    renderer.setRenderSettings (renderSettings);

    setFxChain (state.fxChain());

    updateModuleRenderLength();

    // N27: Editoren erkennen den Austausch (Host-Recall, Preset, Undo) sonst
    // erst beim Tabwechsel. Nur vom Message-Thread melden; ein Host kann
    // setStateInformation() auch anderswo rufen, dann bleibt es beim alten
    // Verhalten (der Editor-Timer liest ohnehin neu).
    if (auto* manager = juce::MessageManager::getInstanceWithoutCreating())
        if (manager->isThisTheMessageThread())
            sendChangeMessage();
}

void PluginProcessor::rebuildEngineChain()
{
    currentChain = {};

    juce::String error;

    if (auto stored = KickState::fromValueTree (extraState, error))
        currentChain = stored->fxChain();
    else
        log::w ("rebuildEngineChain: Zustand nicht lesbar (" + error + ")");

    fxChain.setChain (currentChain);

    // Nach jedem Rebuild neu melden: Modullatenzen koennen sich mit der
    // Sample-Rate (Multiband-FIR) oder dem Modus (Convolver) aendern.
    setLatencySamples (fxChain.totalLatencySamples());

    // Neue Modulinstanzen kennen die Kick-Laenge noch nicht (B-147).
    updateModuleRenderLength();
}

void PluginProcessor::refreshFxLatencyIfChanged()
{
    if (! juce::MessageManager::getInstance()->isThisTheMessageThread())
    {
        triggerAsyncUpdate();
        return;
    }

    if (! fxChain.isPrepared() || ! fxChain.latenciesChanged())
        return;

    {
        // Die Latenzleitungen werden neu angelegt (Allokation): Audio anhalten.
        ScopedAudioSuspend suspend (*this);
        fxChain.refreshLatencies();
    }

    setLatencySamples (fxChain.totalLatencySamples());
    updateHostDisplay();
}

void PluginProcessor::setFxChain (const FxChain& chain)
{
    // K1b: `fxChain.setChain()` allokiert und bereitet Module vor. Zentrale
    // Klammer, damit kein Aufrufer (UI, Demo, Modul-Preset) sie vergessen kann.
    ScopedAudioSuspend suspend (*this);

    currentChain = chain;
    storeFxChainInExtraState();

    // Vor `prepareToPlay()` gibt es noch keine Engine; `prepareToPlay()` baut
    // die Kette dann aus dem Zustand.
    if (fxChain.isPrepared())
    {
        fxChain.setChain (chain);
        setLatencySamples (fxChain.totalLatencySamples());
        updateModuleRenderLength();
    }
}

void PluginProcessor::storeFxChainInExtraState()
{
    fxChainStoreCounter.fetch_add (1);
    fxChainDirty = false;

    const juce::Identifier fxType ("FxChain");
    const juce::Identifier rootType ("BFKAKick");

    if (! extraState.hasType (rootType))
    {
        // Kein lesbarer Gesamt-Zustand: aus einem frischen KickState aufbauen,
        // damit Slots/Parameter/Struktur nicht verloren gehen.
        KickState fresh;
        const auto& registry = ParameterRegistry::get();

        for (const auto& d : registry.all())
            if (auto* p = apvts.getRawParameterValue (d.id))
                fresh.setParam (d.id, p->load());

        extraState = fresh.toValueTree();
    }

    for (int i = extraState.getNumChildren(); --i >= 0;)
        if (extraState.getChild (i).hasType (fxType))
            extraState.removeChild (i, nullptr);

    extraState.appendChild (fxChainToValueTree (currentChain), nullptr);
    bumpStateVersion();
}

FxModuleState* PluginProcessor::moduleStateFor (int slot) noexcept
{
    if (! juce::isPositiveAndBelow (slot, (int) currentChain.modules.size()))
        return nullptr;

    return &currentChain.modules[(size_t) slot];
}

bool PluginProcessor::applyModuleParam (int slot, int index, float engineeringValue)
{
    auto* moduleState = moduleStateFor (slot);
    auto* module      = fxChain.moduleAt (slot);

    if (moduleState == nullptr || module == nullptr)
        return false;

    const auto& descriptors = module->params();

    if (! juce::isPositiveAndBelow (index, (int) descriptors.size()))
        return false;

    const auto& desc     = descriptors[(size_t) index];
    const auto  clamped  = juce::jlimit (desc.minValue, desc.maxValue, engineeringValue);

    // Sofort hoerbar: atomar im Modul, kein Rebuild, kein Klick.
    module->setParam (index, clamped);

    // H4: Latenz live geaendert (Multiband LINEAR) -> PDC nachziehen.
    refreshFxLatencyIfChanged();

    // Gleichzeitig in den Zustand, damit der Wert im Preset landet.
    if (! moduleState->data.isValid())
        moduleState->data = juce::ValueTree (juce::Identifier ("Module"));

    moduleState->data.setProperty (juce::Identifier (desc.id), juce::var ((double) clamped), nullptr);

    // K2: denselben Wert in den Host-Proxy schreiben, damit Automation und
    // Preset nicht auseinanderlaufen.
    for (int proxy = 0; proxy < FxParamBridge::kNumProxies; ++proxy)
        if (const auto* mapping = FxParamBridge::mapping (module->type(), proxy);
            mapping != nullptr && desc.id == mapping->attribute)
        {
            syncProxyFromModule (slot, proxy);
            break;
        }

    return true;
}

void PluginProcessor::setModuleParam (int slot, int index, float engineeringValue)
{
    if (applyModuleParam (slot, index, engineeringValue))
        storeFxChainInExtraState();
}

void PluginProcessor::setModuleParamLive (int slot, int index, float engineeringValue)
{
    if (applyModuleParam (slot, index, engineeringValue))
        fxChainDirty = true;
}

float PluginProcessor::getModuleParam (int slot, int index) const
{
    const auto* module = getModule (slot);

    return module != nullptr ? module->getParam (index) : 0.0f;
}

void PluginProcessor::setModuleAttribute (int slot, const juce::String& id, double engineeringValue)
{
    auto* moduleState = moduleStateFor (slot);

    if (moduleState == nullptr || id.isEmpty())
        return;

    if (! moduleState->data.isValid())
        moduleState->data = juce::ValueTree (juce::Identifier ("Module"));

    moduleState->data.setProperty (juce::Identifier (id), juce::var (engineeringValue), nullptr);

    // Ist die Kennung ein echter Parameter, soll die Aenderung auch klingen
    // (die Attribute sind die Anzeige-Einheiten derselben Werte).
    if (auto* module = fxChain.moduleAt (slot))
    {
        const auto& descriptors = module->params();

        for (size_t i = 0; i < descriptors.size(); ++i)
        {
            if (descriptors[i].id != id)
                continue;

            module->setParam ((int) i, juce::jlimit (descriptors[i].minValue,
                                                     descriptors[i].maxValue,
                                                     (float) engineeringValue));
            refreshFxLatencyIfChanged();

            for (int proxy = 0; proxy < FxParamBridge::kNumProxies; ++proxy)
                if (const auto* mapping = FxParamBridge::mapping (module->type(), proxy);
                    mapping != nullptr && id == mapping->attribute)
                {
                    syncProxyFromModule (slot, proxy);
                    break;
                }

            break;
        }
    }

    storeFxChainInExtraState();
}

bool PluginProcessor::applyModuleMix (int slot, float mix01)
{
    auto* moduleState = moduleStateFor (slot);

    if (moduleState == nullptr)
        return false;

    const auto value = juce::jlimit (0.0f, 1.0f, mix01);

    fxChain.setModuleMix (slot, value);
    moduleState->mix = value;
    syncProxyFromModule (slot, FxParamBridge::kMixIndex);
    return true;
}

bool PluginProcessor::applyModuleOutGain (int slot, float gain)
{
    auto* moduleState = moduleStateFor (slot);

    if (moduleState == nullptr)
        return false;

    const auto value = juce::jlimit (0.0f, 2.0f, gain);

    fxChain.setModuleOutGain (slot, value);
    moduleState->outGain = value;
    syncProxyFromModule (slot, FxParamBridge::kOutGainIndex);
    return true;
}

void PluginProcessor::setModuleMix (int slot, float mix01)
{
    if (applyModuleMix (slot, mix01))
        storeFxChainInExtraState();
}

void PluginProcessor::setModuleOutGain (int slot, float gain)
{
    if (applyModuleOutGain (slot, gain))
        storeFxChainInExtraState();
}

void PluginProcessor::setModuleMixLive (int slot, float mix01)
{
    if (applyModuleMix (slot, mix01))
        fxChainDirty = true;
}

void PluginProcessor::setModuleOutGainLive (int slot, float gain)
{
    if (applyModuleOutGain (slot, gain))
        fxChainDirty = true;
}

void PluginProcessor::commitFxChainEdits()
{
    if (fxChainDirty)
        storeFxChainInExtraState();
}

void PluginProcessor::setModuleEnabled (int slot, bool shouldBeEnabled)
{
    auto* moduleState = moduleStateFor (slot);

    if (moduleState == nullptr)
        return;

    fxChain.setModuleEnabled (slot, shouldBeEnabled);
    moduleState->enabled = shouldBeEnabled;

    storeFxChainInExtraState();
}

void PluginProcessor::writeBackModuleStates()
{
    ++writeBackCounter;


    // Struktur-Kinder, die ein Modul selbst besitzt. Sie werden **immer**
    // entfernt und danach neu geschrieben: liefert `getState()` bei leerer
    // Struktur (z. B. alle Baender geloescht) gar kein `<Band>` mehr, bliebe
    // sonst die alte Liste im Zustand und im Preset stehen.
    static const juce::Identifier structureNames[]
    {
        juce::Identifier ("Band"),   // eq, mseq
        juce::Identifier ("WNode"),  // dist
        juce::Identifier ("Pt"),     // shaper
        juce::Identifier ("Eq"),     // reverb: EQ-Kurve
        juce::Identifier ("Dc")      // reverb: Decay-Kurve
    };

    const auto isStructureChild = [] (const juce::ValueTree& child)
    {
        for (const auto& name : structureNames)
            if (child.hasType (name))
                return true;

        return false;
    };

    const auto& modules = fxChain.modules();

    for (size_t i = 0; i < modules.size() && i < currentChain.modules.size(); ++i)
    {
        const auto* module = modules[i].get();

        if (module == nullptr)
            continue;

        // Der Struktur-Zustand des Moduls (Bänder, Kurven, IR-Pfad).
        const auto state = module->getState();

        if (! state.isValid())
            continue;

        auto& data = currentChain.modules[i].data;

        if (! data.isValid())
            data = juce::ValueTree (juce::Identifier ("Module"));

        // Kinder, die das Modul selbst liefert, ersetzen; die skalaren
        // Attribute bleiben.
        for (int c = data.getNumChildren(); --c >= 0;)
            if (isStructureChild (data.getChild (c)))
                data.removeChild (c, nullptr);

        for (int c = 0; c < state.getNumChildren(); ++c)
            data.appendChild (state.getChild (c).createCopy(), nullptr);

        // Der IR-Pfad steht beim Convolver als String-Property im Zustand.
        const auto ir = state.getProperty (juce::Identifier ("ir"));

        if (ir.isString())
            data.setProperty (juce::Identifier ("ir"), ir, nullptr);
    }

    // K2: die Engine ist nach dem Writeback die Wahrheit; die Host-Proxys
    // werden darauf nachgezogen.
    syncProxiesFromChain();

    storeFxChainInExtraState();
}

// ---------------------------------------------------------------------------
// Presets (B-93) und A/B-Vergleich (B-94)
// ---------------------------------------------------------------------------
bool PluginProcessor::savePreset (const juce::File& file, const PresetInfo& info,
                                  juce::String& error) const
{
    // Die Struktur der Module steht erst nach dem Rueckschreiben im Zustand;
    // die UI ruft es nach jeder Struktur-Aenderung, hier nur zur Sicherheit
    // beim Speichern eines frisch veraenderten Moduls.
    return PresetIO::saveKickPreset (file, captureState(), info, error);
}

bool PluginProcessor::loadPreset (const juce::File& file, juce::String& error)
{
    auto data = PresetIO::loadKickPreset (file, error);

    if (! data.has_value())
        return false;

    // Parameter + Kette uebernehmen; der Rebuild der Engine darf nicht mit dem
    // Audio-Thread kollidieren (`applyState()` klammert selbst; hier explizit,
    // damit die Absicht am Aufrufer sichtbar bleibt).
    {
        ScopedAudioSuspend suspend (*this);
        applyState (data->state);
    }

    lastLoadReport = "Preset geladen: " + file.getFileName();
    log::i (lastLoadReport);
    return true;
}

std::optional<PresetInfo> PluginProcessor::readPresetInfo (const juce::File& file, juce::String& error)
{
    auto tree = juce::XmlDocument::parse (file);

    if (tree == nullptr)
    {
        error = "Datei ist kein gueltiges XML: " + file.getFileName();
        return std::nullopt;
    }

    auto data = PresetIO::fromValueTree (juce::ValueTree::fromXml (*tree), error);

    if (! data.has_value())
        return std::nullopt;

    return data->info;
}

bool PluginProcessor::saveModulePreset (int slot, const juce::File& file,
                                        const PresetInfo& info, juce::String& error) const
{
    if (! juce::isPositiveAndBelow (slot, (int) currentChain.modules.size()))
    {
        error = "Kein Modul an Kettenplatz " + juce::String (slot) + ".";
        return false;
    }

    auto header = info;

    if (header.name.isEmpty())
        header.name = file.getFileNameWithoutExtension();

    return PresetIO::saveModulePreset (file, currentChain.modules[(size_t) slot], header, error);
}

bool PluginProcessor::loadModulePreset (int slot, const juce::File& file, juce::String& error)
{
    if (! juce::isPositiveAndBelow (slot, (int) currentChain.modules.size()))
    {
        error = "Kein Modul an Kettenplatz " + juce::String (slot) + ".";
        return false;
    }

    auto data = PresetIO::loadModulePreset (file, error);

    if (! data.has_value())
        return false;

    auto loaded = data->module;
    const auto& current = currentChain.modules[(size_t) slot];

    // Kettenplatz-Werte bleiben: ein Modul-Preset beschreibt das Modul, nicht
    // seinen Pegel in der Kette.
    loaded.enabled = current.enabled;
    loaded.mix     = current.mix;
    loaded.outGain = current.outGain;

    currentChain.modules[(size_t) slot] = std::move (loaded);

    {
        ScopedAudioSuspend suspend (*this);
        setFxChain (currentChain);
    }

    lastLoadReport = "Modul-Preset geladen: " + file.getFileName();
    log::i (lastLoadReport);
    return true;
}

void PluginProcessor::storeComparisonState (int index)
{
    if (! juce::isPositiveAndBelow (index, kNumComparisonSlots))
        return;

    comparisonStates[(size_t) index] = captureState();
    activeComparison.store (index);
}

bool PluginProcessor::restoreComparisonState (int index)
{
    if (! juce::isPositiveAndBelow (index, kNumComparisonSlots))
        return false;

    const auto& stored = comparisonStates[(size_t) index];

    if (! stored.has_value())
        return false;

    {
        ScopedAudioSuspend suspend (*this);
        applyState (*stored);
    }

    activeComparison.store (index);
    return true;
}

bool PluginProcessor::hasComparisonState (int index) const noexcept
{
    if (! juce::isPositiveAndBelow (index, kNumComparisonSlots))
        return false;

    return comparisonStates[(size_t) index].has_value();
}

void PluginProcessor::getStateInformation (juce::MemoryBlock& destData){
    auto state = captureState();
    auto tree = state.toValueTree();

    // Aktuelle Parameterwerte einsetzen (KickState haelt sie bereits).
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, destData);
}

void PluginProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;

    auto tree = juce::ValueTree::fromXml (*xml);
    juce::String error;

    if (auto state = KickState::fromValueTree (tree, error))
    {
        applyState (*state);
    }
    else
    {
        log::w ("Zustand konnte nicht gelesen werden: " + error);
    }
}

} // namespace bfka

// ---------------------------------------------------------------------------
// JUCE-Plugin-Einstiegspunkt
// ---------------------------------------------------------------------------
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new bfka::PluginProcessor();
}
