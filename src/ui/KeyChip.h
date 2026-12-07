#pragma once
// B-122: KEY-Chip im Transport, zeigt den Tonart-Zustand und schaltet den Modus weiter.

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

#include "engine/KeyState.h"

namespace bfka
{

/**
 * KEY-Chip im Transport (Ticket B-122).
 * Zeigt den chipText und schaltet per Linksklick den Modus weiter
 * (auto -> fixed -> off -> auto). Rechtsklick oeffnet
 * ein Menue C..B fuer den festen Grundton; die Wahl schaltet auf FIX.
 * Der Chip aendert nur den eigenen Anzeige-Zustand und meldet jede Aenderung
 * ueber `onModeChanged` / `onRootChosen`; die Seite gibt sie an den Prozessor.
 */
class KeyChip final : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    explicit KeyChip (KeyStateHolder& stateToUse);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

    int preferredWidth() const noexcept;   ///< 96

    /** M20: schaltet den Modus weiter; bei deaktiviertem Chip tut sie nichts (false). */
    bool cycleMode();

    /** Waehlt den festen Grundton 0..11 (C=0) und schaltet auf FIX; false bei gesperrtem Chip/ungueltiger Note. */
    bool chooseRoot (int keyNote);

    /** Oeffnet das Grundton-Menue (C..B) unter dem Chip. */
    void showRootMenu();

    std::function<void()> onChange;
    std::function<void (KeyChipMode)> onModeChanged;   ///< nach cycleMode()
    std::function<void (int)>         onRootChosen;    ///< nach chooseRoot()

private:
    KeyStateHolder& state;
};

} // namespace bfka
