# AUDIT-HANDOFF — Bass Forge Kick Architect

**Datum:** 2026-11-18 · Branch `main` · Commit `e42ecd0` · Version 0.1.0
**Art:** Reines Fehler-/Bug-Audit. **Es wurde keine einzige Projektdatei verändert**
(Quellcode, Build, Tests, Doku). Dieses Dokument ist die Übergabe an eine
Umsetzungs-Sitzung, die die Funde **behebt**. Der Auditor behebt selbst nichts.

**Grundlage Code-Baselines:**
- Debug-Testsuite: **grün**, 533 Testfälle / 540.929 Assertions.
- Release-Testsuite: **grün**, identische Zahl.
- ⇒ Alle untenstehenden Funde sind **latent/logisch**: Sie werden von der
  aktuellen Suite nicht erfasst (Threading, Host-/DAW-Verhalten, korrupte/
  zukünftige Eingaben, Extremwerte, Spezifikations-Abweichungen). Kein Fund ist
  ein bereits roter Test.

**Verifikation:** Jeder KRITISCH- und HOCH-Fund wurde vom Lead direkt gegen den
Quelltext nachgeprüft (Codezitat + Stelle). Zwei Lane-Meldungen wurden nach
Nachprüfung **verworfen** (siehe Anhang A, „Falschmeldungen“). „Sicherheit:“ pro
Fund gibt an, was eigenverifiziert ist und was nicht.

---

## 0 · Lesepfade & Priorisierung

Die Punkte sind nach Schwere sortiert, nicht nach Reihenfolge der Behebung.
Empfohlene **Abarbeitungsreihenfolge** für die Umsetzungssitzung:

1. **K1, K3, K2** — Audio-Thread-Sicherheit (Crash/UB) zuerst; sie bedingen sich
   teils gegenseitig und sind die einzigen absturzrelevanten Funde.
2. **H2, H11, H20, H12** — Datenverlust/Preset-Treue (stille Korruption).
3. **Rest HOCH** (DSP-Korrektheit, UI-Lebenszyklen).
4. **MITTEL / NIEDRIG** — Robustheit, Numerik, Doku, Konventionen.

Regeln der Behebung (gelten für ALLE Fixes, aus README & AGENTS abgeleitet):
- String-Literale nur ASCII (`ae/oe/ue/ss`); Kommentare dürfen Umlaute.
- LF, UTF-8 ohne BOM; keine `Set-Content`/`write_text` ohne `\n`.
- Neue Quelldateien in **beide** `CMakeLists.txt` **und** `tests/CMakeLists.txt`
  eintragen (explizite Liste, kein GLOB).
- Build nur unter `C:\bfka-build`. Kein Test löschen; roter Test wird repariert.
- Pro Fix den zugehörigen Test schreiben/erweitern (Abschnitt „Verifizieren“).

---

## 1 · KRITISCH

### K1 — Audio-Thread-Sicherheit: Engine-/Ketten-Mutation vom Message-Thread ohne `suspendProcessing` (Use-After-Free / Datenrennen)

Ein einziger systematischer Defekt mit drei Unterfällen. Der im Projekt selbst
dokumentierte Vertrag (Header-Doku + Specs `voice-and-render.md` §10,
`fx-chain-engine.md` Threading-Tabelle, `PluginProcessor.h`/`FxPage.h`) verlangt,
dass `setSlot`/`clearSlot`/`noteOn`/`setRenderSettings` und
`FxChainProcessor::setChain`/`Module::setState`/`setEnvelopePoints` **niemals**
parallel zu `renderNextBlock`/`process()` laufen. Mehrere Integrationsstellen im
Message-Thread klammern diese Aufrufe **nicht** mit `suspendProcessing(true/false)`.
Der JUCE-VST3-Wrapper ruft `process()` auf dem Audio-Thread, während dieselben
Funktionen bei UI-/Host-Aktionen auf dem Message-Thread Allokoierung/Freigabe
ausführen → UAF, gerissene Zeiger, UB. Crash oder zerrissenes Signal.

**Betroffene Stellen (alle belegt und eigenverifiziert):**

- **K1a — Slot-Puffer werden freigegeben, während die Voice sie liest.**
  `src\engine\KickAssembler.cpp:260-268` (`clearSlot` gibt `buffers[slot].reset()`
  **vor** `renderer.clearSlot()` frei; `SampleVoice` hält rohen `activeSource`-Zeiger),
  `:155` (Tausch im `loadSlotWithSettings`).
  Aufrufer ohne Suspend: `src\plugin\PluginProcessor.cpp:391` (`setSlotSample`),
  `:414` (`clearSlotSample`), `:423` (`applySlotSettings`), `:735`
  (`buildDemoKick → renderer.noteOn()`), `:789` (`applyState → loadFromState`,
  läuft bei Undo/Redo/Preset-Laden/Projekt-Recall), `:801` (`applyState → setFxChain`).
  Dazu `src\ui\KickPage.cpp` `triggerKick()` → `PluginProcessor::triggerKick()`
  `:343` → `renderer.noteOn()` vom UI-Thread (PLAY-Button).

- **K1b — FX-Ketten-Rebuild ohne Suspend.**
  `src\plugin\PluginProcessor.cpp:168-189` (`undo`/`redo → applyState → setFxChain`),
  `:573-655` (`loadFxDemoChain → setFxChain`), `:1192-1209`
  (`setStateInformation → applyState`; Host ruft das **bei laufendem Transport**
  beim Projekt-Recall), `src\ui\editors\.../PluginEditor.cpp:277-281`
  (`openPresetManager.onPresetActivated → proc.applyState` direkt, nicht geklammert),
  `src\ui\KickPage.cpp:765-773` (`startDemoKick → applyState`).
  Zum Vergleich **korrekt geklammert**: `loadPreset` `:1071-1073`,
  `restoreComparisonState` `:1167-1169`, `loadModulePreset` `:1139-1141`,
  `exportKickToFile` `:137-139`, `FxPage::applyChainToProcessor` `:140-142`.

- **K1c — KickShaper-Hüllkurve wird zur Laufzeit des Audio-Threads umgelagert.**
  `src\fx\modules\KickShaperModule.cpp:337-379` (`setEnvelopePoints`/`rebuildPath`
  allokieren/sortieren `points`/`path` auf dem Message-Thread), gelesen von
  `process()` `:273` (`evaluatePath(path,...)`). Auslöser:
  `src\ui\editors\KickShaperView.cpp:130-142` (`writePointsToModule` bei
  mouseDrag/-Wheel/-Down, bis 60×/s), **ohne** `suspendProcessing`. Vorbild korrekt:
  `ConvolverModule` übergibt Kernel per atomarem `pendingKernel`.

**Beheben (zentral, einmal richtig — deckt alle Unterfälle ab):**

Empfohlene Lösung: Jede Engine-/Ketten-Mutation, die vom Message-Thread kommt und
die Audio-Thread-Struktur antastet, wird um `suspendProcessing` geklammert.
Minimal in `PluginProcessor`:

```cpp
// Klammer-Muster, an ALLEN o. g. Stellen (undo, redo, setStateInformation,
// applyState-Aufrufer, loadFxDemoChain, setSlotSample, clearSlotSample,
// applySlotSettings, applyAllSlotSettings, triggerKick, startDemoKick):
suspendProcessing (true);
...    // applyState / setFxChain / assembler.load* / renderer.noteOn
suspendProcessing (false);
```

- `undo()` (PluginProcessor.cpp:168-178): `suspendProcessing(true); applyState(current); suspendProcessing(false);` — analog `redo()`.
- `setStateInformation` (:1201-1204): `applyState` einklammern.
- `loadFxDemoChain` (:651): `suspendProcessing(true); setFxChain(chain); suspendProcessing(false);`.
- `PluginEditor::openPresetManager.onPresetActivated` (:279-281): entweder auf
  `proc.loadPreset(file, error)` umstellen (das suspendiert intern schon) statt
  `beginStateEdit`/`applyState`/`endStateEdit` manuell, **oder** selbst klammern.
- `triggerKick` (:341-344): `suspendProcessing(true); renderer.noteOn(); suspendProcessing(false);`.
- **KickShaper K1c:** beste Lösung ist atomarer Pointer-Handover wie Convolver:
  `std::shared_ptr<const std::vector<Pt>>` in `KickShaperModule.h` einführen,
  `rebuildPath()` baut neue `shared_ptr` auf dem Message-Thread, `process()`
  lädt sie einmal pro Block atomar (`std::atomic_load`/`atomic_store` bzw.
  C++20 `std::atomic<std::shared_ptr<...>>`). Alternativ (schneller): in
  `KickShaperView::writePointsToModule()` (Zeile 130)
  `proc.suspendProcessing(true/false)` um `setEnvelopePoints` +
  `writeBackModuleStates` legen. **Beides** empfohlen: Suspend am UI-Pfad UND
  atomarer Handover am Modul (der Host-Pfad `setState` umgeht den View).

**Robustheit K1a-Reihenfolge:** zusätzlich in `KickAssembler::clearSlot`
(KickAssembler.cpp:260-268) die Reihenfolge drehen — erst
`renderer.clearSlot(slot)` (Voice-Quellen lösen), dann `buffers[slot].reset()`.

**Verifizieren:** neuer Fall in `tests\RobustnessTests.cpp` (Gruppe
`[plugin][threading]`): `prepareToPlay` + `processBlock`-Treiber in einer
Threads-Schleife, parallel `setSlotSample`/`clearSlotSample`/`undo`/
`setStateInformation`/`loadFxDemoChain`/`KickShaperView`-Drag-Simulation
aufrufen; über AddressSanitizer/ThreadSanitizer oder einen
`isSuspended()`-Abschnitts-Assert laufen lassen. Bestehende `SidechainTests`,
`PluginProcessorStateTests`, `FxDemoChainTests`, `KickShaperModuleTests` müssen
grün bleiben.

**Sicherheit:** eigenverifiziert (alle Aufrufketten und Vergleichsstellen im Code
gelesen). Ob JUCEs Wrapper `suspendProcessing` in jedem Host exakt synchron
macht, ist hostingabhängig — der Verstoß gegen den eigenen dokumentierten
Vertrag ist jedoch eindeutig.

---

### K2 — FX-Proxy-Parameter `fx<S>_p<M>` (112 Parameter) haben keinerlei Bridge → Host-Automation wirkungslos, doppelt geführter Zustand

**Ort:** `src\core\ParameterRegistry.cpp:246-265` (Erzeugung),
`src\plugin\PluginProcessor.cpp:38-53` (APVTS-Registrierung), Soll laut
`docs\specs\fx-param-bridge.md` §8/§9/§12.

