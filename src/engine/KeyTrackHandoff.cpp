#include "engine/KeyTrackHandoff.h"

#include <algorithm>
#include <utility>

#include "engine/KeyTracker.h"

namespace bfka
{

int SlotKeyPlan::offsetForNote (int note) const noexcept
{
    if (root < 0 || note < 0)
        return 0;

    return KeyTracker::transpositionForPart (root, note, role);
}

const KeyPlanEntry* SlotKeyPlan::find (int offset) const noexcept
{
    for (const auto& entry : entries)
        if (entry.offset == offset)
            return &entry;

    return nullptr;
}

std::uint64_t KeyPlanHandoff::publish (int slot, std::unique_ptr<SlotKeyPlan> plan)
{
    if (slot < 0 || slot >= kNumSlots)
        return 0;

    auto& per = plans[(std::size_t) slot];

    std::uint64_t serial = 0;

    if (plan != nullptr)
    {
        serial = nextSerial++;
        plan->serial = serial;
    }

    const SlotKeyPlan* raw = plan.get();

    auto old = std::move (per.owner);
    per.owner = std::move (plan);

    // Erst veroeffentlichen, dann den Stempel lesen: ein Block, der den alten
    // Zeiger schon geladen hat, beendet sich erst nach diesem Stempel.
    per.published.store (raw, std::memory_order_seq_cst);

    if (old != nullptr)
    {
        Retired entry;
        entry.plan  = std::move (old);
        entry.stamp = epoch.load (std::memory_order_seq_cst);
        per.retired.push_back (std::move (entry));
    }

    collect();
    return serial;
}

void KeyPlanHandoff::collect()
{
    const auto now = epoch.load (std::memory_order_seq_cst);
    const bool audioIdle = ! inBlock.load (std::memory_order_seq_cst);

    for (auto& per : plans)
    {
        if (per.retired.empty())
            continue;

        const auto* inUse = per.inUse.load (std::memory_order_seq_cst);

        per.retired.erase (std::remove_if (per.retired.begin(), per.retired.end(),
                                           [now, inUse, audioIdle] (const Retired& r)
                                           {
                                               return (audioIdle || now > r.stamp) && r.plan.get() != inUse;
                                           }),
                           per.retired.end());
    }
}

} // namespace bfka
