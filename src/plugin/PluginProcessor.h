#pragma once
// B-83b: FOLLOW DAW - Host-BPM aus dem Playhead, wirksam fuer den Renderer.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <vector>

#include "core/KickState.h"
#include "core/PresetIO.h"
#include "engine/KickAssembler.h"
#include "engine/KeyState.h"
#include "engine/KeyTrackHandoff.h"
#include "engine/KeyTracker.h"
#include "engine/KickRenderer.h"
#include "engine/MidiModes.h"
#include "fx/FxChainProcessor.h"
#include "core/UndoHistory.h"

namespace bfka
{

/**
 * K1 (Audit 2026-11-18): klammert Engine-/Ketten-Mutationen vom Message-
 * Thread gegen den Audio-Thread. `suspendProcessing()` ist in JUCE ein
 * einfacher Schalter, kein Zaehler; damit verschachtelte Aufrufe (z. B.
 * `startDemoKick()` -> `applyState()` -> `setFxChain()`) den Audio-Thread nicht
 * zu frueh freigeben, stellt der Waechter den vorherigen Zustand wieder her.
 *
 * Nur auf dem Message-Thread (oder offline) verwenden - NIE aus `processBlock()`
 * oder `prepareToPlay()` heraus: `suspendProcessing()` nimmt das Callback-Lock.
 */
class ScopedAudioSuspend final
{
public:
    explicit ScopedAudioSuspend (juce::AudioProcessor& processor)
        : proc (processor), wasSuspended (processor.isSuspended())
    {
        proc.suspendProcessing (true);
    }

    ~ScopedAudioSuspend()
    {
        if (! wasSuspended)
            proc.suspendProcessing (false);
    }

private:
    juce::AudioProcessor& proc;
    bool wasSuspended;

