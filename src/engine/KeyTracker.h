#pragma once

// B-120: KEY TRACK - Noten zu Transposition, Oktav-Angleich der Parts.

#include "core/KickState.h"

namespace bfka
{

/**
 * KEY TRACK (Ticket B-120): rechnet aus der gespielten MIDI-Note die
 * Transposition fuer jeden Part.
 *
 * Regel: Jeder Part wird so verschoben, dass sein eigener Grundton auf dem
 * gespielten Grundton liegt. Der Weg wird als kuerzeste Verschiebung
 * gewaehlt (Ergebnis immer in [-6, +6] Halbtoenen); die Oktave wird
 * angeglichen, damit Rumble-Parts nicht in unspielbare Lagen rutschen.
 */
class KeyTracker
{
public:
    /** Kuerzeste Transposition von `fromRoot` nach `toRoot` in Halbtoenen (-6..+6). */
    static int shortestTransposition (int fromRoot, int toRoot) noexcept;

    /** MIDI-Note -> Grundton 0..11 (C=0). */
    static int rootForNote (int midiNote) noexcept;

    /** MIDI-Note -> Oktave (60 = 4). */
    static int octaveForNote (int midiNote) noexcept;

    /** Transposition fuer einen Part mit `partRoot`, inkl. Oktav-Angleich. */
    static int transpositionForPart (int partRoot, int playedNote, Role role) noexcept;

    /**
     * Grundton, von dem aus ein Slot transponiert wird (N2, Phase 1), je nach
     * KEY-Chip-Modus des Zustands: X (off) -> -1; FIX mit festem Grundton ->
     * dieser; sonst (AUTO, FIX ohne Grundton) der erkannte Sample-Grundton des
     * Slots. -1 = unbekannt.
     */
    static int effectiveSlotRoot (const KickState& state, int slot) noexcept;

    /**
     * Transposition in Halbtoenen, die der Slot fuer die gespielte Note
     * zusaetzlich zu seinem Pitch-Regler bekommt (N2, Phase 1). Frei von
     * Nebenwirkungen: schreibt nichts in den Zustand. 0, wenn der Slot nicht
     * KEY-TRACK-gefuehrt ist, kein Grundton bekannt ist oder `note` ungueltig
     * (< 0) ist. Sonst `transpositionForPart()`: kuerzester Weg in [-6, +6],
     * Oktav-Angleich ausser bei PUNCH/CLICK.
     */
    static double offsetSemitones (const KickState& state, int slot, int note) noexcept;

    /** Wirksamer Pitch = Nutzer-Regler `lN_pitch` (Halbtoene) + `offsetSemitones()`. */
    static double effectivePitchSemitones (const KickState& state, int slot, int note);

    /**
     * VERALTET (N2): ueberschreibt `lN_pitch` und nimmt C als Referenzgrundton;
     * das zerstoert Nutzerwerte und Presets. Nur noch fuer die bestehenden Tests
     * erhalten - neuer Code nutzt `offsetSemitones()` /
     * `effectivePitchSemitones()` (additiv, Regler bleibt unberuehrt).
     * Setzt `lN_pitch` aller KEY-TRACK-Parts passend zur gespielten Note.
     */
    static int applyToState (KickState& state, int playedNote);

    /** VERALTET (siehe oben). Nur fuer Slots mit `isKeyTracked() == true`. */
    static int applyToState (KickState& state, int playedNote, bool onlyTracked);
};

} // namespace bfka
