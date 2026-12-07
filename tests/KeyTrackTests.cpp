#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "engine/KeyTracker.h"
#include "core/KickState.h"
#include "core/ParameterRegistry.h"

// B-120: KEY TRACK - Noten zu Transposition, Oktav-Angleich der Parts.

using namespace bfka;
using Catch::Matchers::WithinAbs;

TEST_CASE ("KeyTrack: kuerzeste Transposition", "[engine][keytrack]")
{
    REQUIRE (KeyTracker::shortestTransposition (0, 7) == -5);
    REQUIRE (KeyTracker::shortestTransposition (0, 5) == 5);
    REQUIRE (KeyTracker::shortestTransposition (0, 6) == 6);
    REQUIRE (KeyTracker::shortestTransposition (9, 0) == 3);
}

TEST_CASE ("KeyTrack: Noten zu Grundton und Oktave", "[engine][keytrack]")
{
    REQUIRE (KeyTracker::rootForNote (60) == 0);
    REQUIRE (KeyTracker::rootForNote (69) == 9);
    REQUIRE (KeyTracker::octaveForNote (60) == 4);
}

TEST_CASE ("KeyTrack: Oktav-Angleich haelt Rumble spielbar", "[engine][keytrack]")
{
    REQUIRE (KeyTracker::transpositionForPart (0, 69, Role::rumble) >= -24);
    REQUIRE (KeyTracker::transpositionForPart (0, 69, Role::rumble) <= 24);
}

TEST_CASE ("KeyTrack: applyToState setzt Pitch-Parameter", "[engine][keytrack]")
{
    KickState s;
    s.setRole (0, Role::crunch);
    KeyTracker::applyToState (s, 69);

    const float n = s.getParam ("l0_pitch");
    REQUIRE (n >= 0.0f);
    REQUIRE (n <= 1.0f);

    // Hinweis: Das Ticket erwartete hier 9.0. Die kuerzeste Verschiebung von
    // C (0) nach A (9) ist aber -3 Halbtoene (kurzer Weg nach unten), und die
    // Oktav-Lage von 69 - 3 = 66 liegt bereits im Fenster [24, 84]. Deshalb
    // prueft der Test den tatsaechlichen Algorithmus (-3), nicht die 9 aus dem
    // Ticket-Text; Kuerzeste-Transposition-Test oben bleibt unveraendert.
    REQUIRE_THAT (n * 48.0 - 24.0, WithinAbs (-3.0, 0.6));
}

// ---------------------------------------------------------------------------
// N2, Phase 1: Datenmodell (Sample-Grundton) und additive Transposition
// ---------------------------------------------------------------------------

TEST_CASE ("KeyTrack: Sample-Grundton ueberlebt Zustand speichern/laden", "[engine][keytrack][state]")
{
    KickState s;

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
        REQUIRE (s.getSampleRoot (slot) == -1);   // Werkswert

    s.setSampleRoot (3, 9);
    s.setSampleRoot (5, 14);   // wird auf 11 geklemmt
    s.setKeyMode (1);
    s.setKeyFixedRoot (7);

    REQUIRE (s.getSampleRoot (5) == 11);
    REQUIRE (s.getSampleRoot (-1) == -1);
    REQUIRE (s.getSampleRoot (KickState::kNumSlots) == -1);

    juce::String error;
    const auto restored = KickState::fromValueTree (s.toValueTree(), error);
    REQUIRE (restored.has_value());
    REQUIRE (restored->getSampleRoot (3) == 9);
    REQUIRE (restored->getSampleRoot (5) == 11);
    REQUIRE (restored->getSampleRoot (0) == -1);
    REQUIRE (restored->getKeyMode() == 1);
    REQUIRE (restored->getKeyFixedRoot() == 7);

    // clearSample nimmt den Grundton mit.
    s.setSample (3, SampleRef { "a.wav", {}, "a.wav", "punch" });
    s.clearSample (3);
    REQUIRE (s.getSampleRoot (3) == -1);
}

TEST_CASE ("KeyTrack: alter Zustand ohne Grundton liefert -1", "[engine][keytrack][state]")
{
    KickState s;
    s.setSampleRoot (2, 4);
    s.setKeyMode (2);

    auto tree = s.toValueTree();

    // Zustand aus der Zeit vor N2: weder Slot-Grundton noch KEY-Modus.
    tree.removeProperty ("keyMode", nullptr);
    tree.removeProperty ("keyFixedRoot", nullptr);

    auto slots = tree.getChildWithName ("Slots");
    REQUIRE (slots.isValid());

    for (int i = 0; i < slots.getNumChildren(); ++i)
        slots.getChild (i).removeProperty ("sampleRoot", nullptr);

    juce::String error;
    const auto restored = KickState::fromValueTree (tree, error);
    REQUIRE (restored.has_value());

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
        REQUIRE (restored->getSampleRoot (slot) == -1);

    REQUIRE (restored->getKeyMode() == 0);        // AUTO
    REQUIRE (restored->getKeyFixedRoot() == -1);
}

