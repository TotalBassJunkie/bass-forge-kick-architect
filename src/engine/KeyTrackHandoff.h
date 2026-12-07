#pragma once

// N2 (KEY TRACK, Phase 2): Uebergabe zwischen Message-Thread und Audio-Thread.
//
// Drei kleine, einzeln testbare Bausteine:
//   - KeyNoteMailbox:  Audio -> Message. Eine Note, ein Atomic, kein Allokieren.
//   - SlotKeyPlan:     unveraenderlicher "Plan" je Slot: Grundton, Rolle und eine
//                      Tabelle Offset -> vorgerenderter Puffer.
//   - KeyPlanHandoff:  Message -> Audio. Veroeffentlicht Plaene per Atomic-Zeiger
//                      und haelt sie so lange am Leben, bis der Audio-Thread sie
//                      sicher nicht mehr liest.

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/KickState.h"
#include "engine/PreRenderCache.h"

namespace bfka
{

/**
 * Audio -> Message: die zuletzt ausgeloeste Note.
 *
 * Ein einzelnes `std::atomic<uint32_t>` (Folgenummer << 8 | Note). Der Schreiber
 * ist der Audio-Thread (einziger Schreiber), der Leser der Message-Thread. Kein
 * Allokieren, keine Sperre, kein `triggerAsyncUpdate()`: der Message-Thread
 * fragt per Timer ab.
 */
class KeyNoteMailbox
{
public:
    static_assert (std::atomic<std::uint32_t>::is_always_lock_free,
                   "KeyNoteMailbox muss sperrfrei sein");

    /** Audio-Thread: veroeffentlicht eine Note (0..127). Wartefrei. */
    void publish (int note) noexcept
    {
        const auto current = state.load (std::memory_order_relaxed);
        const auto next    = (((current >> 8) + 1u) << 8) | (std::uint32_t) (note & 0x7f);
        state.store (next, std::memory_order_release);
    }

    /**
     * Message-Thread: liefert true, wenn seit `lastSeenSequence` eine neue Note
     * eintraf; schreibt dann Note und neue Folgenummer. Es zaehlt nur die
     * neueste Note (aeltere gehen bewusst verloren).
     */
    bool poll (int& note, std::uint32_t& lastSeenSequence) const noexcept
    {
        const auto value    = state.load (std::memory_order_acquire);
        const auto sequence = value >> 8;

        if (sequence == lastSeenSequence)
            return false;

        lastSeenSequence = sequence;
        note = (int) (value & 0x7fu);
        return true;
    }

    /** Anzahl der bisher veroeffentlichten Noten (Diagnose/Test). */
    std::uint32_t sequence() const noexcept { return state.load (std::memory_order_acquire) >> 8; }

private:
    std::atomic<std::uint32_t> state { 0 };
};

/** Ein Eintrag eines Plans: ein Offset (Halbtoene) und sein Puffer. */
struct KeyPlanEntry
{
    int    offset         = 0;     ///< KEY-TRACK-Offset in Halbtoenen
    double effectivePitch = 0.0;   ///< Nutzer-Pitch + Offset (geklemmt auf +-24)

    /** Vorgerenderter Puffer (KEEP PITCH). `nullptr` = Rohquelle mit Offset
        (REPITCH, oder wirksamer Pitch 0 und Stretch 1: dann ist nichts zu rendern). */
    std::shared_ptr<const PreRendered> data;
};

/**
 * Unveraenderlicher Plan eines KEY-TRACK-Slots.
 *
 * Wird auf dem Message-Thread gebaut und danach nie mehr veraendert; Aenderungen
 * sind ein neuer Plan (Copy-on-write). Der Audio-Thread liest ihn nur.
 */
struct SlotKeyPlan
{
    std::uint64_t serial = 0;           ///< eindeutig je Veroeffentlichung
    int           root   = -1;          ///< wirksamer Grundton 0..11 des Slots
    Role          role   = Role::none;
    bool          repitch = false;      ///< true: keine Puffer, nur Offset am Leseschritt
    bool          rawFallback = false;  ///< KEEP PITCH: bei fehlendem Eintrag Rohquelle mit Offset
                                        ///< spielen (richtige Tonhoehe, nur wenn Stretch == 1)
    std::vector<KeyPlanEntry> entries;  ///< nur KEEP PITCH: Offset -> Puffer

    /** Offset fuer eine Note; wie `KeyTracker::offsetSemitones()`. Allokationsfrei. */
    int offsetForNote (int note) const noexcept;

