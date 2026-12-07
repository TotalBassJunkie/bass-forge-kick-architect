// B-122: Zeichnung und Klick-Weiterschaltung des KEY-Chips.
#include "ui/KeyChip.h"

#include "ui/UiTheme.h"

namespace bfka
{

namespace
{
    constexpr int kPreferredWidth = 96;
} // namespace

KeyChip::KeyChip (KeyStateHolder& stateToUse)
    : state (stateToUse)
{
    setInterceptsMouseClicks (true, false);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);

}

void KeyChip::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);

    const auto isAuto = state.chipText().containsIgnoreCase ("AUTO");

    g.setColour (isAuto ? ui::theme::surfaceDeep : ui::theme::accentDeep);
    g.fillRoundedRectangle (bounds, ui::theme::radius);

    g.setColour (isAuto ? ui::theme::hairline : ui::theme::accent);
    g.drawRoundedRectangle (bounds, ui::theme::radius, 1.0f);

    auto area = getLocalBounds().reduced (8, 0);

    // Kleines "KEY"-Label links, der Wert rechts - wie ein Messfeld.
    g.setFont (ui::theme::trackedFont (7.5f, 0.16f));
    g.setColour (ui::theme::inkFaint);
    g.drawText ("KEY", area.removeFromLeft (22), juce::Justification::centredLeft, false);

    g.setFont (ui::theme::labelAt (12.0f));
    g.setColour (isAuto ? ui::theme::inkDim : ui::theme::ink);
    g.drawText (state.chipText(), area, juce::Justification::centredRight, true);
}

bool KeyChip::cycleMode()
{
    // M20: ein deaktivierter Chip darf keinen Modus mehr aendern.
    if (! isEnabled())
        return false;

    const auto next = (KeyChipMode) (((int) state.mode() + 1) % 3);
    state.setMode (next);
    repaint();

    if (onModeChanged)
        onModeChanged (next);

    if (onChange)
        onChange();

    return true;
}

bool KeyChip::chooseRoot (int keyNote)
{
    if (! isEnabled() || keyNote < 0 || keyNote > 11)
        return false;

    state.setFixedRoot (keyNote);
    state.setMode (KeyChipMode::fixed);
    repaint();

    if (onRootChosen)
        onRootChosen (keyNote);

    if (onChange)
        onChange();

    return true;
}

void KeyChip::showRootMenu()
{
    if (! isEnabled())
        return;

    juce::PopupMenu menu;
    menu.addSectionHeader ("FIXED ROOT");

    const auto fixed = state.mode() == KeyChipMode::fixed ? state.fixedRoot() : -1;

    for (int note = 0; note < 12; ++note)
        menu.addItem (note + 1, noteName (note), true, note == fixed);

    juce::Component::SafePointer<KeyChip> self (this);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                        [self] (int result)
                        {
                            if (self != nullptr && result >= 1 && result <= 12)
                                self->chooseRoot (result - 1);
                        });
}

void KeyChip::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        showRootMenu();
    else
        cycleMode();
}

int KeyChip::preferredWidth() const noexcept
{
    return kPreferredWidth;
}

} // namespace bfka
