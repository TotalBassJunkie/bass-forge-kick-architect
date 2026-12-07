# IMPLEMENTATION_PLAN — Audit-Behebung (Quelle: docs/AUDIT-HANDOFF-2026-11-18.md)

Regeln fuer jede Phase: String-Literale nur ASCII, LF/UTF-8 ohne BOM, neue Dateien in
`CMakeLists.txt` und `tests/CMakeLists.txt`, Build nur unter `C:\bfka-build`, pro Fix ein
Test, kein Test loeschen. Ein Commit je Phase, danach Push auf `origin/main`.

## Phase 0 — Vorarbeit sichern
Goal: bereits gebaute Fixes K1, K2, K3, H11, H18-H21 committen.
Success Criteria: Debug-Suite gruen.
Tests: BFKA_Tests.exe Debug.
Status: Complete (542 Testfaelle gruen)

## Phase A — K1-Reste + Review
Goal: alle Engine-/Ketten-Mutationen vom Message-Thread einheitlich ueber den Wachter
geklammert; keine rohen suspendProcessing(true/false) mehr, die verschachtelt zu frueh
freigeben; PluginEditor onPresetActivated, triggerKick, KickShaperView abgedeckt.
Success Criteria: grep zeigt keine ungeschuetzten Aufrufer; Threading-Test vorhanden.
Tests: RobustnessTests [plugin][threading].
Status: Complete (545 Testfaelle gruen)

## Phase B — HOCH-DSP
Goal: H1, H3, H4, H5, H6, H8, H9, H10.
Success Criteria: je Fund ein Verifizieren-Test aus dem Audit.
Tests: PitchStretchTests, Multiband/Filters/Distortion/DynamicEq/Convolver-Tests.
Status: Complete (555 Testfaelle gruen)

## Phase C — HOCH-UI/Library
Goal: H12, H13, H14, H15, H16, H17.
Success Criteria: je Fund ein Test.
Tests: FxPageTests, SidechainTests, SampleLibraryTests.
Status: Complete (561 Testfaelle gruen)

## Phase D — MITTEL
Goal: M1-M28.
Status: Complete (588 Testfaelle gruen; M21 kein Bug, M20 Chip gesperrt bis N2)

## Phase E — NIEDRIG / Doku
Goal: N1-N44, D1-D3.
Status: Complete (631 Testfaelle gruen, Debug + Release; N15/N16 nach Nutzerentscheid auf Spec gezogen, N21/N37 behoben)