TEST_CASE ("KeyTrack: offsetSemitones je Note und Grundton", "[engine][keytrack]")
{
    KickState s;
    s.setKeyTracked (0, true);
    s.setSampleRoot (0, 0);          // C
    s.setRole (0, Role::rumble);

    // C -> A (69): kuerzester Weg -3, Lage 66 liegt im Fenster.
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 69), WithinAbs (-3.0, 1e-9));
    // C -> C: keine Verschiebung.
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 60), WithinAbs (0.0, 1e-9));
    // C -> F (65): +5.
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 65), WithinAbs (5.0, 1e-9));

    // Anderer Grundton: G (7) -> C (60) ist +5.
    s.setSampleRoot (0, 7);
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 60), WithinAbs (5.0, 1e-9));

    // Oktav-Angleich: C0 (12) liegt unter dem Fenster -> eine Oktave hoch.
    s.setSampleRoot (0, 0);
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 12), WithinAbs (12.0, 1e-9));

    // E7 (100): 100 + 4 ueberschreitet 84 -> zwei Oktaven runter (-20) ...
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 100), WithinAbs (-20.0, 1e-9));

    // ... ausser bei PUNCH, der in seiner Lage bleibt (+4).
    s.setRole (0, Role::punch);
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 100), WithinAbs (4.0, 1e-9));
}

TEST_CASE ("KeyTrack: offsetSemitones ist 0 ohne Tracking, ohne Grundton, bei X", "[engine][keytrack]")
{
    KickState s;
    s.setSampleRoot (0, 0);
    s.setSampleRoot (1, -1);
    s.setKeyTracked (1, true);

    // Slot 0 hat einen Grundton, ist aber nicht KEY-TRACK-gefuehrt.
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 69), WithinAbs (0.0, 1e-9));

    // Slot 1 ist gefuehrt, aber der Grundton ist unbekannt.
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 1, 69), WithinAbs (0.0, 1e-9));

    // Ungueltige Eingaben.
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, -1, 69), WithinAbs (0.0, 1e-9));
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, KickState::kNumSlots, 69), WithinAbs (0.0, 1e-9));

    // Modus X (off) sperrt alles, auch mit bekanntem Grundton.
    s.setKeyTracked (0, true);
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 69), WithinAbs (-3.0, 1e-9));
    s.setKeyMode (2);
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 69), WithinAbs (0.0, 1e-9));
}

TEST_CASE ("KeyTrack: FIX-Modus nutzt den festen Grundton", "[engine][keytrack]")
{
    KickState s;
    s.setKeyTracked (0, true);
    s.setKeyTracked (1, true);
    s.setSampleRoot (0, 0);
    s.setKeyMode (1);   // FIX

    // FIX ohne festen Grundton verhaelt sich wie KeyStateHolder: erkannter Wert.
    REQUIRE (KeyTracker::effectiveSlotRoot (s, 0) == 0);
    REQUIRE (KeyTracker::effectiveSlotRoot (s, 1) == -1);

    // Mit festem Grundton G (7) gilt er fuer alle gefuehrten Slots, auch fuer
    // Slot 1 ohne erkannten Grundton: G -> C (60) ist +5.
    s.setKeyFixedRoot (7);
    REQUIRE (KeyTracker::effectiveSlotRoot (s, 0) == 7);
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 60), WithinAbs (5.0, 1e-9));
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 1, 60), WithinAbs (5.0, 1e-9));
}

TEST_CASE ("KeyTrack: Nutzer-Pitch bleibt erhalten, Offset addiert sich", "[engine][keytrack]")
{
    KickState s;
    s.setKeyTracked (0, true);
    s.setSampleRoot (0, 0);
    s.setRole (0, Role::rumble);

    const auto* pitch = ParameterRegistry::get().find ("l0_pitch");
    REQUIRE (pitch != nullptr);

    const float userNormalised = pitch->toNormalised (5.0f);
    s.setParam ("l0_pitch", userNormalised);
    s.setDirty (false);

    // Offset C -> A = -3, Nutzer +5 -> wirksam +2.
    REQUIRE_THAT (KeyTracker::offsetSemitones (s, 0, 69), WithinAbs (-3.0, 1e-9));
    REQUIRE_THAT (KeyTracker::effectivePitchSemitones (s, 0, 69), WithinAbs (2.0, 1e-4));

    // Nichts im Zustand hat sich veraendert: Regler unberuehrt, nicht dirty.
    REQUIRE (s.getParam ("l0_pitch") == userNormalised);
    REQUIRE (! s.isDirty());

    // Ungefuehrter Slot: nur der Nutzerwert.
    s.setKeyTracked (0, false);
    REQUIRE_THAT (KeyTracker::effectivePitchSemitones (s, 0, 69), WithinAbs (5.0, 1e-4));
}

TEST_CASE ("KeyTrack: nur getrackte Slots", "[engine][keytrack]")
{
    KickState s;
    s.setKeyTracked (0, true);
    s.setKeyTracked (1, false);
    s.setParam ("l1_pitch", 0.5f);

    REQUIRE (KeyTracker::applyToState (s, 69, true) == 1);
    REQUIRE_THAT (s.getParam ("l1_pitch"), WithinAbs (0.5, 1e-6));
}
