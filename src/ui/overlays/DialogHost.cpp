#include "ui/overlays/DialogHost.h"

#include "ui/Accessibility.h"

namespace bfka
{

OverlayHost::OverlayHost()
{
    // Der Host selbst nimmt Klicks an und schluckt sie, damit nichts auf die
    // Seite darunter durchfaellt. Tastaturfokus liegt beim Host, solange ein
    // Overlay offen ist.
    setInterceptsMouseClicks (true, true);
    setWantsKeyboardFocus (true);
    setVisible (false);

    // N37: Titel, Gruppe, Tastatur-Container (Tab bleibt im Overlay, s. cycleFocus).
    ui::setAccessibleInfo (*this, "Dialog", "Overlay; Escape closes it");
    setFocusContainerType (FocusContainerType::keyboardFocusContainer);

    // Schliessen-Knopf fuer JEDES Overlay (B-105). Er gehoert dem Host, nicht
    // den einzelnen Overlays: so kann kein Overlay vergessen werden.
    closeButton_.setComponentID ("overlay-close");
    closeButton_.setTooltip ("Overlay schliessen (Esc)");
    closeButton_.setTitle ("Close dialog");
    closeButton_.setDescription ("Closes the topmost overlay (Escape)");
    closeButton_.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff3a3a3a));
    closeButton_.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffe0663a));
    closeButton_.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    closeButton_.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    closeButton_.onClick = [this] { pop(); };
    addChildComponent (closeButton_);
}

std::unique_ptr<juce::AccessibilityHandler> OverlayHost::createAccessibilityHandler()
{
    return ui::makeGroupHandler (*this);
}

OverlayHost::~OverlayHost()
{
    stopFocusTrap();

    // Kinder zuerst abmelden, dann den Stapel abbauen: so bleibt die
    // Zerstoerungsreihenfolge eindeutig.
    for (auto& overlay : stack)
        if (overlay != nullptr)
            removeChildComponent (overlay.get());

    stack.clear();
}

void OverlayHost::push (std::unique_ptr<juce::Component> overlay)
{
    if (overlay == nullptr)
        return;

    addAndMakeVisible (*overlay);
    stack.push_back (std::move (overlay));

    setVisible (true);
    toFront (true);
    startFocusTrap();
    grabKeyboardFocus();

    closeButton_.setVisible (true);
    closeButton_.toFront (false);

    resized();
    repaint();
}

void OverlayHost::pop()
{
    if (stack.empty())
        return;

    auto top = std::move (stack.back());
    stack.pop_back();

    if (top != nullptr)
        removeChildComponent (top.get());

    // Erst nach dem Abmelden zerstoeren, sonst haengt ein toter Zeiger im Baum.
    top.reset();

    updateVisibility();
    resized();
    repaint();

    if (stack.empty() && onAllClosed != nullptr)
        onAllClosed();
}

std::unique_ptr<juce::Component> OverlayHost::takeTop()
{
    if (stack.empty())
        return {};

    auto top = std::move (stack.back());
    stack.pop_back();

    if (top != nullptr)
        removeChildComponent (top.get());

    updateVisibility();
    resized();
    repaint();

    if (stack.empty() && onAllClosed != nullptr)
        onAllClosed();

    return top;
}

void OverlayHost::setBoundsToParent (juce::Rectangle<int> parentBounds)
{
    setBounds (parentBounds);
}

void OverlayHost::updateVisibility()
{
    if (! isOpen())
        stopFocusTrap();

    setVisible (isOpen());
    closeButton_.setVisible (isOpen());

    if (isOpen())
        closeButton_.toFront (false);
}

void OverlayHost::resized()
{
    auto area = getLocalBounds().reduced (kOverlayInset);

    // Eigene Kopfleiste ueber dem Overlay: dort sitzt der Schliessen-Knopf,
    // damit er nie Inhalt eines Overlays ueberdeckt (Tabs, Titel, Listen).
    auto chrome = area.removeFromTop (kCloseButtonSize + 8);

    for (auto& overlay : stack)
        if (overlay != nullptr)
            overlay->setBounds (area);

    closeButton_.setBounds (chrome.getRight() - kCloseButtonSize, chrome.getY(),
                            kCloseButtonSize, kCloseButtonSize);
    closeButton_.toFront (false);
}