    /** Eintrag zu einem Offset oder `nullptr`. Allokationsfrei (lineare Suche, kleine Tabelle). */
    const KeyPlanEntry* find (int offset) const noexcept;
};

/**
 * Message -> Audio: veroeffentlicht Plaene je Slot und verwaltet ihre Lebensdauer.
 *
 * Besitz: der Handoff besitzt jeden Plan (`unique_ptr`) und damit ueber die
 * `shared_ptr` der Eintraege auch die Puffer. Der Audio-Thread haelt nur rohe
 * Zeiger.
 *
 * Lebensdauer-Regel: ein ersetzter Plan wandert in eine Warteliste und wird erst
 * freigegeben, wenn
 *   (a) der Audio-Thread nicht gerade in `processBlock()` ist (`inBlock == false`,
 *       gelesen NACH dem Veroeffentlichen des Nachfolgers: ein spaeter startender
 *       Block sieht nur den neuen Plan) ODER seit dem Ersetzen mindestens einen
 *       Block beendet hat (`epoch` groesser als der Stempel), UND
 *   (b) der Plan nicht als "in Benutzung" gemeldet ist (der Audio-Thread meldet
 *       beim Uebernehmen eines Eintrags `markInUse(slot, plan)`; die Stimme liest
 *       den Puffer bis zum naechsten Note-On weiter).
 * (a) schliesst das Fenster zwischen "Zeiger geladen" und "als benutzt gemeldet"
 * (dasselbe Note-On); (b) deckt die Zeit danach ab. Steht der Audio-Thread still
 * (Host ruft `processBlock()` nicht), greift (a) sofort: die Warteliste enthaelt
 * dann hoechstens den "in Benutzung" gemeldeten Plan je Slot.
 */
class KeyPlanHandoff
{
public:
    static constexpr int kNumSlots = 12;

    // --- Audio-Thread (allokationsfrei, ohne Sperre) -------------------------
    /** Aktuell veroeffentlichter Plan; `nullptr` = Slot ohne KEY TRACK. */
    const SlotKeyPlan* planFor (int slot) const noexcept
    {
        return plans[(std::size_t) slot].published.load (std::memory_order_acquire);
    }

    /** Meldet, dass die Stimme des Slots Puffer aus `plan` liest (nullptr = keinen mehr). */
    void markInUse (int slot, const SlotKeyPlan* plan) noexcept
    {
        plans[(std::size_t) slot].inUse.store (plan, std::memory_order_release);
    }

    /** Lebensdauer-Takt: ein Block des Audio-Threads ist zu Ende (nur aus dem Audio-Thread). */
    void advanceEpoch() noexcept { epoch.fetch_add (1, std::memory_order_acq_rel); }

    /** Der Audio-Thread betritt `processBlock()` (vor dem ersten Laden eines Plan-Zeigers). */
    void enterBlock() noexcept { inBlock.store (true, std::memory_order_seq_cst); }

    /** Der Audio-Thread verlaesst `processBlock()`; beendet auch eine Epoche. */
    void leaveBlock() noexcept
    {
        advanceEpoch();
        inBlock.store (false, std::memory_order_seq_cst);
    }

    // --- Message-Thread ---------------------------------------------------------
    /**
     * Veroeffentlicht einen neuen Plan (nullptr = KEY TRACK fuer den Slot aus).
     * Setzt `serial` und uebernimmt den Besitz; der alte Plan geht in die Warteliste.
     * @returns die vergebene Folgenummer (0 bei nullptr).
     */
    std::uint64_t publish (int slot, std::unique_ptr<SlotKeyPlan> plan);

    /** Gibt wartende Plaene frei, die der Audio-Thread nicht mehr lesen kann. */
    void collect();

    /** Der zuletzt veroeffentlichte Plan (Message-Thread, nur lesen). */
    const SlotKeyPlan* current (int slot) const noexcept
    {
        return plans[(std::size_t) slot].owner.get();
    }

    /** Wartende (ersetzte, noch nicht freigegebene) Plaene eines Slots (Diagnose/Test). */
    int numRetired (int slot) const noexcept
    {
        return (int) plans[(std::size_t) slot].retired.size();
    }

    std::uint64_t currentEpoch() const noexcept { return epoch.load (std::memory_order_acquire); }

private:
    struct Retired
    {
        std::unique_ptr<SlotKeyPlan> plan;
        std::uint64_t stamp = 0;
    };

    struct PerSlot
    {
        std::atomic<const SlotKeyPlan*> published { nullptr };
        std::atomic<const SlotKeyPlan*> inUse     { nullptr };
        std::unique_ptr<SlotKeyPlan>    owner;     ///< Message-Thread
        std::vector<Retired>            retired;   ///< Message-Thread
    };

    std::array<PerSlot, (std::size_t) kNumSlots> plans;
    std::atomic<std::uint64_t> epoch { 0 };
    std::atomic<bool> inBlock { false };
    std::uint64_t nextSerial = 1;   // Message-Thread
};

} // namespace bfka