**Warum Fehler:** Die 112 Proxy-Parameter werden im APVTS angelegt und in
`captureState()`/`applyState()` mitgeschleift, aber **kein** Code liest sie und
ruft `FxModule::setParam`/`setModuleMix`/`setModuleOutGain` auf (grep über
gesamtes `src`: `fx<N>_p` taucht **nur** in `ParameterRegistry.cpp` auf; kein
`addParameterListener`, keine p↔Attribut-Tabelle, kein `p12=mix`/`p13=outGain/2`,
keine `shaper`-Ausnahme). Automatisiert der Host `fx2_p0`, ändert sich nichts am
Klang. Speichert der Nutzer danach, überschreibt der veraltete Proxy-Wert im
Snapshot nichts — der Zustand ist doppelt geführt (APVTS-Proxy vs.
`<FxChain>`-Snapshot) und bei Recall desynchronisiert. Zusätzlich widersprechen
die Defaults dem Referenzmuster (`p0…p11=0.0, p12=1.0, p13=0.5` laut Spec §3);
hier steht pauschal 0.5 für alle 14 (`ParameterRegistry.cpp:257-260`).

**Beheben:**
1. Bridge-Klasse `src\fx\FxParamBridge.{h,cpp}` (in **beide** CMakeLists
   eintragen) mit per-Modultyp fester Tabelle `{pIndex, attributId|MIX|OUTGAIN,
   lo, hi, linear/log}` gemäß `fx-param-bridge.md` §8/§9 inkl. `shaper`
   (`p0=sPre 0…3.5, p1=amount 0…100`), `p12=mix`, `p13=outGain*0.5`.
2. In `PluginProcessor` für die `fx<S>_p<M>`-IDs einen
   `AudioProcessorValueState::Listener` registrieren; `parameterChanged` mappt
   normalisierten Proxy-Wert → `setModuleParam`/`setModuleMix`/`setModuleOutGain`.
3. Beim Preset-Import Reihenfolge „erst Snapshot, dann Bridge“ (Spec §12).
4. Registry-Defaults auf das Referenz-Leer-Muster korrigieren
   (`ParameterRegistry.cpp:257-260` per `i`-Verzweigung: p0..p11→0, p12→100,
   p13→50).

**Verifizieren:** neu `tests\FxParamBridgeTests.cpp` (`[fx][plugin]`):
`apvts.getParameter("fx0_p0")->setValueNotifyingHost(...)` →
`getModuleParam(0, ...)` folgt; Roundtrip über `savePreset/loadPreset`;
`shaper`-Sonderfall; `p12`/`p13`. Erweitere `tests\FxChainTests.cpp`
(„Host-Automation erreicht Modul“). Bestehende `ParameterRegistryTests` an
neue Defaults anpassen.