    JUCE_DECLARE_NON_COPYABLE (ScopedAudioSuspend)
};

/**
 * Der Plugin-Prozessor.

 * Phase P0: Rahmen, Parameterbaum, Zustandsspeicherung und ein stummer
 * Audio-Pfad. Die Kick-Engine (P3) und das FX-Rack (P6) haengen sich spaeter
 * in `processBlock` bzw. `prepareToPlay` ein.
 */
class PluginProcessor final : public juce::AudioProcessor,
                              public juce::ChangeBroadcaster,
                              private juce::AudioProcessorValueTreeState::Listener,
                              private juce::AsyncUpdater,
                              private juce::Timer
{
public:
    PluginProcessor();
    ~PluginProcessor() override;

    // --- juce::AudioProcessor ---------------------------------------------
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;

    /**
     * M13: Bypass eines Instruments mit gemeldeter Latenz. Der JUCE-Standard
     * assertet bei Latenz > 0; hier ist der Ausgang stumm.
     */
    void processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override;

    bool acceptsMidi()  const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    /**
     * Nachhallzeit fuer den Host (B-150): Kick-Laenge plus FX-Ketten-Tail,
     * geklemmt auf [0.05, 60] Sekunden.
     */
    double getTailLengthSeconds() const override;

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // --- Zugriff fuer die UI ----------------------------------------------
    juce::AudioProcessorValueTreeState& parameters() noexcept { return apvts; }

    /** Baut den vollstaendigen Zustand (Parameter + Slots + FX) fuer Export/Test. */
    KickState captureState() const;

    /**
     * Uebernimmt einen Zustand (Parameter + Slots + FX).
     *
     * N27: Auf dem Message-Thread meldet der Prozessor danach per
     * `sendChangeMessage()` (ChangeBroadcaster), dass Kette/Parameter
     * ausgetauscht wurden (Host-Recall, Preset, Undo); der Editor liest dann
     * seine Seiten neu.
     */
    void applyState (const KickState& state);

    // --- Undo/Redo (B-15) --------------------------------------------------
    /**
     * Klammerung einer Zustandsaenderung fuer Undo/Redo.
     *
     * `beginStateEdit()` merkt sich den Zustand VOR der Aenderung,
     * `endStateEdit()` legt ihn auf den Undo-Stapel. Regler-Zwischenstaende
     * sollen NICHT geklammert werden — nur abgeschlossene Aktionen, damit die
     * Historie nicht zumuellt. Nur Message-Thread.
     */
    void beginStateEdit (const juce::String& name);
    void endStateEdit();

    bool canUndo() const;
    bool canRedo() const;
    juce::String undoName() const;
    juce::String redoName() const;

    /** Nimmt den letzten Schritt zurueck (false, wenn keiner da ist). */
    bool undo();
    bool redo();

    // --- FX-Kette (B-143) -------------------------------------------------
    /**
     * Uebernimmt eine neue Kette: schreibt sie in `extraState`, baut die
     * Engine-Module neu und meldet die neue Gesamtlatenz an den Host.
     *
     * Nur vom Message-Thread aufrufen — `FxChainProcessor::setChain()`
     * allokiert und bereitet die Module vor. In der UI immer
     * `suspendProcessing (true)` … `setFxChain (…)` … `suspendProcessing (false)`
     * verwenden.
     */
    void setFxChain (const FxChain& chain);

    /** Die Kette, wie sie zuletzt gesetzt wurde (Zustand, nicht die Engine). */
    const FxChain& getFxChain() const noexcept { return currentChain; }

    /** Anzahl der im Engine-Rack gebauten Plaetze (Diagnose/Test). */
    int getEngineModuleCount() const noexcept { return fxChain.numModules(); }

    // --- Live-Bedienung der Module (B-144) --------------------------------
    // Alle Methoden laufen auf dem Message-Thread. Regler-Aenderungen wirken
    // sofort (atomar im Modul) und landen gleichzeitig im Ketten-Zustand, damit
    // der Wert im Preset steht. Ein Rebuild der Engine findet nur bei
    // `setFxChain()` statt (Add/Remove/Move/Preset).
    //
    // Fuer Struktur-Aenderungen (Bänder, Kurven, IR-Pfad) gilt: erst in das
    // Modul schreiben, dann `writeBackModuleStates()` aufrufen.

    /** Setzt Parameter `index` eines Moduls in Anzeige-Einheiten (dB, Hz, %). */
    void setModuleParam (int slot, int index, float engineeringValue);

    /** Letzter Wert eines Modulparameters in Anzeige-Einheiten (0 bei Fehlern). */
    float getModuleParam (int slot, int index) const;

    /**
     * Setzt ein Modul-Attribut (`FxParamDesc::id`) im Ketten-Zustand.
     *
     * Ist die Kennung ein Parameter des Moduls, wirkt der Wert sofort auf den
     * DSP; andere Attribute landen nur im Zustand (Snapshot, z. B. `ir`).
     */
    void setModuleAttribute (int slot, const juce::String& id, double engineeringValue);

    /** MIX 0…1, OUT GAIN 0…2 und Power je Kettenplatz (Engine + Zustand). */
    void setModuleMix (int slot, float mix01);
    void setModuleOutGain (int slot, float gain);
    void setModuleEnabled (int slot, bool shouldBeEnabled);

    /**
     * Leichte Varianten fuer Reglerzuege auf der FX-Seite (Audit H1/M18, FX-Seite).
     *
     * Wirken wie `setModuleParam()`/`setModuleMix()`/`setModuleOutGain()` auf das Modul
     * (atomar, sofort hoerbar), auf den Wert in `currentChain` und auf den Host-Proxy,
     * schreiben aber die Kette NICHT je Schritt als `<FxChain>` in den Zustand. Der
     * Aufrufer ruft am Zugende einmal `commitFxChainEdits()`. Bis dahin liefert
     * `captureState()` die live geaenderten Werte trotzdem (es liest die Kette aus
     * `currentChain`, solange etwas aussteht). Nur Message-Thread.
     */
    void setModuleParamLive (int slot, int index, float engineeringValue);
    void setModuleMixLive (int slot, float mix01);
    void setModuleOutGainLive (int slot, float gain);

    /** Schreibt live geaenderte Kettenwerte einmal in den Zustand (nichts ausstehend = nichts tun). */
    void commitFxChainEdits();

    /** Wie oft die Kette seit dem Start als `<FxChain>` in den Zustand geschrieben wurde (Diagnose/Test). */
    int getFxChainStoreCount() const noexcept { return fxChainStoreCounter.load(); }

    /**
     * Uebernimmt fuer jedes Modul `getState()` in den Ketten-Zustand (O6).
     *
     * Regel: Skalare Attribute in `data` bleiben erhalten (sie kommen aus
     * `setModuleAttribute()`/`setModuleParam()`), Kinder mit gleichem Namen wie
     * die von `getState()` gelieferten (`Band`, `WNode`, `Pt`, `Eq`, `Dc`)
     * werden ersetzt, die String-Property `ir` wird uebernommen. Kein
     * Engine-Rebuild.
     */
    void writeBackModuleStates();

    /** Anzahl der `writeBackModuleStates()`-Laeufe seit Start (Diagnose/Test, N36). */
    int moduleWriteBackCount() const noexcept { return writeBackCounter.load(); }

    /** Anzeigedaten (pre/post) eines Kettenplatzes fuer die Karten-Wellenform. */
    const ModuleDisplay& getModuleDisplay (int slot) const { return fxChain.displayFor (slot); }

    /** Modulzeiger fuer Diagnose und Spezial-Editoren (nullptr = unbekannter Typ). */
    FxModule* getModule (int slot) { return fxChain.moduleAt (slot); }
    const FxModule* getModule (int slot) const { return fxChain.moduleAt (slot); }

    /** Aufgeloester Content-Root (Konstruktor, M16; Diagnose/Test). */
    juce::File getContentRoot() const { return contentRoot; }

    /** Letzte gespielte MIDI-Note (Anzeige/Test). */
    int getLastNote() const noexcept { return lastNote.load(); }

    // --- KICK-Seite: Slots (B-154) -----------------------------------------
    /**
     * Belegt Slot `slot` mit einer Datei und laedt ihn in den Renderer.
     *
     * Die Referenz landet im Zustand (relativer Pfad, wenn die Datei in der
     * Library liegt), damit Slot-Karte und Preset denselben Stand zeigen. Nur
     * dieser Slot wird neu geladen; die anderen bleiben unangetastet.
     *
     * Nur vom Message-Thread aufrufen.
     */
    bool setSlotSample (int slot, const juce::File& file, juce::String& error);

    /** Leert einen Slot (Zustand und Renderer). Nur vom Message-Thread. */
    void clearSlotSample (int slot);

    /**
     * Uebernimmt die Slot-Parameter (Vol, Pitch, Trims, Fades, Mute/Solo) eines
     * Slots live in den Renderer — ohne Rebuild und ohne neue Datei.
     *
     * Nur vom Message-Thread aufrufen (nach jeder Regler-Aenderung).
     */
    void applySlotSettings (int slot);

    /**
     * Leichte Variante fuer Reglerzuege (H1/M18): schreibt nur die Parameter
     * dieses Slots in die Voice. Kein `captureState()` und kein WSOLA-Rendering;
     * ein bereits angehaengter KEEP-PITCH-Puffer bleibt bis zum naechsten
     * `applySlotSettings()` stehen. Der Aufrufer ruft am Ende des Zugs einmal
     * `applySlotSettings()` auf. Nur vom Message-Thread aufrufen.
     */
    void applySlotSettingsLive (int slot);

    /** Wie oft seit dem Start wirklich per WSOLA vorgerendert wurde (Diagnose/Test). */
    int getPreRenderRenderCount() const noexcept { return assembler.preRenderRenderCount(); }

    /** Schluessel des Vorab-Renderings eines Slots; `nullptr` = Rohquelle (Diagnose/Test). */
    const PreRenderKey* getSlotPreRenderKey (int slot) const noexcept { return assembler.slotPreRenderKey (slot); }

    /** Wie oft `captureState()` seit dem Start lief (Diagnose/Test, M18). */
    int getCaptureStateCount() const noexcept { return captureStateCounter.load(); }

    /**
     * Zustandsversion (M18): waechst bei jeder Aenderung, die die KICK-Seite
     * zeigt - Schreibzugriffe auf den Nicht-Parameter-Zustand (Samples, Rollen,
     * Locks, KEY, BPM, FX-Kette, Preset/Undo/Recall), Slot-Parameter (auch
     * Host-Automation) und das Anwenden der Slot-Einstellungen. Die UI liest
     * `captureState()` nur, wenn sich der Wert seit ihrem letzten Lesen geaendert
     * hat. Lesen und Erhoehen sind atomar und damit auf jedem Thread erlaubt.
     */
    std::uint32_t getStateVersion() const noexcept { return stateVersion.load (std::memory_order_acquire); }

    /** Wie `applySlotSettings()`, fuer alle zwoelf Slots. */
    void applyAllSlotSettings();

    /** Ist der Slot im Renderer belegt? */
    bool isSlotFilled (int slot) const;

    /** Anzeige-Wellenform eines Slots (B-156). */
    const KickAssembler::SampleEnvelope& getSlotEnvelope (int slot) const;

    /** Aktuelle Voice-Einstellungen eines Slots (Diagnose/Test, B-154). */
    const VoiceSettings& getSlotVoiceSettings (int slot) const { return renderer.slotSettings (slot); }

    /** Rolle, Sperre und KEY-TRACK-Teilnahme eines Slots (nicht-parametrisch). */
    void setSlotRole (int slot, Role role);
    void setSlotLocked (int slot, bool shouldBeLocked);
    void setSlotKeyTracked (int slot, bool shouldTrack);

    // --- KEY TRACK, Phase 1 (N2): Tonart-Zustand fuer den KEY-Chip ---------
    /**
     * Momentaufnahme des KEY-Chips fuer die Oberflaeche (Message-Thread).
     * Modus und fester Grundton stehen im `KickState` (werden mit dem Preset
     * gespeichert); der erkannte Grundton ist der des wichtigsten Slots nach
     * P-Flag (Crunch vor Rumble vor Rest), bevorzugt unter den KEY-TRACK-Slots,
     * dessen Sample-Grundton bekannt ist, sonst -1. `effectiveRoot()` und
     * `chipText()` des Ergebnisses sind direkt fuer den Chip nutzbar.
     * Der Holder ist ein Wertobjekt: Aenderungen darin wirken nicht zurueck,
     * dafuer gibt es `setKeyMode()` / `setKeyFixedRoot()`.
     */
    KeyStateHolder getKeyState() const;
    void setKeyMode (KeyChipMode mode);
    void setKeyFixedRoot (int rootNote);

    /** Erkannter Grundton des Samples in `slot` (0..11, -1 = unbekannt). */
    int getSlotRoot (int slot) const;

    // --- KEY TRACK, Phase 2 (N2): Note-On transponiert KEY-TRACK-Slots -------
    //
    // Threading-Modell:
    //  - Audio-Thread (`processBlock`): bei einem ausloesenden Note-On waehlt
    //    `KickRenderer::noteOn (note)` je KEY-TRACK-Slot den Eintrag des
    //    veroeffentlichten `SlotKeyPlan` (Offset -> vorgerenderter Puffer bzw.
    //    Offset am Leseschritt). Er rendert nie, allokiert nie, sperrt nie,
    //    haelt das Audio nie an. Ist `keyTrackMask != 0`, legt er die Note
    //    zusaetzlich per Atomic in `KeyNoteMailbox` (kein `triggerAsyncUpdate`).
    //  - Message-Thread (Timer, ca. 30 Hz, `keyTrackTick()`): holt die neueste
    //    Note; fehlt einem Plan der Eintrag, rendert er ihn (WSOLA) ohne
    //    `ScopedAudioSuspend` und veroeffentlicht einen neuen Plan. Sonst waermt
    //    er je Tick EINEN der 12 moeglichen Offsets je KEEP-PITCH-Slot auf.
    //  - Aufwaermen (Plan neu gebaut): Slot wird KEY-TRACK-gefuehrt, Sample
    //    wechselt, Modus/fester Grundton/Rolle wechselt, Pitch/Stretch-Regler
    //    losgelassen (`applySlotSettings`), Zustand ersetzt (`applyState`).
    //  - Kalter Cache: fehlt der Offset der Note im Plan, spielt die Voice nie die
    //    Transposition der vorigen Note: bei Stretch == 1 die Rohquelle mit dem
    //    Offset am Leseschritt (richtige Tonhoehe, kein Rendering), sonst die
    //    untransponierte Basis. Der Message-Thread rendert nach (hoechstens eines je
    //    Tick), die naechste Note mit diesem Offset trifft den Puffer.
    //  - Plaene/Cache gehoeren dem Message-Thread: andere Threads setzen nur ein
    //    Dirty-Flag, das der Timer verarbeitet. REPITCH-Slots brauchen nichts: der Offset geht ohne Rendering
    //    in den Leseschritt.

    /** Ein Tick der Message-Thread-Seite (Timer ruft ihn; Tests auch direkt). */
    void keyTrackTick();

    /** Tickt, bis nichts mehr aufzuwaermen ist (Tests/Offline; kann rendern, also langsam). */
    void flushKeyTrackWarmup();

    /** Wie viele Offsets noch auf ihr Vorab-Rendering warten (alle Slots). */
    int keyTrackWarmupPending() const noexcept;

    /** Bit i gesetzt = Slot i ist KEY-TRACK-gefuehrt und belegt (Spiegel fuer den Audio-Thread). */
    std::uint32_t getKeyTrackMask() const noexcept { return keyTrackMask.load (std::memory_order_relaxed); }

    /** Der veroeffentlichte Plan eines Slots (Message-Thread; nullptr = kein KEY TRACK). Diagnose/Test. */
    const SlotKeyPlan* getKeyTrackPlan (int slot) const noexcept;

    /** Uebernommener Offset/Pitch der Voice (Audio-Seite, atomar gespiegelt); Diagnose/Test. */
    int    getSlotKeyOffset (int slot) const noexcept { return renderer.keyTrackAdoptedOffset (slot); }
    double getSlotKeyPitch  (int slot) const noexcept { return renderer.keyTrackAdoptedPitch (slot); }

    /** Wartende (ersetzte) Plaene eines Slots (Diagnose/Test). */
    int getKeyTrackRetiredCount (int slot) const noexcept { return renderer.keyTrackHandoff().numRetired (slot); }

    /** Lebensdauer-Epoche der Plaene; nur `processBlock()` zaehlt sie hoch (Diagnose/Test). */
    std::uint64_t getKeyTrackEpoch() const noexcept { return renderer.keyTrackHandoff().currentEpoch(); }

    /** Kapazitaet des Vorab-Caches (Diagnose/Test). */
    int getPreRenderCapacity() const noexcept { return assembler.preRenderCapacity(); }

    /** Mailbox der Noten (Audio -> Message) fuer Tests. */
    const KeyNoteMailbox& getKeyNoteMailbox() const noexcept { return keyNoteMailbox; }

    /** Laenge des aktuellen Kicks in Sekunden (Anzeige im Visualiser). */
    double getKickLengthSeconds() const noexcept { return renderer.kickLengthSeconds(); }

    /**
     * Rendert den aktuellen Kick offline und schreibt ihn als WAV (B-110).
     *
     * Nutzt `OfflineRenderer` und die aktuelle FX-Kette. Waehrend des Renderns
     * ist die Verarbeitung ausgesetzt; danach sind Renderer und Kette wieder
     * einsatzbereit. Nur vom Message-Thread aufrufen.
     */
    bool exportKickToFile (const juce::File& file, juce::String& error);

    /** Beat-Laenge in Sekunden (60/BPM) fuer das Raster im Visualiser. */
    double getBeatLengthSeconds() const noexcept { return renderer.beatLengthSeconds(); }

    /** Anzahl belegter Slots (Anzeige/Statuszeile). */
    int getNumFilledSlots() const;

    /**
     * Wirksames Tempo: bei FOLLOW DAW das Host-BPM, sonst der Zustandswert
     * (B-83b).
     */
    double getBpm() const;

    /**
     * Setzt das Tempo im Zustand, im Renderer und in der Shaper-Huellkurve.
     *
     * Nur vom Message-Thread aufrufen.
     */
    void setBpm (double bpm);

    // --- FOLLOW DAW (B-83b) ------------------------------------------------
    /** Host-BPM des letzten Playhead-Lesens (0 = unbekannt). */
    double hostBpm() const noexcept;

    /** true, wenn der Zustand FOLLOW DAW verlangt (`bpmMode == syncBpm`). */
    bool isFollowingHost() const noexcept;

    /** Setzt das wirksame Tempo (Host oder manuell) und verteilt es an die Engine. */
    void applyEffectiveBpm (double bpm);

    /** Zaehlt die tatsaechlichen Uebernahmen aus dem Host (Diagnose/Test). */
    int hostBpmApplyCount() const noexcept;

    // --- Externer Sidechain (B-146) ---------------------------------------
    /**
     * Lag im letzten Block ein Signal als Detektor an?
     *
     * Zwei optionale Eingangsbusse: `Sidechain` (VST3-Aux-Bus) hat Vorrang,
     * danach `Input` (der Haupt-Eingang, den der Host in-place mit dem Ausgang
     * teilt). Ist keiner belegt, hoeren die Detektor-Module wie bisher auf ihr
     * eigenes Signal.
     */
    bool isSidechainActive() const noexcept { return sidechainActive.load(); }

    /** Anzahl der Kanaele der aktiven Detektor-Quelle (0 = kein Sidechain). */
    int getSidechainChannels() const noexcept;

    /**
     * Baut einen hoerbaren Test-Kick aus der Sample-Library und startet ihn.

     * Entwicklungsweg fuer den A/B-Vergleich; die vollstaendige Preset- und
     * Library-Verwaltung kommt mit der UI (P8/P10).
     * @returns false, wenn keine Library gefunden wurde.
     */
    bool startDemoKick();

    /**
     * Baut eine hoerbare Demo-Kette (Ticket B-145): Multiband (`ott`),
     * optional der Convolver mit der zuletzt gewaehlten IR und ein
     * Dynamic EQ, jeweils mit sinnvollen Werks-Einstellungen.
     *
     * Die Kette laeuft ueber `setFxChain()` (Rebuild + PDC). Nur vom
     * Message-Thread aufrufen.
     */
    void loadFxDemoChain();

    /** Startet den aktuellen Kick (wie eine Note). */
    void triggerKick();

    /**
     * Setzt die aktuelle Kick-Laenge (`KickRenderer::kickLengthSeconds()`) an
     * alle `shaper`-Module der Engine (B-147).
     *
     * Die Laenge haengt an BPM und KICK LENGTH, nicht an der Kette; nach jedem
     * Ketten-Rebuild, nach einem neuen Kick und nach `setFxChain()` neu setzen.
     * Nur vom Message-Thread aufrufen.
     */
    void updateModuleRenderLength();

    /**
     * H4: hat ein Modul seine Latenz live geaendert (Multiband LINEAR), werden
     * Latenzleitungen und Host-Latenz (`setLatencySamples`) nachgezogen. Vom
     * Message-Thread direkt, von anderen Threads (Host-Automation) per
     * AsyncUpdater.
     */
    void refreshFxLatencyIfChanged();

    /** Meldungen des letzten Ladevorgangs. */
    juce::String getLastLoadReport() const { return lastLoadReport; }

    // --- Presets (B-93) ----------------------------------------------------
    /**
     * Schreibt den aktuellen Zustand als `.bfkapreset` (Endung wird ergaenzt).
     *
     * Der Inhalt ist `captureState()` — Slots, Parameter und die komplette
     * FX-Kette inklusive Struktur (`<Band>`, `<Pt>`, `ir`).
     */
    bool savePreset (const juce::File& file, const PresetInfo& info, juce::String& error) const;

    /** Liest ein Kick-Preset und uebernimmt es (Parameter + Kette, PDC neu). */
    bool loadPreset (const juce::File& file, juce::String& error);

    /** Kopfdaten eines Presets lesen, ohne den Zustand zu uebernehmen. */
    static std::optional<PresetInfo> readPresetInfo (const juce::File& file, juce::String& error);

    /**
     * Schreibt Kettenplatz `slot` als Modul-Preset.
     *
     * Enthaelt Typ, `enabled`/`mix`/`outGain` und die komplette Struktur. Vorher
     * `writeBackModuleStates()` aufrufen, wenn die UI Struktur geaendert hat.
     */
    bool saveModulePreset (int slot, const juce::File& file,
                           const PresetInfo& info, juce::String& error) const;

    /**
     * Laedt ein Modul-Preset in Kettenplatz `slot`.
     *
     * Uebernommen werden Typ, Attribute und Struktur; die Kettenplatz-Werte
     * (`enabled`, `mix`, `outGain`) bleiben, damit ein Presetwechsel nicht
     * unerwartet den Pegel springen laesst. Danach wird die Engine neu gebaut.
     */
    bool loadModulePreset (int slot, const juce::File& file, juce::String& error);

    // --- A/B-Vergleich (B-94) ---------------------------------------------
    static constexpr int kNumComparisonSlots = 2;

    /** Merkt sich den aktuellen Zustand als A (0) oder B (1). */
    void storeComparisonState (int index);

    /** Stellt A bzw. B wieder her; `false`, wenn der Platz leer ist. */
    bool restoreComparisonState (int index);

    bool hasComparisonState (int index) const noexcept;

    /** Zuletzt gespeicherter/abgerufener Platz (-1 = keiner). */
    int activeComparisonSlot() const noexcept { return activeComparison.load(); }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    // --- FX-Proxy-Bridge (K2) ----------------------------------------------
    // Die Host-Parameter fx<S>_p<M> sind mit den Modulattributen verbunden:
    // eingehende Automation setzt den DSP direkt, Aenderungen an Modul/UI
    // schreiben den Proxy zurueck. Die Zuordnung steht in `FxParamBridge`.

    /** KEY TRACK (N2): Timer auf dem Message-Thread, ruft `keyTrackTick()`. */
    void timerCallback() override { keyTrackTick(); }

    /**
     * Baut die `SlotKeyPlan`s aus dem Zustand neu (Message-Thread, rendert nie):
     * fuellt Eintraege aus dem Cache, stellt fehlende Offsets in die
     * Aufwaerm-Warteschlange, passt die Cache-Kapazitaet an und spiegelt die
     * Maske fuer den Audio-Thread. `forceAll` baut auch unveraenderte Slots neu.
     * `knownState`: bereits gelesener Zustand (spart ein `captureState()`).
     * Slots, die aufhoeren KEY-TRACK-gefuehrt zu sein, gehen auf ihre Basis
     * (Nutzer-Pitch) zurueck.
     */
    void rebuildKeyTrackPlans (bool forceAll, const KickState* knownState = nullptr);

    /**
     * Host-Automation von `lN_pitch` / `lN_stretch` (Timer, Message-Thread): wendet
     * jeden betroffenen Slot nach einer Beruhigungszeit genau einmal per
     * `applySlotSettings()` an (Voice, Vorab-Rendering, KEY-TRACK-Plan).
     */
    void consumeSlotAutomation();

    /**
     * Billige Slot-Automation (alles ausser Pitch/Stretch): liest die Parameter des Slots
     * (kein `captureState()`, kein Rendering) und legt die wirksamen Felder in den
     * Briefkasten; der Audio-Thread uebernimmt sie am Blockanfang. Nur Message-Thread.
     */
    void publishCheapSlotSettings (int slot);

    /** Legt die billigen Felder der aktuellen Voice-Einstellungen ab (nach direktem Schreiben). */
    void republishCheapFromRenderer (int slot);

    /** Uebernimmt alle ausstehenden Briefkasten-Eintraege in den Renderer (Audio-Thread oder unter Suspend). */
    void drainCheapSlotSettings() noexcept;

    /** true auf dem Message-Thread (oder ohne MessageManager: Offline/Tests). */
    static bool isKeyTrackThread() noexcept;

    /** Startet den 30-Hz-Timer, falls moeglich (nur Message-Thread). */
    void ensureKeyTrackTimer();

    void publishKeyTrackPlan (int slot);
    bool renderKeyTrackEntry (int slot, int offset);
    bool fillKeyTrackMissesForNote (int note);
    bool warmKeyTrackOne();

    /** APVTS-Listener; laeuft je nach Host auf Message- oder Audio-Thread. */
    void handleAsyncUpdate() override { refreshFxLatencyIfChanged(); ensureKeyTrackTimer(); }
    void parameterChanged (const juce::String& parameterID, float newValue) override;

    /** Setzt einen Proxy-Wert (0...1) am Modul/Kettenplatz (ohne Zustand). */
    void applyProxyValueToModule (int slot, int proxyIndex, float normalised);

    /** Schreibt den aktuellen Modul-/Kettenwert eines Proxys in den APVTS. */
    void syncProxyFromModule (int slot, int proxyIndex);

    /** Schreibt alle Proxys aus der aktuellen Engine (Message-Thread). */
    void syncProxiesFromChain();

    /** Schutz gegen Rueckkopplung beim Zurueckschreiben in den APVTS. */
    std::atomic<bool> proxySyncInProgress { false };

    std::atomic<int> writeBackCounter { 0 };

    /** Zaehler fuer Diagnose/Tests: `storeFxChainInExtraState()`-Laeufe. */
    std::atomic<int> fxChainStoreCounter { 0 };

    /** `currentChain` hat Live-Werte, die `extraState` noch nicht kennt (Message-Thread). */
    bool fxChainDirty = false;

    /** Gemeinsamer Kern der Modul-Setter: Engine, `currentChain`, Proxy; ohne Zustandsschreiben. */
    bool applyModuleParam (int slot, int index, float engineeringValue);
    bool applyModuleMix (int slot, float mix01);
    bool applyModuleOutGain (int slot, float gain);

    /**
     * Baut `currentChain` aus `extraState` und schiebt sie in die Engine;
     * setzt danach die Host-Latenz. Laeuft auf dem Message-Thread.
     */
    void rebuildEngineChain();

    /** Schreibt `currentChain` als `<FxChain>` in `extraState` (ohne Rebuild). */
    void storeFxChainInExtraState();

    /** Prueft `slot` gegen `currentChain`; liefert den Modulzustand oder nullptr. */
    FxModuleState* moduleStateFor (int slot) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    /** Nicht-Parameter-Zustand: Samples, Rollen, Locks, FX-Kette, Metadaten.
     *
     * Einzige Wahrheit fuer die FX-Kette: jede Aenderung an der Kette landet
     * zuerst hier (siehe `setFxChain()`), `captureState()` liest sie von hier.
     */
    juce::ValueTree extraState;

    /** Zaehler fuer Diagnose/Tests; `captureState()` ist const. */
    mutable std::atomic<int> captureStateCounter { 0 };

    /** Siehe `getStateVersion()`. Realtime-sicher zu erhoehen. */
    std::atomic<std::uint32_t> stateVersion { 1 };

    void bumpStateVersion() noexcept { stateVersion.fetch_add (1, std::memory_order_release); }

    /** Schreibt den Gesamtzustand in `extraState` und erhoeht die Zustandsversion. */
    void commitExtraState (const KickState& state);

    KickRenderer     renderer;
    FxChainProcessor fxChain;
    KickAssembler    assembler;

    /** Undo-Stapel ueber ganze Zustaende (B-15). */
    UndoHistory undoHistory;
    juce::File       contentRoot;
    juce::String     lastLoadReport;

    /** Die aktuell gesetzte Kette (Spiegel von `extraState`, Zustand + Engine). */
    FxChain currentChain;

    /** A/B-Vergleich (B-94): zwei gemerkte Gesamtzustaende. */
    std::array<std::optional<KickState>, (size_t) kNumComparisonSlots> comparisonStates;
    std::atomic<int> activeComparison { -1 };

    double currentSampleRate = 48000.0;
    int    currentBlockSize  = 512;
    std::atomic<int> lastNote { -1 };

    // --- KEY TRACK, Phase 2 (N2) -------------------------------------------
    /** Audio -> Message: letzte ausloesende Note, nur wenn `keyTrackMask != 0`. */
    KeyNoteMailbox keyNoteMailbox;

    /** Message -> Audio: Bit je KEY-TRACK-Slot (wird von `rebuildKeyTrackPlans()` gesetzt). */
    std::atomic<std::uint32_t> keyTrackMask { 0 };

    /**
     * Von einem anderen Thread angefordert (Host ruft `setStateInformation()` z. B. aus
     * einem Worker): der Timer baut die Plaene dann auf dem Message-Thread neu.
     */
    std::atomic<bool> keyTrackDirty { false };

    /**
     * Host-Automation von Pitch/Stretch eines Slots: `parameterChanged()` (auch Audio-Thread)
     * setzt nur das Bit und zaehlt `slotAutomationSeq`; der Timer entprellt und wendet an.
     * `applySlotSettings()` / `applySlotSettingsLive()` / `applyState()` loeschen die Bits
     * (UI-Zuege wenden selbst an und sollen keinen zweiten Durchlauf ausloesen).
     */
    std::atomic<std::uint32_t> slotAutomationDirty { 0 };
    std::array<std::atomic<std::uint32_t>, (size_t) KickState::kNumSlots> slotAutomationSeq {};

    /** Billige Voice-Felder (alles ausser Pitch/Stretch/Modus), die per Briefkasten zum Audio-Thread gehen. */
    struct CheapSlotFields
    {
        double   positionSeconds   = 0.0;
        double   trimStartSeconds  = 0.0;
        double   trimEndSeconds    = 0.0;
        FadeSpec fadeIn;
        FadeSpec fadeOut;
        float    gainLinear = 1.0f;
        bool     mute = false;
        bool     solo = false;
    };

    /** Einzelner Schreiber (Message-Thread), einzelner Leser (Audio-Thread): Dreifachpuffer, sperrfrei, ohne Allokation. */
    struct CheapMailbox
    {
        void publish (const CheapSlotFields& value) noexcept
        {
            buffers[(size_t) writeIndex] = value;
            const int old = middle.exchange (writeIndex | kFresh, std::memory_order_acq_rel);
            writeIndex = old & 3;
        }

        bool fetch (CheapSlotFields& out) noexcept
        {
            if ((middle.load (std::memory_order_acquire) & kFresh) == 0)
                return false;

            const int old = middle.exchange (readIndex, std::memory_order_acq_rel);
            readIndex = old & 3;
            out = buffers[(size_t) readIndex];
            return true;
        }

    private:
        static constexpr int kFresh = 4;
        std::array<CheapSlotFields, 3> buffers {};
        int writeIndex = 0;
        int readIndex  = 1;
        std::atomic<int> middle { 2 };
    };

    /** `parameterChanged()` setzt das Bit (jeder Thread); der Timer legt dann im Briefkasten ab. */
    std::atomic<std::uint32_t> cheapAutomationDirty { 0 };
    /** Briefkasten hat Neues (Message-Thread setzt, Audio-Thread/Drain loescht). */
    std::atomic<std::uint32_t> cheapPending { 0 };
    std::array<CheapMailbox, (size_t) KickState::kNumSlots> cheapMailboxes;
    /** Zaehlt `processBlock()`-Aufrufe: unveraendert zwischen zwei Ticks = Audio steht. */
    std::atomic<std::uint32_t> audioBlockCounter { 0 };
    std::uint32_t lastSeenAudioBlocks = 0;   ///< Message-Thread

    struct SlotAutomationDebounce
    {
        bool          pending  = false;
        std::uint32_t seenSeq  = 0;
        int           stable   = 0;   ///< Ticks ohne neuen Wert
        int           waited   = 0;   ///< Ticks seit der ersten ausstehenden Aenderung
    };

    std::array<SlotAutomationDebounce, (size_t) KickState::kNumSlots> slotAutomationState;   ///< nur Message-Thread

    /** Offene Note, deren fehlende Offsets noch nachzurendern sind (Message-Thread, -1 = keine). */
    int keyPendingNote = -1;

    /** Aufbau-Zustand je Slot; nur Message-Thread. */
    struct KeyTrackSlot
    {
        bool         active  = false;
        int          root    = -1;
        Role         role    = Role::none;
        bool         repitch = false;
        double       userPitch = 0.0;
        double       stretch   = 1.0;
        juce::String sampleId;
        std::vector<KeyPlanEntry> entries;
        std::vector<int>          warmQueue;   ///< Offsets, deren Puffer noch fehlen
    };

    std::array<KeyTrackSlot, (size_t) KickState::kNumSlots> keySlots;
    std::uint32_t keyNoteSeen = 0;

    /**
     * N2: MIDI-Modus-Zustand (B-123). Gehoert dem Audio-Thread (processBlock);
     * zurueckgesetzt wird nur in prepareToPlay/releaseResources, wenn kein
     * Block laeuft.
     */
    MidiTriggerState midiState;
    std::atomic<float> masterGain { 0.8333333f };
    std::atomic<bool> sidechainActive { false };

    // --- FOLLOW DAW (B-83b) ------------------------------------------------
    /** Letztes gueltiges Host-BPM (0 = noch nie gesehen). */
    std::atomic<double> lastHostBpm { 0.0 };

    /** Anzahl der Uebernahmen aus dem Host (Diagnose/Test). */
    std::atomic<int> hostBpmApplyCounter { 0 };

    /** Sample-Position der letzten Uebernahme; nur im Audio-Thread benutzt. */
    juce::int64 lastHostBpmSampleTime = -1000000;

    /** Ab dieser Sample-Rate rechnet die Drosselung (4 Uebernahmen/Sekunde). */
    double preparedSampleRateForTempo = 48000.0;

    /** Gesamtzahl der bisher verarbeiteten Samples (Audio-Thread-Zaehler). */
    std::atomic<juce::int64> totalSamplesProcessed { 0 };

    /**
     * Spiegel von `bpmMode` fuer den Audio-Thread (B-83b).
     *
     * `isFollowingHost()` laeuft in `processBlock()` und darf dort nicht den
     * Zustand lesen: `KickState::fromValueTree()` allokiert. Der Wert wird
     * deshalb in `applyState()` mitgefuehrt (FOLLOW DAW ist der Werkszustand).
     */
    std::atomic<bool> hostFollowEnabled { true };

    /** Kopie des Detektor-Signals (in `prepareToPlay()` angelegt, B-146). */
    juce::AudioBuffer<float> sidechainInput;

    /** Gewaehlter Detektor-Bus des letzten Blocks (-1 = keiner). */
    std::atomic<int> sidechainBusIndex { -1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginProcessor)
};

} // namespace bfka