void OverlayHost::paint (juce::Graphics& g)
{
    // Abdunkeln des Hintergrunds; das Overlay selbst liegt darueber.
    // Warmes Schwarz statt neutralem Schwarz: sonst kippt die Szene ins Blau.
    g.fillAll (juce::Colour (0xff050403).withAlpha (0.62f));
}

bool OverlayHost::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        pop();
        return true;
    }

    // N33: Tab bleibt im Overlay, statt in die Seite dahinter zu wandern.
    if (key.getKeyCode() == juce::KeyPress::tabKey && isOpen())
        return cycleFocus (key.getModifiers().isShiftDown());

    // Enter absichtlich nicht schlucken: das Overlay soll es bekommen.
    return false;
}

juce::Component* OverlayHost::topOverlay() const noexcept
{
    return stack.empty() ? nullptr : stack.back().get();
}

void OverlayHost::startFocusTrap()
{
    if (focusTrapActive)
        return;

    focusTrapActive = true;
    juce::Desktop::getInstance().addFocusChangeListener (this);
}

void OverlayHost::stopFocusTrap()
{
    if (! focusTrapActive)
        return;

    focusTrapActive = false;
    juce::Desktop::getInstance().removeFocusChangeListener (this);
}

void OverlayHost::globalFocusChanged (juce::Component* focusedComponent)
{
    reclaimFocusIfOutside (focusedComponent);
}

bool OverlayHost::reclaimFocusIfOutside (juce::Component* focused)
{
    // nullptr = Fokus liegt ausserhalb unserer Komponenten (z. B. in der DAW):
    // dort nicht eingreifen.
    if (focused == nullptr || ! isOpen() || reclaimingFocus)
        return false;

    if (focused == this || isParentOf (focused))
        return false;

    // Nur im eigenen Fenster; Menues/Dialoge anderer Fenster bleiben unberuehrt.
    if (focused->getTopLevelComponent() != getTopLevelComponent())
        return false;

    const juce::ScopedValueSetter<bool> guard (reclaimingFocus, true);

    if (auto* top = topOverlay())
    {
        auto traverser = top->createFocusTraverser();

        if (traverser != nullptr)
            if (auto* target = traverser->getDefaultComponent (top))
            {
                target->grabKeyboardFocus();
                return true;
            }

        if (top->getWantsKeyboardFocus())
        {
            top->grabKeyboardFocus();
            return true;
        }
    }

    grabKeyboardFocus();
    return true;
}

bool OverlayHost::cycleFocus (bool backwards)
{
    auto* top = topOverlay();

    if (top == nullptr)
        return false;

    std::vector<juce::Component*> candidates;

    if (auto traverser = top->createFocusTraverser())
        candidates = traverser->getAllComponents (top);

    if (candidates.empty())
    {
        if (! top->getWantsKeyboardFocus())
            return true;   // nichts zu rotieren; Tab trotzdem schlucken

        top->grabKeyboardFocus();
        return true;
    }

    // Aktuellen Fokus (oder einen Vorfahren davon) in der Kandidatenliste suchen.
    int index = -1;

    for (auto* c = juce::Component::getCurrentlyFocusedComponent(); c != nullptr && index < 0;
         c = c->getParentComponent())
        for (size_t i = 0; i < candidates.size(); ++i)
            if (candidates[i] == c)
            {
                index = (int) i;
                break;
            }

    const auto count = (int) candidates.size();
    const auto next  = index < 0 ? (backwards ? count - 1 : 0)
                                 : (index + (backwards ? count - 1 : 1)) % count;

    candidates[(size_t) next]->grabKeyboardFocus();
    return true;
}

void OverlayHost::mouseDown (const juce::MouseEvent& event)
{
    // Absichtlich leer: die Ueberschreibung verhindert, dass Klicks auf die
    // Seite unter dem Overlay durchfallen.
    juce::ignoreUnused (event);
}

} // namespace bfka