**Sicherheit:** eigenverifiziert (vollständige Suche über `src\`; einzige
Proxy-Erwähnung ist die Registry selbst).

---

### K3 — WSOLA-Grain-Suche in um `pad` verschobenen Koordinaten (Phasenausgleich greift am falschen Korn)

**Ort:** `src\engine\WsolaStretcher.cpp:315` (`pad`), `:390-401`
(`templatePos = previousPos + hop` und `findBestGrain(..., templatePos, readPos, ...)`
in **un-gepadeten** Quellkoordinaten), aber `mono`/`prefixSquares` sind über den
**gepaddeten** Puffer aufgebaut (`:316-352`); Schreibpfad `:417` nutzt
`pad + readPos + n`. `findBestGrain` (`:91-158`) indiziert `mono`+`prefixSquares`
pufferlokal.

**Warum Fehler:** Referenz- und Kandidatenfenster sind um `pad` nach vorne
verschoben. Die ersten Körner korrelieren gegen die Nullrampe
(`templateEnergy ≈ 0` → Suche fällt still auf `d=0`), danach wird `d` auf einer
frühen Region optimiert, geschrieben aber bei `pad + readPos + d`. Der
Phasenausgleich wirkt nicht dort, wo überblendet wird → Doppeltransienten/
Kammfilter genau beim Dehnen. `PitchShifter.cpp` und `PreRenderCache.cpp`
nutzen denselben Kern und erben den Fehler. Tests prüfen nur Länge/Pitch, nicht
die Template-Geometrie — deshalb unsichtbar.

**Beheben:** In `WsolaStretcher::process` (Zeilen 396-401) den Pad-Offset in die
Suche durchreichen:
```cpp
const int templatePos = pad + previousPos + hop;
const GrainMatch found = findBestGrain (mono.data(), prefixSquares,
                                        templatePos, pad + readPos, overlap,
                                        searchRadius, (double) settings_.tolerance,
                                        paddedLength);
```
`found.offset` bleibt relativ und wird weiterhin auf das un-gepaddete `readPos`
addiert (Zeile 403 unverändert). Randprüfungen in `findBestGrain` (`:105`, `:125`)
arbeiten dann in Pufferkoordinaten.

**Verifizieren:** `tests\WsolaTests.cpp` neuer Fall: Sinus + Sprung, `f=2`,
Korrelation L/R und Doppeltransient-Messung (Stretching-Spec §9 „Doppel-
Transienten < −20 dB“); der Impuls-Test auf 2,0× darf keine Dublette zeigen.
Bestehende `WsolaTests`/`PitchStretchTests` bleiben grün.

**Sicherheit:** eigenverifiziert (Indexrechnung Zeile 315/329 gegen 396/417
nachgelesen).

---

## 2 · HOCH

### H1 — `KEEP PITCH` ist nie angeschlossen: STRETCH verschiebt die Tonhöhe (REPITCH-Verhalten)
**Ort:** `src\engine\SampleVoice.cpp:136-144` (`usePreRendered` braucht
`preRendered != nullptr`), `src\engine\KickAssembler.cpp:116`
(`settings.mode = state.stretchMode()`). **Verifiziert:** grep `setPreRendered` →
nur `PitchStretchTests.cpp:104` ruft es; kein Produktionsaufrufer.
**Warum Fehler:** Bei `mode==keepPitch && preRendered==nullptr` fällt die Voice
auf den Rohquell-Pfad mit `stretchRatio` im Leseschritt → Länge ×f, Tonhöhe ÷f
(genau REPITCH). Default ist `keepPitch` (`KickState.h:160`) ⇒ STRETCH 2,0 hört
sich eine Oktave tiefer an. **Beheben:** `PreRenderCache::getOrRender(...)` in
`KickAssembler::loadSlotWithSettings`/`applySlotSettings` bei
`mode==keepPitch && (pitch≠0 || stretch≠1)` aufrufen, das
`shared_ptr<const PreRendered>` **im Assembler ablegen** (Puffer muss die Voice
überleben), dann `voice.setPreRendered(ptr->...)`. Bis zur vollständigen Pipeline
mind. `mode` im Assembler auf `repitch` zwingen und Spec-Abweichung quittieren.
**Verifizieren:** `tests\PitchStretchTests.cpp` neuer Integrationstest
„Assembler + keepPitch → Grundton unverändert“ (FFT-Peak).
**Sicherheit:** eigenverifiziert.

> **Doku-Kreuzverweis:** README Zeile 25-27 und `docs\RELEASE-NOTES.md` 40-42
> behaupten, KEEP PITCH wirke „über vorgerenderten Puffer“. Das ist faktisch
> falsch (nur `isPitchAccurate()`-Fallback meldet `false`). Siehe D1.

### H11 — Ketten-/Modul-Parameterimport verwirft alle String-Zahlen → Preset-Skalare verfallen auf Default
**Ort:** `src\fx\FxChainProcessor.cpp:199-203` (`applyModuleParams`
überspringt `!isDouble/Int/Int64/Bool`), ebenso
`src\fx\modules\DistortionModule.cpp:572-575`. **Beleg im Projekt selbst:**
`EqualizerModule.cpp:55-67` `readDoubleProperty` kommentiert „ValueTrees aus XML
tragen Zahlen oft als String“. **Warum Fehler:** Nach
`ValueTree::fromXml`→`PresetIO`/`FxChainIO` landen `drive`, `depth`, `boost` …
als String-var und werden still übersprungen; Modul bleibt auf Werkswert.
**Beheben:** in `applyModuleParams` (Zeile 199) dieselbe Leseart wie der
Equalizer verwenden: bei `isString()` → `value.toString().getDoubleValue(&ok)`;
bei `ok` `setParam(jlimit(...))`. `DistortionModule::setState` analog.
**Verifizieren:** `tests\FxChainTests.cpp` „Attribute als String aus XML-Import
landen im Modul“. **Sicherheit:** eigenverifiziert.

### H20 — `AlignSettings` werden nie serialisiert (Roundtrip-Verlust + tote Migration)
**Ort:** `src\core\KickState.cpp:239-352` — `toValueTree` schreibt
`stretchMode`/`bpmMode`/`bpm`/`styleId`/`presetName`, aber **kein** `align()`;
`fromValueTree` liest es nie. `migrateV1ToV2` (`:38-44`) erzeugt jedoch
`alignPhase`/`alignStretchCrunch`. **Verifiziert:** grep — `align()` nur in
`AlignEngine.cpp` (Lesezugriff), kein `alignEnabled`/`alignMethod`/
`alignTightness` in `KickState.cpp` Schreib-/Lesepfaden. **Warum Fehler:** jede
Align-Konfiguration geht beim Preset-Speichern/-Laden verloren; die Migration
schreibt Properties, die kein Leser zurückholt → vorgetäuschte Datenerhaltung.
**Beheben:** in `toValueTree` (nach Zeile 250) `alignEnabled`/`alignMethod`
(int)/`alignTightness` (int)/`alignPhase`/`alignStretch` setzen; in
`fromValueTree` (Zeile ~306) spiegelbildlich mit Defaults aus `KickState.h:63-70`
lesen. **Verifizieren:** `tests\KickStateTests.cpp` Roundtrip-Fall.
**Sicherheit:** eigenverifiziert (grep + Volltext).

### H12 — `FxChainModel` überschreibt bei Strukturaktion live geänderte Reglerwerte (stillen Datenverlust)
**Ort:** `src\ui\FxPage.cpp:125-147,191-225,447-476`, `src\ui\ModuleCard.cpp:152-160,208-211`.
**Warum Fehler:** `ModuleCard`-Regler schreiben **nur** in den Processor
(`setModuleParam`), nie ins `model`. Struktur-Aktionen (ADD/MOVE/DUPLICATE/
REMOVE/CLEAR/DEFAULT) publizieren `model.chain()` (seit letztem `syncFromProcessor`
nie aktualisiert) → `setFxChain` ersetzt `currentChain` durch die veraltete Kopie;
alle Regleränderungen seit dem Sync werden gelöscht, Klang springt zurück.
**Beheben:** in `FxPage::applyChainToProcessor()` (Zeile 136) **vor** `setFxChain`
das Modell frisch einziehen: `model.chain() = proc.getFxChain();` und die
Struktur-Änderung danach aufs frische Modell anwenden (Methode add/remove/move
auf `proc.getFxChain()`-Kopie ausführen). **Verifizieren:** `tests\FxPageTests.cpp`
„addModule → setModuleParam(x) → addModule erneut → getModuleParam==x“.
**Sicherheit:** eigenverifiziert.

### H13 — Modulkarten werden im Callback ihres eigenen Buttons zerstört (Self-Delete, UB)
**Ort:** `src\ui\FxPage.cpp:149-171` (`rebuildCards` → `cards.clear()`),
getriggert von `moduleCardRemoveRequested/Move/Duplicate` (`:447-476`), ausgelöst
durch `removeButton.onClick` `src\ui\ModuleCard.cpp:114-117`.
**Warum Fehler:** `Button::onClick` ist `std::function`-Mitglied des Buttons.
`cards.clear()` zerstört innerhalb des laufenden Lambda das `ModuleCard` + seinen
`TextButton` → UAF auf dem Ausführungsstapel. Jeder Klick auf HOCH/RUNTER/CP/X.
**Beheben:** Rebuild verzögern: in `applyChainToProcessor` (Zeile 144)
`rebuildCards()` durch `juce::Timer::callAfterDelay(0, [safe=juce::Component::SafePointer<FxPage>(this)]{ if (safe) safe->rebuildCards(); });`
oder ein `AsyncUpdater`-Member ersetzen. **Verifizieren:** `tests\FxPageTests.cpp`
Karten-Interaktion unter AddressSanitizer. **Sicherheit:** eigenverifiziert
(Quellpfad; praktisches Auftreten alloikatorabhängig).

### H14 — Asynchrone Dialog-/Menü-Callbacks mit rohem `this` → hängender Zeiger bei Editor-/Fenster-Schluss
**Ort:** `src\ui\FxPage.cpp:248-264,276-293,317-334,351-369,521-530`,
`src\ui\KickPage.cpp:1081-1104`, `src\ui\editors\ConvolverView.cpp:158-184`
(plus `ConvolverView.h:89-95` Deklarationsreihenfolge `fileChooser` **vor**
`impulseLibrary`/`irList`). **Verifiziert:** `launchAsync`/`showMenuAsync` mit
`[this]` an allen Stellen gelesen. **Warum Fehler:** Callback läuft später auf der
Message-Queue; wird der Editor/Page bei offenem nativen Dialog zerstört, agiert
das Lambda auf freigegebenem `this`/`proc`/`impulseLibrary` (Zerstörungsreihenfolge
bei Convolver: `~FileChooser` ruft Callback synchron, während abhängige Members
schon tot sind). **Beheben:** jedes solche Lambda auf
`[weak = juce::Component::SafePointer<FxPage/KickPage/ConvolverView>(this)]` mit
Frühprüfung `if (weak==nullptr) return;` umstellen; in `ConvolverView.h`
`fileChooser` **nach** allen abhängigen Members deklarieren.
**Verifizieren:** `tests\RobustnessTests.cpp` „Dialog öffnen, Seite zerstören,
Message-Queue pumpen → kein Crash“. **Sicherheit:** eigenverifiziert.

### H15 — Exklusiv belegter Sidechain-Aux-Bus wird durch die Offset-Heuristik verworfen (externe Detektion tot)
**Ort:** `src\plugin\PluginProcessor.cpp:222-239`. **Warum Fehler:** Ist Main-
Input (Bus 0) deaktiviert und nur Aux (Bus 1) aktiv, liefert
`getChannelIndexInProcessBlockBuffer(true,1,0)` == `outOffset` == 0 (JUCE zählt nur
Kanäle **vorangegangener** Buses — gegen `juce_AudioProcessor.cpp` verifiziert),
`if (i>0 && offset==outOffset) continue;` verwirft den Aux, `busIndex` bleibt −1.
Der Kommentar begründet das mit Überschreiben des Detektors, aber das Kopieren
(`:243-257`) geschieht **vor** `outBuffer.clear()` (`:269`). **Beheben:**
Zeilen 229-235 — die `offset==outOffset`-Sonderfall-Prüfung löschen; Aux-vor-Main-
Auswahl bleibt. **Verifizieren:** `tests\SidechainTests.cpp` „Main disabled, Aux
stereo → `isSidechainActive()` true“. **Sicherheit:** eigenverifiziert.

### H16 — `SampleLibrary::samples()/byPool/byRole` liefern abhängende Referenzen/Zeiger
**Ort:** `src\library\SampleLibrary.cpp:446-450,471-477,485-509`, `SampleLibrary.h:95-105`.
**Verifiziert:** `samples()` gibt `const std::vector&` zurück, Lock nur während
der Referenzbildung; `loadFromRoot` tauscht `index` unter `unique_lock`. **Warum
Fehler:** Der geteilte Lock schützt nicht die Lebensdauer. Hintergrund-Reload gibt
alten Vektor frei, während ein Leser (UI/`PoolResolver` via `byPool`) über die
Referenz iteriert → UAF. Header-Kommentar „Ladende halten den alten Stand“ ist
falsch (der Leser hält nichts). **Beheben:** Index hinter
`std::shared_ptr<const std::vector<SampleInfo>>` stellen; `samples()` gibt unter
`shared_lock` eine **Kopie des shared_ptr** zurück; `byPool/byRole` kopieren
`SampleInfo` oder halten den Snapshot-pointer. Spec §8 mitziehen. **Verifizieren:**
`tests\SampleLibraryFileNameTests.cpp` Reload-vs-Lesen unter TSan. **Sicherheit:**
Funktionspfad eigenverifiziert; aktiver Rufer im Repo existiert noch nicht (latenter
Design-UAF für den angekündigten Hintergrund-Scan).

### H17 — `SampleLibrary`-Scan folgt Symlinks/Junctions (Zyklus = Endlosschleife; Datei-Symlinks = Pfad-Traversal)
**Ort:** `src\library\SampleLibrary.cpp:356`
(`RangedDirectoryIterator(root, true, "*", File::findFiles)` — Default `FollowSymlinks::yes`
prüft keine Zyklen, gegen JUCE 8.0.7 Header verifiziert), `:182-185`
(`makeRelativePath`). **Warum Fehler:** Junction auf Vorfahr → unendlicher Scan
(OOM/Hang), `shouldAbort` Default `{}` auch auf Main-Thread. Datei-Symlinks
ergeben `../`-relPaths, die `KickAssembler::resolveSampleFile`
(`KickAssembler.cpp:59`, `contentRoot.getChildFile(relPath)`) ungeprüft außerhalb
des Root auflöst. Spec O-10 („Symlinks werden nicht verfolgt“) ist faktisch falsch.
**Beheben:** Zeile 356 explizit `juce::File::FollowSymlinks::noCycles` (oder `::no`)
übergeben; nach `makeRelativePath` defensive Prüfung
`if (relPath.contains("../") || relPath.startsWith("..") || !file.isAChildOf(root, false)) continue;`.
`ImpulseLibrary.cpp:29` ebenso prüfen. Spec O-10 korrigieren. **Verifizieren:**
`tests\SampleLibraryFileNameTests.cpp` `[paths]` mit `mklink /J`-Fixture.
**Sicherheit:** eigenverifiziert.

### H18 — `KickState::getSample` liest bei ungültigem Slot außerhalb des Arrays (Release-UB)
**Ort:** `src\core\KickState.cpp:108-112` — nur `jassert` (Release kein-op), dann
`samples[(size_t) slot]`. **Verifiziert:** alle Schwester-Accessors (`getRole`/
`isLocked`/`isKeyTracked`/`setSample`) guarden korrekt mit `isPositiveAndBelow`;
`getSample` ist die einzige Lese-API ohne Guard. Negative/n≥12-Indizes werden zu
Riesen-`size_t` → OOB-Read. **Beheben:** wie Schwestern mit statischem leerem
Optional:
```cpp
{
    static const std::optional<SampleRef> kEmpty;
    if (! juce::isPositiveAndBelow (slot, kNumSlots))
        return kEmpty;
    return samples[(size_t) slot];
}
```
**Verifizieren:** `tests\KickStateTests.cpp` `getSample(-1)`/`getSample(12)`.
**Sicherheit:** eigenverifiziert.

### H19 — `migrateTo` downgrade neuere Schema still (Verstoß gegen eigenen Doku-Vertrag)
**Ort:** `src\core\KickState.cpp:209-235` (Kommentar 211-212 sagt „bleibt seine
Version“, aber `:233 setSchemaVersion(copy, targetVersion)` stempelt immer).
**Warum Fehler:** Baum mit `schemaVersion=3` bei aktuellem `=2` → Loop aus, aber
Version wird auf 2 zurückgesetzt; Zurückspeichern verliert die Info, spätere
Version wendet 2→3 erneut auf schon migrierten Baum an. **Beheben:** vor `:233`
`if (fromVersion >= targetVersion) return copy;`. **Verifizieren:**
`tests\StateMigrationTests.cpp` „schemaVersion=5 → migrateTo(tree,2) behält 5“.
**Sicherheit:** eigenverifiziert.

### H3 — Multiband: FIR-Koeffizientenberechnung allokiert im Audio-Thread
**Ort:** `src\fx\modules\MultibandModule.cpp:295-305 → 215-222 → 181-213`.
**Verifiziert:** `designLowPassFIR` gibt `std::vector<float>` zurück,
`firLow = designLowPassFIR(...)` in `process()`-Pfad; Aufruf jeden Block bei
Crossover-Ziehen (`MultibandView` ruft live). Zusätzlich werden `firLow/firHigh`
umschrieben während `firLowPtr/firHighPtr` (`:323-324`) im selben Block lesen.
**Warum Fehler:** Vertrag `FxModule.h` „process() darf nicht allozieren“
(Heap-Lock/Jitter); Riss zwischen Ordnung und Koeffizienten (kein Double-Buffer).
**Beheben:** `fillLowPassFIR(float* dst, int taps, ...)` statt Rückgabe;
`prepare()` reserviert `firLow/firHigh` einmalig; `process()` füllt Double-Buffer
(`firLowA/B` + `std::atomic<int>` Index). **Verifizieren:**
`tests\MultibandModuleTests.cpp` „Crossover-Ziehen allokiert nicht“ (Allocator-Zähler).
**Sicherheit:** eigenverifiziert.

### H4 — Multiband `linear` zur Laufzeit: nicht-atomare Umschaltung + veraltete Latenz/PDC
**Ort:** `src\fx\modules\MultibandModule.cpp:141-156`;
`MultibandModule.h:172-174` (`bool linearMode; int reportedLatency;` — **verifiziert
nicht atomar** per grep). Konsumtion `:321` (Audio), Latenz-Cache nur in
`FxChainProcessor::applyPreparation`. **Warum Fehler:** `setParam` (Message-Thread)
schreibt `linearMode/reportedLatency` ungeschützt, `process()` (Audio) liest → UB;
Latenzausgleichsleitung/`setLatencySamples` (PDC) wird beim Live-Umschalten nie
nachgezogen (Spec `fx-multiband.md` §3.3 verlangt erneutes Lesen);
`MultibandView.h:16` („Latenz ändert sich dabei nicht“) ist falsch.
**Beheben:** `linearMode`/`reportedLatency` atomar; Umschaltung nur am Blockanfang
mit History-Vorfüllen; `latencyStale`-Flag + `FxChainProcessor::refreshLatencies()`
(→ `setLatencySamples` + `updateHostDisplay`). **Verifizieren:** `tests\FxChainTests.cpp`
„linear auf 1 → totalLatencySamples()==256“. **Sicherheit:** Atomarität eigenverifiziert;
genauer UI-Schreibpfad nur für `setModuleParam` belegt.

### H5 — `FiltersModule::values` nicht atomar → Rennen Message-/Audio-Thread + keine Glättung
**Ort:** `src\fx\modules\FiltersModule.h:74` (`std::array<float, numParams> values`
— **verifiziert** plain, Gegensatz `DistortionModule.h:271` `std::atomic<float>`),
`.cpp:183-194` (setParam), `396-403` (process). **Warum Fehler:** Vertrag
`FxModule.h` „Parameter während process atomar/gepuffert“ gebrochen; Koeffizienten
pro Block hart aus Sprungwert (kein 20-ms-Smoothing wie Equalizer) → Klicks beim
CUTOFF/RESO-Ziehen. **Beheben:** `values` → `std::atomic<float>` (relaxed, wie
Distortion); geglättete Block-Kopie (One-Pole ≥5 ms), Koeffizienten-Update nur bei
wirksamer Änderung. **Verifizieren:** `tests\FiltersModuleTests.cpp` Rampen-Stetigkeit
+ TSan. **Sicherheit:** eigenverifiziert.

### H6 — Distortion: Kurven-Tabellenbacken auf Message-Thread während Audio-Thread dieselben Tabellen liest
**Ort:** `src\fx\modules\DistortionModule.cpp:512-529` (`setCurveNodes`),
`605-647` (`rebuildCurveTables` überschreibt `symTable/asymNeg/PosTable` in-place),
gelesen `493-502` (`lookupTable` aus `process()`). **Warum Fehler:** gerissene Kurve
(halb alt/halb neu), UB, Klicks bei Preset-Laden/Editor-Ziehen während Wiedergabe.
Vorbild korrekt: Equalizer atomarer Snapshot+Versionszähler. **Beheben:**
Double-Buffer Tabellen + `std::atomic<int> activeTable`; Backen in Inaktiv-Puffer,
Index atomar tauschen; `process()` liest Index einmal pro Block. **Verifizieren:**
`tests\DistortionModuleTests.cpp` „setState während process() finite/monoton“ + TSan.
**Sicherheit:** eigenverifiziert.

### H7 — KickShaper Hüllkurven-Vektor-Race ist als **K1c** dokumentiert (siehe KRITISCH).

### H8 — DynamicEq: OOB-Lesezugriff bei Mono-Puffer im Standardmodus „stereo“
**Ort:** `src\fx\modules\DynamicEqModule.cpp:514-522`. **Verifiziert:** alle anderen
ChannelMode-Zweige sichern `(numChannels>1)` ab (`:508`), der `stereo/dualMono/default`-
Zweig nicht (`:521` `buffer.getSample(1,n)`). `isBusesLayoutSupported`
(`PluginProcessor.cpp:101`) erlaubt Mono. **Warum Fehler:** Mono angeliefert →
Lesezugriff außerhalb Kanalarray (Debug jassert, Release Heap-Müll/NaN) auf Rechten
Ausgang **und** `wideFollower`-Detektor (`:586-588`) → vergiftet beide Kanäle.
**Beheben:** `:521` → `workBuffer.setSample(1, n, (numChannels>1) ? buffer.getSample(1,n) : buffer.getSample(0,n));`.
**Verifizieren:** `tests\DynamicEqModuleTests.cpp` „Mono-Buffer“ (analog Finalizer-
Mono-Fälle). **Sicherheit:** eigenverifiziert.

### H9 — Convolver: IR-Zustandsfelder nicht atomar; IR-Entfernen lässt Engine + Latenz veraltet
**Ort:** `src\fx\modules\ConvolverModule.h:190-207`; `.cpp:629-631,660-668,945`.
**Verifiziert:** `setImpulsePath("")` (`:660-668`) setzt `processedIrLength=0`
aber **nicht** `bKernelLoaded`/geladenen Kernel; `rawIrChannels/rawIrSampleRate/
processedIrLength` plain, von `process()` gelesen. **Warum Fehler:** formaler Race;
praktisch: Modul fällt auf „neutral durchreichen“ (`:945`), aber `latencySamples()`
meldet bei `zeroLat=0` weiter Engine-Latenz → PDC-Versatz; bei Re-Load mischt
`useTrueStereo` für Blöcke alten `rawIrChannels` mit neuem Kernel. **Beheben:**
Felder zu `std::atomic<...>`; im Leerpfad zusätzlich `bKernelLoaded=false` +
Sentinel-Kernel (leerer 2×1-Dirac) über `pendingKernel`. **Verifizieren:**
`tests\ConvolverModuleTests.cpp` „IR entfernen → Ausgabe==Eingang, Latenz konsistent“.
**Sicherheit:** eigenverifiziert.

### H10 — Convolver & DynamicEq `setParam`: NaN/Inf überleben `jlimit` → vergiften Kette dauerhaft
**Ort:** `src\fx\modules\ConvolverModule.cpp:256-258`,
`src\fx\modules\DynamicEqModule.cpp:189-191`. **Verifiziert:** `juce::jlimit` gibt
bei NaN den Wert zurück (vergleiche blind); MidSideEq/KickShaper/Finalizer prüfen
`std::isfinite` (grep), diese beiden nicht. **Warum Fehler:** `paramValues[i]=
smoothTowards(NaN)` bleibt NaN; DynamicEq `designBiquad(NaN)` → NaN-Koeffizienten
→ Ausgang dauerhaft NaN. **Beheben:** in beiden `setParam` direkt nach Index-Guard:
`if (! std::isfinite(value)) return;`. **Verifizieren:** `tests\ConvolverModuleTests.cpp`
/`DynamicEqModuleTests.cpp` „setParam(i,NaN) → getParam unverändert, process finite“.
**Sicherheit:** eigenverifiziert.

### H21 — Referenzwertbereiche `dist.mode` (1…12) und `ott.time` (100…116,7) werden beim Import geklemmt
**Ort:** `src\fx\modules\DistortionModule.cpp:102` (`mode 0…9`),
`src\fx\modules\MultibandModule.cpp:35` (`time 0…100`). **Verifiziert:** Deskriptor-
Grenzen gegen Ketten-Spec §7.2 verglichen (dist.mode dokumentiert als O2, ott.time
**nicht** — Spec/Code-Widerspruch). **Warum Fehler:** echte Referenzpresets mit
mode=12/time=116,7 werden geklemmt → falscher Modus/Time. **Beheben:** Deskriptoren
auf beobachtete Supremums erweitern (`mode 0…12`, `time 0…120`), unbekannte Modi in
`shapeImpl` auf definierten Fallback. **Verifizieren:** `tests\DistortionModuleTests.cpp`
„mode 12 klemmt nicht“; `tests\MultibandModuleTests.cpp` „time=116.70“. **Sicherheit:**
eigenverifiziert.

---

## 3 · MITTEL

### M1 — `RenderSettings`/Auto-Gain-Rampe nicht atomar (UI→Audio-Race)
`src\engine\KickRenderer.cpp:157-166` (`setRenderSettings` strukt-copy 5 Felder
+ `startAutoGainRamp`), `411-431`/`469-476` (Audio read-modify-write);
`KickRenderer.h:59-62` degradiert das Rennen nur zu UI-Regel, nirgends erzwungen.
Aufrufer im Message-Thread: `PluginProcessor.cpp:529/543/799`. **Fix:** Doppelpuffer
mit atomarem Index (Muster `PassThroughModule`-Gain); `startAutoGainRamp` nur vom
Audio-Thread via `std::atomic<float>`-Request. **Test:** `FollowDawTests`/`SmoothingTests`
+ TSan. **Sicherheit:** Lane-Beleg, Lead nicht jede Zeile re-geöffnet.

### M2 — Blöcke > `preparedBlockSize` still abgeschnitten
`src\engine\KickRenderer.cpp:259` `jmin(..., scratch.getNumSamples())`. JUCE
garantiert keine feste Blockgröße. **Fix:** Restmenge in Schleife nachliefern
(chunked render bis `numSamples`). **Test:** `VoiceAndRenderTests` „Block 1024 bei
prepared 512 lückenlos“.

### M3 — NaN/Inf in `VoiceSettings` schaltet Voice stumm bzw. schreibt NaN ins Ziel
`src\engine\SampleVoice.cpp:146-162` (`jlimit`/`jmax` NaN-blind), `343`
(`gain==0.0f`-Prüfung lässt NaN durch). **Fix:** finite-Fallback-Lambda in
`updateDerived` (`safe(pitch,0.0)`, `safe(stretch,1.0)`); `renderNextBlock` Zeile
343 → `if (!(gain>0.0f)) continue;`. **Test:** `RobustnessTests` NaN-Injektion.

### M4 — PreRenderCache KEEP PITCH: `stretch·ratio` kollidiert mit Factor-Clamp
`src\engine\PreRenderCache.cpp:279-302` + `WsolaStretcher.cpp:217-223` (Clamp
[0.25,8]). Produkt `8·4=32` wird geklemmt → `fitLength` hängt Stille an/kappt ab.
**Fix:** Kette in zwei Stufen brechen (erst WSOLA `stretch`, dann Resampler
`1/ratio`). **Test:** `PreRenderTests` „pitch+24, stretch4 → Länge==round(L·4),
kein Stille-Anteil“. (Wird erst mit H2-Pipeline im Produktweg wirksam.)

### M5 — Fade-Längen gegen ungetrimmte Sample-Länge (Spec: getrimmte Länge)
`src\engine\KickAssembler.cpp:104,108,159-163,279-286`;
`voiceSettingsForSlot` nutzt volle `sampleLength` statt Fenster `trimEnd-trimStart`.
Bei `trimstart=50,fadein=10` verdoppelt sich der Fade. **Fix:** Fensterlänge
`sampleLength*(trimEnd-trimStart)*0.01` für `fadeIn/Out.lengthSeconds`. **Test:**
`KickAssemblerTests`/`VoiceAndRenderTests` „trimstart=50,fadein=50 → halbe Restlänge“.

### M11 — `Biquad.h` `designBiquad` ohne Sample-Rate-/Endlichkeits-Guard; `std::clamp` mit lo>hi
`src\fx\dsp\Biquad.h:58-72,150-152`. `sampleRate<=0` → `hi<lo` → UB; NaN-`q`/
`gainDb` propagieren (MSVC `max(NaN,x)` plattformabhängig). Einziger Nutzer
`MultibandModule::updateMinimumPhaseCoefficients` übernimmt blind. **Fix:**
Eingangsprüfung `if (!(sampleRate>0 && isfinite(freq)&&isfinite(q)&&isfinite(gainDb))) return {};`
+ Endlichkeits-Ausgangsprüfung; `MultibandModule::setParam` NaN verwerfen.
**Test:** `BiquadTests` NaN/0-Rate → Identität.

### M8 — Filters-Resonanz tot bei SLOPE 18/30 dB (ungerade Pole)
`src\fx\modules\FiltersModule.cpp:301-313,315-336`: `if (i==biquadCount-1 &&
!hasFirstOrder)` → bei poles 3/5 ist letzte Stufe First-Order und sieht
`applyResonance` nie. **Fix:** `if (i==biquadCount-1)` (Resonanz auf letzte Biquad-
Stufe, First-Order Q-neutral). **Test:** `FiltersModuleTests` „RESO wirkt bei allen
Slopes“.

### M9 — Ketten-Wideraktivierung mit MIX<1 rampt nicht (Power-Klick)
`src\fx\FxChainProcessor.cpp:438-456` Skip-Zweig setzt `mixCurrent=targetMix`.
**Fix:** `slot->mixCurrent = active ? targetMix : 0.0f;` (Re-Enable rampen von 0).
**Test:** `FxChainTests` „Enable-Flanke bei mix=0.5“ wie B-148.

### M10 — Ketten-Latenz-Cache ignoriert Latenzwechsel zur Laufzeit
`src\fx\FxChainProcessor.cpp:265-290,394-400`; Modul-Vektor-/Slotlängen nirgends
gegen `FxChain` validiert. **Fix:** `std::atomic<int> latencyRevision` je Modul +
`refreshSlotLatency`/`refreshLatencies`; `process()` `i = jmin(moduleList.size(),
slotList.size())`. **Test:** `FxChainTests` „Latenzwechsel zur Laufzeit nachgezogen“.
(Hängt mit H4 zusammen.)

### M13 — `processBlockBypassed` nicht überschrieben bei gemeldeter Latenz > 0
`src\plugin\PluginProcessor.h:34-38` (fehlt). **Verifiziert gegen JUCE:**
`processBypassed` default `jassert(getLatencySamples()==0)` und `clear(ch...)`
für `ch>=getMainBusNumInputChannels()` — bei deaktiviertem Main-Input → Stille.
**Fix:** Override, der Latenzleitungen nachbildet oder bewusst 0-Latenz-Bypass
meldet (Instrument → `out.clear()`). **Test:** `PluginProcessorStateTests`
„Bypass bei Latenz>0 ohne Assert, Ausgabe == Delay/Stille nach Wahl“.

### M14 — MIDI-Trigger erst im Folgeblock; Events werden nicht konsumiert
`src\plugin\PluginProcessor.cpp:307-334`: `renderer.noteOn()` **nach** `renderNextBlock`
(`:308`), `meta.samplePosition` ignoriert, `midi` nie geleert, `isAllNotesOff` stoppt
Kick nicht. **Fix:** Note-On vor dem Rendern einsammeln, Trigger zu Blockbeginn
(oder dokumentierter Kompromiss), am Ende `midi.clear()`; `renderer.allNotesOff()`
(NEU: Voices resetten) bei All-Notes-Off. **Test:** `PluginProcessorStateTests`
„`midi.isEmpty()` nach processBlock“; erster nicht-stiller Sample < 1 Block.

### M15 — Alle 364 Parameter zeigen 0…1-Rohtext; Booleans/Mutes nicht diskret
`src\plugin\PluginProcessor.cpp:45-49` (`AudioParameterFloat` ohne `getText`/`cat`/
`interval`, kein `AudioProcessorParameterGroup`). `ParamDesc::format()` existiert
(`ParameterRegistry.cpp:112-133`) aber ungenutzt. **Fix:** `range.textForValue =
[&d]{return d.format(v);}`; bei `ParamCurve::boolean` `range.interval=1.0f`; Gruppen
pro Slot/FX. **Test:** `ParameterRegistryTests` „`l0_vol` getText enthält dB; Mute
`getNumSteps()==2`“.

### M16 — `prepareToPlay` allokiert/liest FS/meldet Latenz (im VST3-Wrapper Audio-Thread)
`src\plugin\PluginProcessor.cpp:60-89` (`rebuildEngineChain`, `defaultContentRoot()`
`isDirectory()`, `setLatencySamples → updateHostDisplay`, `log::i`). **Fix:**
Content-Root schon im Konstruktor (Message-Thread) auflösen;
`setLatencySamples`/`log` via `std::atomic<bool>` + `AsyncUpdater` auslagern.
**Test:** `PluginProcessorStateTests` „`updateHostDisplay` nicht aus process-Context“.
**Sicherheit:** unsicher — exaktes Wrapper-Threading/Marshalling JUCE 8.0.7 nicht
am Quelltext verifiziert; Allokation/FS-I/O im prepare sind belegt.

### M17 — FxPage-Timer läuft 15 Hz weiter wenn unsichtbar
`src\ui\FxPage.cpp:117,783-789`; `ModuleCard::refresh()` liest pro Tick `getFxChain()`
+ alle Regler + `repaint()`. Vergleich `KickPage.cpp:1016` prüft `isShowing()`.
**Fix:** `timerCallback` einleitend `if (! isShowing()) return;`. **Test:**
`FxPageTests` „Timer ohne Sichtbarkeit → refresh-Zähler 0“.

### M18 — Kein Coalescing im Regel-Schreibpfad
`src\ui\SlotCard.cpp:172-177` (`onValueChange` pro Drag-Event → `slotCardChanged`
→ `vis->refresh()` → `captureState()`), `KickPage.cpp:835-840` (bpmBar),
`PluginProcessor.cpp:535-547` (setBpm → `captureState`+`toValueTree`). **Fix:**
`slotCardChanged` setzt nur dirty-Flag, Abarbeitung im 8-Hz-Timer; für BPM nur
`setBpm` sofort, `vis->refresh()` auf Timer. **Test:** `KickPageTests` Zähler-Test
„50 setValue → captureState ≤ 1/Tick“.

### M19 — FX-Seite LOOP-Knopf wirkungslos (Totentaste)
`src\ui\FxPage.cpp:88-95,113-114,441-444,783-789`. **Verifiziert:** `loopEnabled`
wird in `updateToolbarLook` (`:442`) gefärbt, aber `timerCallback` (`:783-789`)
wertet es nie aus — `proc.triggerKick()` im 1,5-s-Takt fehlt (KickPage.cpp:1030-1039
macht es vor). **Fix:** in `timerCallback`:
`if (loopEnabled && juce::Time::getMillisecondCounterHiRes() - lastTriggerMs > 1500.0) { lastTriggerMs = ...; proc.triggerKick(); }`.
**Test:** `FxPageTests` „loopEnabled + Timer-Tick → Trigger-Zähler steigt“.

### M20 — KEY-Chip ändert Modus in UI-Insel ohne Engine-Anbindung/Erkennungsdaten
`src\ui\KeyChip.cpp:46-53`; `KickPage.cpp:801-804` `keyHolder` nie gefüttert
(kein `setDetectedRoot`-Aufrufer, kein `mode()/effectiveRoot()`→Processor).
`chipText()` zeigt dauerhaft „AUTO“. **Fix (kurzfristig ehrlich):** nach `onChange`
`setStatus("KEY: Modus gemerkt - Auswertung folgt (P12)")` wie ROLL/CHAOS;
(eigentlich) `KeyStateHolder` in Processor + `setDetectedRoot()` aus `KeyDetector`-
Analyse im `setSlotSample`-Pfad. **Test:** `KeyChipTests`.

### M21 — OUT-GAIN-Beschriftung bei 0: `gainToDecibels(0)` → „nan/-inf dB“
`src\ui\ModuleCard.cpp:134-138`. **Fix:** Guard im Lambda
`v <= 0.0 ? -120.0 : gainToDecibels(v)`, oder Slider im dB-Bereich
(`setRange(-60,6,0.1)` + `decibelsToGain` in `onValueChange`). **Test:**
`ModuleCardLayoutTests` „setValue(0.0) → Text enthält kein nan/inf“.
**Sicherheit:** unsicher, ob JUCE `gainToDecibels(0)` exakt −inf vs. Sentinel liefert;
Singularität im Range ist eindeutig.

### M22 — `ChaosEngine` verletzt eigenes Determinismus-Konzept (`std::uniform_*`)
`src\library\ChaosEngine.cpp:79,101,125,126,144`. **Verifiziert:** grep
`std::uniform_*` → nur ChaosEngine; `RandomizerEngine.cpp:132` vermeidet es
explizit. Spec `randomizer-rules.md` §3.10 verbietet std-Distributionen
(impl-zerschiedliches Mapping). **Fix:** 53-Bit-Mapping wie `RandomizerEngine::
nextUnit()` (freie Funktion `unitDouble(rng)` auslagern/teilen), `idx = floor(unit*count)`.
**Test:** `ChaosEngineTests` Golden-Test mit hartkodierten Erwartungs-Bytes (Seed 12345).

### M23 — `UserStyles` Pfad-Injektion über ungesandte `style.id`
`src\library\UserStyles.cpp:65,94` (`dir.getChildFile(style.id + "."+ext)`,
`deleteFile`). `isValid()` prüft nur „id nicht leer“. **Fix:** id-Zeichen-Whitelist
`[a-z0-9_-]` + `file.isAChildOf(dir)` vor Save/Delete. **Test:** `StyleIOTests`
„`../evil` → false, keine Datei über dir hinaus“.

### M24 — `AnalysisCache::save` nicht atomar (halb geschriebener Cache vernichtet alten)
`src\library\analysis\AnalysisCache.cpp:177-190` (Truncate-beim-Open). Spec §7.4
verlangt temp+flush+`replaceAs`. **Fix:** `getSiblingFile(".tmp")` füllen,
`flush()`, `tmp.replaceAs(cacheFile)`, else tmp löschen+false. **Test:**
`AnalysisCacheTests` „Schreibfehler → alter Cache bleibt ladenbar“.

### M25 — Preset-Load mit unbekannter Parameter-ID triggert `jassertfalse`
`src\core\KickState.cpp:343 → setParam :174-190` (`jassertfalse` bei unbekannter ID).
Debug-Build crasht beim Öffnen eines Presets aus neuerer Generation (`fistart`-
Szenario). **Fix:** in `fromValueTree` vor `setParam`: `if (auto* d =
ParameterRegistry::get().find(id)) state.setParam(...);` (unbekanntes `<P>` still
überspringen). **Test:** `RobustnessTests`/`PresetIOTests` „künstliches
`<P id='l0_zukunft'>` → kein Assert, übrige Werte da“.

### M26 — PresetIO-Embedding: 32-MB-Limit wird erst nach voller Dekodierung/Base64 geprüft
`src\core\PresetIO.cpp:203,206,218-240,272-280`. Bei einem einzigen übergroßen
Sample wird komplett eingelesen (~537 MB RAM) + WAV-encodiert + Base64 (~360 MB
String), **dann** verworfen. **Fix:** vor Zeile 206 Schätzung
`const juce::int64 estWav = reader->lengthInSamples * numChannels * 2 + 44; if
(totalBytes + estWav > options.maxEmbeddedBytes) { error=...; return false; }`.
> **Korrektur:** Der Lane-Fund behauptete zusätzlich, `read(..., numChannels>1)`
> setze fälschlich `useMemoryMappedBuffer`. **Das ist falsch** — die
> `AudioBuffer<float>*`-Überladung (per JUCE 8.0.7 Header verifiziert) hat die
> Parameter `..., bool useReaderLeftChan, bool useReaderRightChan`; `numChannels>1`
> landet auf `useReaderRightChan` (Mono: links=true, rechts=false — harmlos,
> intendiert). **Kein Bug**, daher hier entfernt.

### M27 — SampleCache ohne Preset-Namespace: gleichnamige eingebettete Samples überschreiben sich
`src\core\PresetIO.cpp:339-349` (`sampleCacheDirectory().getChildFile(fileName)`).
Zwei Presets mit `Kick.wav` schreiben dieselbe Cache-Datei; A/B-Vergleich/erneutes
Laden spielt Bs Sample unter As Namen. **Fix:** Zielordner je Preset namespaecen
(Preset-Dateiname/Hash-Präfix; `extractSamplesFromTree` Signatur um Quellsnapshot
erweitern). **Test:** `PresetEmbedTests` „zwei Embeds gleichnamig → Bytes bleiben
verschieden“.

### M28 — Spec-Schreibpflicht 9/fx-4 Nachkommastellen nicht implementiert
`src\core\KickState.cpp:278` (`setProperty("v", paramValues[i])` → `var(double)`
→ kürzeste Roundtrip-Darstellung, z. B. `0.6998404864215851` statt Referenz
`0.699840486`), `FxChainIO.cpp:22-23`. Spec `parameter-normalisation.md` §8.6/§8.7.
**Fix:** `p.setProperty("v", juce::String((double)paramValues[i], 9), nullptr)`;
fx-Werte 4 Stellen quantisiert. **Test:** `PresetIOTests` „Referenz-Bytevergleich“.
**Sicherheit:** Lane verweist auf JUCE-`ValueTree`-Float-Format + Spec-Wortlaut.

---

## 4 · NIEDRIG

### N1 — `OfflineRenderer` kompensiert Ketten-Latenz nicht (`src\engine\OfflineRenderer.cpp:28-60`): Export vs. DAW zeitversetzt. **Fix:** Präroll um `fxChain.totalLatencySamples()` (Blindblöcke Stille vor Write) oder Latenz-Zielreserve. **Test:** `OfflineRenderTests`/`TailLengthTests` Peak-Index-Differenz==0. (Sicherheit: Lead hat Ringinitialisierung nur per grep bestätigt.)

### N2 — MIDI-Modi & KeyTracker implementiert, nie angeschlossen (`src\engine\MidiModes.cpp`, `src\engine\KeyTracker.cpp`): nur in Tests aufgerufen; `processBlock` (`PluginProcessor.cpp:320-334`) behandelt jede Note-On wie POLY, ignoriert MONO/SINGLE/RETRIGGER/Velocity/All-Notes-Off/KEY TRACK (B-120/123/124 faktisch nicht vorhanden). **Fix:** `MidiTriggerState`+`lastNote` in Processor; `MidiModes::shouldTrigger` vor `noteOn`; `KeyTracker::applyToState`; All-Notes-Off → `allNotesOff`+`reset`. (README listet „MIDI-Modi … nicht verdrahtet“ — hier nur, weil Bausteine im Scope. Siehe auch M14.) **Sicherheit:** Lane-grep.

### N3 — PreRenderCache-Schlüssel vergleicht doubles mit `==` (`src\engine\PreRenderCache.cpp:65-71`): NaN→nie Hit (WSOLA rendert bei jedem Reglerwert), −0.0/+0.0→Miss. **Fix:** Werte vor Keying `sanitise`+Raster `round(x*100)/100` oder Toleranzvergleich. **Test:** `PreRenderTests` „NaN/2× dezimalgleich → 1 Render“.

### N4 — `reader->read(..., useQuadratureForMidi)`-Semantik missdeutet (`src\engine\KickAssembler.cpp:153`): 5. Argument `useReaderLeftChan`, hier `true` ok, aber 6. `numChannels>1` = `useReaderRightChan` (für Stereo korrekt, Mono false → Mono nicht repliziert; Voice verteilt aber ohnehin auf beide Kanäle). **Fix:** bewusst `true, false` (Mono bleibt 1-kanalig, Voice dupliziert) — semantisch klarer. Niedrig, da kein Fehlklang. (Vergleich M26-Korrektur.)

### N5 — `SampleLibrary` `fileWeights<=0` verworfen → „nie wählen“ wird „voll gewählt“ (`src\library\StyleModel.cpp:351-354`). **Fix:** Filter `>=0.0f` + `fileWeightFor`/`pickWeighted` lässt 0 durch (0 = nie). **Test:** `StyleModelTests`/`RandomizerEngineTests` „Gewicht 0 → nie gewählt“.

### N6 — Dateien im Content-Root-Top: Rolle `none` ohne Warnung (`src\library\SampleLibrary.cpp:383-399`, Spec §9). **Fix:** leeren Ordnernamen als „(Root)“ melden (ohne `isNotEmpty`-Guard). **Test:** `SampleLibraryFileNameTests` „1 Datei im Root → genau 1 Warnung“.

### N7 — `KeyDetector` Confidence-division `jmax(1e-9,bestScore)` bläst Miniatur-Scores auf ~1.0 (`src\library\analysis\KeyDetector.cpp:270-274`). **Fix:** `(bestScore>1e-6)? jlimit((bestScore-meanScore)/bestScore) : 0.0`. **Test:** `KeyDetectorTests` „Amplitude 1e-9 → found false“.

### N8 — `StyleIO` schreibt `version`, prüft sie nie beim Laden (`src\core\StyleIO.cpp:90,112-139`). **Fix:** `if (version > kSchemaVersion) return nullopt` (+ `PresetInfo::schemaVersion` analog, M-N9). **Test:** `StyleIOTests` „version=2 → nullopt“.

### N9 — `PresetInfo::schemaVersion` wird geschrieben, nirgends validiert (`src\core\PresetIO.cpp:34-66,422-489`; `readHeader` liest kein `version`). **Fix:** `fromValueTree` nach `readHeader` `version > schemaVersion` → Warn/Ablehnung. **Test:** `PresetIOTests` „version=99 → Warnung“.

### N10 — `AnalysisJob::waitForCompletion` blockiert ggf. unendlich (`src\library\analysis\AnalysisJob.cpp:74-87,118-124`): `waitForThreadToExit(-1)`, Cancel nur zwischen Tasks. Hängender WAV-Reader (NAS) hält Message-Thread im Destruktor. **Fix:** `waitForCompletion(timeoutMs)`, `cancel(); if (!waitForThreadToExit(2000)) stopThread(500); waitForThreadToExit(-1);`; Analyser-Schnittstelle um `shouldAbort` erweitern. **Test:** `AnalysisJobTests` „sleep-Analyser → Destruktor-Zeit begrenzt“.

### N11 — `UserStyles` doppelte ids + Reihenbruch nach addOrReplace (`src\library\UserStyles.cpp:23-55,57-81`): scan dedupliziert nicht, addOrReplace sortiert nicht. **Fix:** scan `if (find(id)==nullptr) push`; `sortItems()`-Helfer nach addOrReplace. **Test:** `StyleIOTests` „zwei Dateien gleiche id → scan()==1; Liste sortiert“.

### N12 — `Convolver` `deleteEngines()` deklariert, nie definiert (`src\fx\modules\ConvolverModule.h:156`): Link-Fehler bei jedem künftigen Aufrufer (z. B. IR-Entladen aus H9). **Fix:** implementieren (`convolutionA.reset(); ... bKernelLoaded=false; reportedLatency=0;`) und im Leerpfad nutzen, **oder** Deklaration löschen.

### N13 — DynamicEq `reset()` schreibt `sidechainBuffer` vom Message-Thread (`src\fx\modules\DynamicEqModule.cpp:176`), `setSidechainBuffer` (Audio) auch → Race. **Fix:** `std::atomic<...>` relaxed, oder Vertrag „nur bei suspendiertem Audio“ als Assert/Doku. **Test:** `SidechainTests` bleibt grün.

### N14 — Convolver Start-Crop nahe/über IR-Ende kommentarlos verworfen (`src\fx\modules\ConvolverModule.cpp:381-396`, Spec §3.2): `remaining<=0` → `return` lässt IR komplett; Parameter springt an Anfang zurück. **Fix:** bei `remaining<=0` `processedIrLength=0` (leerer Kernel) statt still; Guard in `rebuildKernel`. **Test:** `ConvolverModuleTests` „envStart>IR-Dauer“.

### N15 — DynamicEq verlinktes Band übernimmt W-Ratio nicht (`src\fx\modules\DynamicEqModule.cpp:643-651`, Spec §3.2). **Fix:** `effRatio = (band.split!=0)? band.ratio : wideRatio` bei `split==0`. **Oder** Spec berichtigen. **Test:** `DynamicEqModuleTests` „verlinktes Band, W-Ratio 20 / Band-Ratio 2 → folgt 20“. **Sicherheit:** musikalische Intention aus Repo nicht ableitbar.

### N16 — DynamicEq Dry-Tap vor den Eingangsfiltern (Spec verlangt danach; `src\fx\modules\DynamicEqModule.cpp:440-445`, Spec §3). Bei `dryMix>0`/`delta=1` mit aktivem HP enthält Dry-Tiefbass. **Fix:** Trockenabgriff nach HP/LP (Sampleschleife ~:572). **Oder** Spec, wenn Code gewollt. **Test:** `DynamicEqModuleTests` „HP+dryMix50“.

### N17 — `MultibandView.h:16` „Latenz ändert sich dabei nicht“ faktisch falsch (siehe H4). **Fix:** Doku nachziehen oder Latenz-Nachmeldung (H4) implementieren.

### N18 — `FxFactory.h:17-22`/`.cpp:26-28` „alle neun Typen + PassThrough“ — real zehn echte Module; `FiltersModule.h:16` „PHASER 1..6“ vs. cpp 2..6; `bypassFilters` (`.h:91`, cpp:227 gesetzt) nie gelesen (tot). **Fix:** Kommentare auf „zehn“ ziehen, Phaser-Range korrigieren, `bypassFilters` entfernen/verwenden.

### N19 — Ketten-Aufbau ohne Modullimit: `FxChainProcessor::setChain` Obergrenze fehlt; Slots >7 haben keine Proxies (→ K2). **Fix:** Obergrenze + Doku (§ O10); hängt an K2. **Sicherheit:** Lead hat Limit-Stelle nicht vertieft (grep).

### N20 — StyleSidebar reserviert „CHAOS“-Label, malt es nie; Paint/Layout driften 2 px (`src\ui\StyleSidebar.cpp:352-359` vs. `376-403`). **Fix:** `g.drawText("CHAOS", area.removeFromTop(kGroupLabel),...)` + removeFromTop-Werte an `resized()` angleichen. **Test:** `StyleSidebarTests` Render-Pixel-Fall.

### N21 — `UiScaler` (ungenutzt im Baum): `setTransform`+`setSize`→Doppelskalierung; `isReadable` immer wahr (toter Schutz); Fractional-DPI (`getTotalContentScaleFactor`) fehlt (`src\ui\UiScaler.cpp:59-90`). **Fix:** genau ein Skalierungsmodell; `isReadable` gegen echte Minimalmaße; DPI einbeziehen. **Sicherheit:** latent (Doku `ui-brand.md` §7: „ungenutzt“).

### N22 — Doppelte Slot-Fabrik divergierend: `FxChainModel::makeSlot` (ohne `data`) vs. `PluginProcessor::makeDemoModule` (`data= ValueTree("Module")`) (`src\ui\FxChainModel.cpp:12-21` vs. `PluginProcessor.cpp:551-561`). **Fix:** gemeinsame `makeDefaultSlot(type)`, `data`-Semantik im Header festlegen. **Test:** `FxChainModelTests`/`FxDemoChainTests` XML-Dump-Gleichheit.

### N23 — FX-Strukturänderungen ohne Undo-Batching; FxPage-Status ohne Timeout (`src\ui\FxPage.cpp:191-225,402-415,230-236`; `beginStateEdit` nur für DEMO). **Fix:** `applyChainToProcessor` von `proc.beginStateEdit/endStateEdit` umschließen; `setStatus` mit `statusSetMs`+Timer-Timeout (Muster KickPage:1019-1026). **Test:** `UndoHistoryTests`/`FxPageTests`.

### N24 — MidSideEq-Editor verliert Werte außerhalb seines Anzeigebereichs (Datenkorruption). `src\ui\editors\MidSideEqView.cpp:14-17` (`kMinDb=-18/kMaxDb=18`, `kMinHz=20` — **verifiziert**, Modul erlaubt ±32 dB/10 Hz `MidSideEqModule.cpp:10-15`), `:281-285` `readBandsFromModule` clamped den **Cache**, `:291-320` `writeBandsToModule` schreibt clamp-Cache zurück. Preset-Band `g=-25` wird bei irgendeiner Änderung an anderem Band dauerhaft auf −18 verstümmelt. **Fix:** `readBandsFromModule` roh übernehmen (`node.gain = readDoubleProperty(...)` ohne `jlimit`), erst in `paintGraph`/`yForGain`/`mouseDrag` lokal klemmen. **Test:** `StructureViewTests` „fremde Bandwerte bleiben nach Rad-Drag erhalten“. **Sicherheit:** eigenverifiziert.

### N25 — Graph-Drag ohne Griff-Offset: Knoten springt beim ersten Drag unter Cursor (`MidSideEqView.cpp:558-559`, `DynamicEqView.cpp:276/302-309`, `KickShaperView.cpp:362/313-314`; mouseDown ruft teils sofort mouseDrag). **Fix:** Grab-Offset (`dragOffX/Y = pos - event`) bei Down merken, Drag `frequencyForX(event.x+dragOffX)`; Down darf nicht sofort Drag auslösen. **Test:** `StructureViewTests` „Down 12 px neben Mitte, kleiner Drag → <2 px Sprung“.

### N26 — Kein Undo-Checkpoint für Kurven-/Band-Bearbeitung (`MidSideEqView.cpp:314-317,536-539`, `KickShaperView.cpp:137-141`, `ConvolverView.cpp:239-243`): `module->setState`+`writeBackModuleStates` ohne `beginStateEdit/endStateEdit`; Strg+Klick-Löschung unwiderruflich. **Fix:** `proc.beginStateEdit(...)` vor Struktur-/Drag-Start, `endStateEdit()` bei mouseUp (eine Geste=ein Schritt). **Test:** `StructureViewTests` „Band löschen → undo() stellt wieder her“.

### N27 — Editoren erkennen Ketten-Austausch durch den Host nicht (veraltete Anzeige bis Tabwechsel). `DynamicEqView.cpp:117-124`/`MultibandView.cpp:88-96` ohne `hasModule()`/Typ-Guard (Vergleich `MidSideEqView.cpp:456-460` korrekt). Nach externem `setFxChain` malen falsche Typen volle Kurven bei 0-Werten. **Fix:** Typ-Guard (`moduleAs<...>()==nullptr → return`) in `paintContent`; Processor→Editor-Change-Signal (`sendChangeMessage` in `applyState` → `fxPageComponent->syncFromProcessor()`). **Test:** `StructureViewTests`.

### N28 — DynamicEqView HP/LP-Kanten überall im Rechteck greifbar (`src\ui\editors\DynamicEqView.cpp:280-293`): Kanten-Zweige prüfen kein `graph.contains`, Titel/Footer-Klick in x-Nähe setzt HP/LP. **Fix:** Gate `if (!graph.expanded(0,12).contains(position)) return;` + Grab-Offset. **Test:** `StructureViewTests` „Klick Titel ändert hpFreq nicht“.

### N29 — Library-Overlay „DOPPELKLICK: LADEN“ nie verdrahtet (`src\ui\overlays\LibraryOverlay.cpp:85-86`; `onItemActivated` nirgends gesetzt — **verifiziert** per grep: nur `LibraryOverlay.cpp`/`.h`). Preset-Doppelklick tut nichts. **Fix:** in `PluginEditor::openLibrary` (~:228 vor push) `overlay->onItemActivated = [this](payload){ ...applyState/loadPreset...; pop(); }`. **Test:** `LibraryOverlayTests` „Doppelklick feuert onItemActivated“. **Sicherheit:** eigenverifiziert.

### N30 — SettingsOverlay Zeilen nicht editierbar, Prefs nie gespeichert (`src\ui\overlays\SettingsOverlay.cpp:66-73,222-235`; `setRowValue` **verifiziert** ohne Aufrufer, `Prefs::save()` nur Definition). Kein Schalter überlebt die Session, `prefs.json` nie geschrieben. **Fix:** `mouseDown` Zeilen-Treffer→bool-Toggle→`setRowValue`; `setRowValue` ruft `prefs.set()+prefs.save()`, oder `PluginEditor` `prefs->save()` in `OverlayHost::onAllClosed`. **Test:** `PrefsTests` + UI-Fall. **Sicherheit:** eigenverifiziert.

### N31 — PresetManagerOverlay Liste ohne Scrollen (`src\ui\overlays\PresetManagerOverlay.cpp:473-494,519-524`): `break` verwirft Zeilen jenseits Höhe; >~20 Presets unerreichbar; ↑/↓ wählt unsichtbar. **Fix:** `firstVisible`-Scroll-Versatz + `scrollWheelHandler`/`Scrollbar`, oder auf `Viewport`/`ListBox` wie LibraryOverlay umstellen. **Test:** `PresetManagerTests` „40 Presets → letzte Zeile sichtbar nach selectRow(39)“.

### N32 — PresetManagerRename mit leerem Feld überschreibt still auf „preset“ (`PresetManagerOverlay.cpp:442-448` + `sanitiseName`→"preset"). **Fix:** `activateRename` vorab `if (nameEditor.getText().trim().isEmpty()) { setStatus("Name fehlt.",true); return; }`. **Test:** `PresetManagerTests` „leerer Name → Datei unverändert“.

### N33 — OverlayHost kein Fokus-Trap (`src\ui\overlays\DialogHost.cpp:38-55,138-148`): TAB wandert in abgedunkelte Seite; Leertaste löst deren Aktionen (z. B. demoButton) bei offenem Overlay. **Fix:** in `OverlayHost::focusMoved` prüfen `isDescendantOf(this)`, sonst `grabKeyboardFocus()` zurück; `keyPressed` Tab-Rotation. **Test:** `DialogHostTests`. **Sicherheit:** unsicher, finales TAB-Durchreichen JUCE-versionsabhängig; fehlender Trap belegt.

### N34 — ConvolverView IR-Scan blockiert UI-Thread (`src\ui\editors\ConvolverView.cpp:38-49`; `impulseLibrary.scan()` im Ctor, rekursiv + Reader je Datei, bei jedem `rebuildCards()`). **Fix:** Scan aus Ctor, gecacht in shared `ImpulseLibrary` im Processor oder `AsyncFunctionCall`+`callAsync`-Update. **Test:** `StructureViewTests` „scan()-Zähler==1/Session“.

### N35 — ConvolverView `fileChooser`-Callback capturet `this`, Deklaration **vor** abhängigen Members (`ConvolverView.cpp:158-184`; `ConvolverView.h:89-96` **verifiziert** `fileChooser` vor `impulseLibrary`/`irList`): `~FileChooser` ruft Callback synchron während abhängige Members schon tot → UAF bei Editor-Zerstor bei offenem IR-Dialog. **Fix:** `SafePointer` im Lambda + `fileChooser` **nach** allen abhängigen Members deklarieren. **Sicherheit:** Teil von N34/H14; eigenverifiziert.

### N36 — Jeder Drag-Schritt schreibt kompletten Ketten-Zustand (`MidSideEqView.cpp:561/314-319`, `KickShaperView.cpp:317`, `ConvolverView.cpp:422` → `writeBackModuleStates()` O(n) pro Mausbewegung). **Fix:** Writeback auf `mouseUp` (dirty-Flag). **Test:** `CpuProfileTests` „50 mouseDrag → 1 writeBack“.

### N37 — Alle Editoren/Overlays ohne Accessibility-API (`src\ui\editors\*.cpp`, `overlays\*.cpp`; grep `setAccessibility|AccessibilityHandler` → 0). **Fix:** je View `getAccessibilityHandler()` (`slider`/`group`), `ValueInterface`; Overlays `setTitle`/Enter-Aktivierung. **Test:** `AccessibilityTests`. **Sicherheit:** eigenverifiziert (grep).

### N38 — Nicht-ASCII in Quelltext-Kommentaren ohne `/utf-8` (`KickRenderer.h`, `KickAssembler.*`, `WsolaStretcher.h`, `FxChainModel.h`, `FxPage.h`, `SlotCard.cpp`, `MidSideEqView.*`, `DynamicEqView.h:14-15`, `MultibandView.h:13-15`, `ConvolverModule.h`, `MidSideEqModule.cpp` u. a.; `CMakeLists.txt:309` setzt kein `/utf-8`). **Verifiziert:** alle `"`-String-**Literale** sind ASCII (grep über `src/**` ohne Treffer auf Umlaute in Literalen — Regel eingehalten); nur Kommentare enthalten `…`, `±`, `—`, Umlaute. MSVC ohne `/utf-8` → C4819-Risiko. **Fix (beides):** `target_compile_options(... /utf-8)` in `CMakeLists.txt:309` **und** `tests/CMakeLists.txt:181`, oder Nicht-ASCII in Kommentaren transliterieren. **Sicherheit:** eigenverifiziert.

### N39 — Doku-Konvention `paramIndexFor` deklariert, nie definiert/verwendet (`src\ui\ModuleCard.h:80`; **verifiziert** grep → einzige Stelle). **Fix:** Deklaration löschen oder definieren.

### N40 — `ModuleCard.h` paramIndexFor + `README`-Undo-Widerspruch (siehe D2).

### N41 — CI: kein `/utf-8` im Workflow, Build-Flags vs. lokal; FetchContent `_extern/JUCE`-Cache-Kopplung; Standalone-EXE-Artefaktname `Bass Forge Kick Architect.exe` wird in `dist` per `Copy-Item -Recurse` übernommen (Leerpfad). `.github\workflows\build.yml` prüft keine Warnfreiheit `/W4` wie lokal. **Fix:** `/utf-8` global setzen (N38), Warnflag-Parität lokal↔CI dokumentieren. **Sicherheit:** Lead-Teilverifikation (Workflow gelesen).

### N42 — `release\SHA256SUMS.txt` führt eine lose Standalone-`Bass Forge Kick Architect.exe` (`d3d388b4…`), die im `release\`-Ordner **nicht** existiert (nur das ZIP + SHA256SUMS sind da; `release/` ist gitignored). **Verifiziert:** `Get-FileHash`-Abgleich: ZIP-Hash stimmt, die zweite Zeile referenziert eine Datei, die nicht ausgeliefert wird. **Fix:** `package-release.ps1:100-106` soll nur Dateien summieren, die tatsächlich im `release\` landen (ZIP), **oder** die Exe ebenfalls dorthin kopieren; andernfalls Zeile entfernen. **Sicherheit:** eigenverifiziert.

### N43 — 75 leere `*.tmpdir`-Verzeichnisse (Editier-Reste) im Baum; `.gitignore`-Lücke (Baumhygiene). **Verifiziert:** alle 75 sind **leere Verzeichnisse**; `git status` zeigt sie **nicht** (Git tracked keine Verzeichnisse, nur Dateien — keine Commit-Verschmutzung im jetzigen Zustand), aber `git ls-files -o --directory` führt sie als untracked. Kein Muster in `.gitignore`, das sie fängt. **Fix:** `.gitignore` ergänze `*.tmpdir/`, damit sie (und später evtl. abgelegter Inhalt) nie in den Index rutschen; Reste optional aufräumen. **Sicherheit:** eigenverifiziert.

### N44 — Doku-Testzahl veraltet: `README.md:114` „504 Testfälle / 540.847 Assertions Debug, 439 Release“ widerspricht gemessenem Stand **533 / 540.929** (Debug **und** Release, hier verifiziert) und `docs\HANDOFF.md:4`/`docs\PROGRESS.md:50`. **Fix:** README Zeile 114-116 auf 533/540.929 aktualisieren (oder „≥ Debug; Zahlen siehe PROGRESS“). **Sicherheit:** eigenverifiziert (Testsuite gelaufen).

### D2 — README-Widerspruch Undo-Status (`README.md:33-34` sagt „Undo-Historie als Baustein“, `:58` sagt „Undo … noch nicht verdrahtet“). **Verifiziert:** Undo **ist** verdrahtet (`PluginEditor.cpp:415-438` Strg+Z, `loadPreset` klammert), aber die Klammerung deckt nicht alle Edits (siehe K1b). **Fix:** README:58 → „Undo ist in Prozessor/Editor verdrahtet, Suspen-Klammerung deckt noch nicht alle Edits ab (K1b)“. **Sicherheit:** eigenverifiziert.

### D1 — KEEP-PITCH-Doku falsch (README:25-27, RELEASE-NOTES:40-42 behaupten KEEP-PITCH-Puffer wirksam; siehe H1). **Fix:** Doku auf „Vorgerenderter Puffer getestet, aber im Produktionspfad noch nicht angeschlossen (H1)“ ziehen, bis H1 gelöst. **Sicherheit:** eigenverifiziert (grep setPreRendered + README gelesen).

### D3 — `docs\HANDOFF.md` (Feature-Handoff) verweist auf Commit `e9c8ab9`/„4 Overlays“/„UiScaler ungenutzt“ und ist teils älter als HEAD `e42ecd0`; Abschnitt „Was offen“ ist konsistent mit diesem Audit, enthält aber keine Threading-/K1-Liste. **Fix:** nach Behebung von K1-K3/H-Liste `docs\HANDOFF.md` um „bekannte technische Defekte → dieses Audit-Dokument“ ergänzen; Commit-Hash/Standalone-Installationsstand (Zeile 31 „12:24“) auffrischen. **Sicherheit:** Lead-Vergleich (README/HANDOFF/PROGRESS gelesen).

---

## 5 · Zusammenfassung

| Schwere | Anzahl (konsolidiert) |
|---|---|
| KRITISCH | 3 Funde (K1 [3 Unterfälle], K2, K3) |
| HOCH | 18 (H1-H6, H8-H12, H14-H21; H7≡K1c) |
| MITTEL | 26 (M1-M28 ohne als N geführte) |
| NIEDRIG/Doku | 26 (N1-N44-Auszug + D1-D3) |

**Schwerpunkte:** (a) Audio-Thread-Sicherheit — ein systematischer Fehler
(`suspendProcessing` wird an mehreren Integrationsstellen nicht gesetzt; K1), der
sich über Engine, FX-Kette, Editor und Undo erstreckt. (b) Die FX-Proxy-Parameter
sind eine leere Hülse (K2) — Host-Automation ist nach außen blind. (c) Several
stille Datenverlust-/Korruptionspfade: KEEP PITCH (H1), String-Preset-Zahlen (H11),
Align-Roundtrip (H20), Modellüberschreibung (H12), Editor-Clamp (N24),
SampleCache (M27). (d) Numerous NaN/0-division/Non-Atomizität-Extremwertlöcher in
der DSP.

**Was die Testsuite nicht fängt (warum alles grün ist):** Die Suite testet
Single-Thread-Funktionalität und glatte Werte; sie prüft kein
Concurrency/Marshalling, keine Host-/DAW-Routing-Varianten, keine korrupten/
zukünftigen Preset-Bäume mit String-Zahlen/unbekannten IDs/Schema-Vorversionen,
keine NaN-/Extrem-/Mono-Eingaben an vielen Modulen, keine Template-Geometrie von
WSOLA, keine Referenz-Preset-Bereiche (dist.mode 12, ott.time 116,7), keine
Preset-Namens-Kollisionen im Sample-Cache und keinen Byte-Parity gegen Referenz-
Presets. Genau diese Lücken füllen die „Verifizieren“-Tests dieses Dokuments.

---

## 6 · Anhang A — Geprüfte und **verworfene** Lane-Meldungen (Falschmeldungen)

1. **PresetIO `read()` = useMemoryMappedBuffer** (Lane core, Teil M26): Nach
   JUCE-8.0.7-Signaturprüfung **falsch**. Die `AudioBuffer<float>*`-Überladung hat
   `(..., bool useReaderLeftChan, bool useReaderRightChan)`; der übergebene Wert
   `numChannels>1` liegt auf `useReaderRightChan` (Mono→links nur), was harmlos/intendiert
   ist, weil `SampleVoice` auf beide Zielkanäle verteilt. **Kein Bug.** (Der andere
   M26-Teil „Limit zu spät geprüft“ bleibt als Bug bestehen.)
2. **`samples()`-„Der Verweis überlebt die Sperre bewusst“ als korrekt** (Lane
   library): Nach Nachlesen **tatsächlich UAF-Risiko** (H16) — die Behauptung des
   Autors, der Leser halte den alten Stand, ist im Code nicht erfüllt. Kein Verwerfen,
   aber Schwere auf HOCH-latent (kein aktiver Rufer heute) gesetzt.

Zwei weitere Lane-Formulierungen (Distortion-Klassenname `DistibandModule` in einem
Codezitat; „439 Release“ alt) waren Tipp-/Dokufehler, keine Funde.

---

## 7 · Anhang B — Was ausdrücklich NICHT gemeldet wurde (kein Bug)

- `ParameterRegistry`-Indexgeometrie: 240 Slot + 12 Global + 112 FX = **364**,
  keine ID-Kollisionen, `slotIndexStart`/`forSlot` konsistent, stretch-Potenzkurve
  reproduziert Referenzdefault, `root_note`/`pitch`-Mitte/`master_vol` getrennt —
  Spec §8.1-8.4 **erfüllt** (core-Lane Verifikation).
- `UndoHistory` 50er-Grenze exakt, keine Off-by-one, `endEdit` ohne `beginEdit`
  no-op; `redoStack` wächst nie über undo-Tiefe.
- `Prefs`-JSON: korrupte Datei wird abgewiesen ohne Defaults halb zu überschreiben;
  kein Pfad-Injektions-Vektor.
- `StyleIO`-Roundtrip (Text↔Attribut) korrekt; `OnsetDetector` grenzfall-sauber
  (Divisionen ≥1, `sampleRate>0`-Guard, NaN→found=false).
- `RandomizerEngine` erfüllt Spec §3.10 (mt19937_64, 53-Bit, keine std-Distributionen,
  `parseRuleCode`-Klemmung, keine Modulo-0-Pfade) — **vorbildhaft**, siehe M22.
- `ImpulseLibrary`/`AnalysisCache`-Last: 0-byte/corrupt WAV → Reader nullptr,
  Entry mit seconds 0 (graceful).
- Version-Konsistenz: `Version::get()` = `BFKA_VERSION_STRING` = CMake `0.1.0` =
  README = ISS `MyAppVersion` — konsistent.
- Keine `TODO`/`FIXME` ohne Ticket im gesamten `src` (grep leer); offene Punkte sind
  sauber als Spec-OOx dokumentiert.
- Alle `src`-String-**Literale** ASCII; alle Dateien LF/UTF-8 ohne BOM (Regeln
  eingehalten; nur Kommentare enthalten Nicht-ASCII → N38).

---

*Ende des Audit-Handoffs. Keine Projektdatei wurde durch das Audit verändert.*
