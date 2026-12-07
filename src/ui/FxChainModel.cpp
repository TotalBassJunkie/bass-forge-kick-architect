#include "ui/FxChainModel.h"

#include <utility>

#include "fx/FxChainProcessor.h"
#include "fx/FxFactory.h"

namespace bfka
{

namespace
{
    /** Kettenplatz mit Werkswerten (kein `data`: Modul-Defaults gelten); N22. */
    FxModuleState makeSlot (const juce::String& type)
    {
        return makeDefaultSlot (type);
    }
} // namespace

FxChainModel::FxChainModel (FxChain initialChain)
    : chainData (std::move (initialChain))
{
}

FxChain FxChainModel::makeDefaultChain()
{
    FxChain chain;
    chain.modules.push_back (makeSlot ("filt"));    // Hochpass gegen Subsonic
    chain.modules.push_back (makeSlot ("final"));   // Finalizer fuer den Master
    return chain;
}

bool FxChainModel::isValidIndex (int index) const noexcept
{
    return juce::isPositiveAndBelow (index, (int) chainData.modules.size());
}

FxModuleState* FxChainModel::module (int index) noexcept
{
    return isValidIndex (index) ? &chainData.modules[(size_t) index] : nullptr;
}

const FxModuleState* FxChainModel::module (int index) const noexcept
{
    return isValidIndex (index) ? &chainData.modules[(size_t) index] : nullptr;
}

int FxChainModel::addModule (FxType type)
{
    const auto typeString = toString (type);

    if (typeString.isEmpty() || locked)
        return -1;

    // N19/O10: nur so viele Plaetze, wie Host-Proxy-Parameter haben.
    if ((int) chainData.modules.size() >= FxChainProcessor::kAutomatedModules)
        return -1;

    // Kein `data`: die Modul-Defaults gelten (Werkszustand des Moduls).
    chainData.modules.push_back (makeSlot (typeString));

    return (int) chainData.modules.size() - 1;
}

bool FxChainModel::removeModule (int index)
{
    if (! isValidIndex (index) || locked)
        return false;

    chainData.modules.erase (chainData.modules.begin() + index);
    return true;
}

bool FxChainModel::moveModule (int from, int to)
{
    if (! isValidIndex (from) || locked)
        return false;

    const int last = (int) chainData.modules.size() - 1;
    const int target = juce::jlimit (0, last, to);

    if (target == from)
        return false;

    auto moved = std::move (chainData.modules[(size_t) from]);
    chainData.modules.erase (chainData.modules.begin() + from);
    chainData.modules.insert (chainData.modules.begin() + target, std::move (moved));

    return true;
}

int FxChainModel::duplicateModule (int index)
{
    if (! isValidIndex (index) || locked)
        return -1;

    FxModuleState copy = chainData.modules[(size_t) index];

    if (copy.data.isValid())
        copy.data = copy.data.createCopy();

    const auto insertAt = chainData.modules.begin() + index + 1;
    chainData.modules.insert (insertAt, std::move (copy));

    return index + 1;
}

void FxChainModel::clear()
{
    if (locked)
        return;

    chainData.modules.clear();
}

void FxChainModel::setChainBypass (bool shouldBypassAll)
{
    chainData.bypassAll = shouldBypassAll;
}

} // namespace bfka