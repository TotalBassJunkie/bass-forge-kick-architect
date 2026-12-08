#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace bfka::ui
{

/**
 * Barrierefreiheit (Audit N37): kleine, gemeinsame Bausteine fuer die
 * Struktur-Editoren und Overlays. Alles Message-Thread, nur Header.
 */

/** Titel/Beschreibung setzen (ASCII, vorlesbar). */
inline void setAccessibleInfo (juce::Component& component,
                               const juce::String& title,
                               const juce::String& description = {})
{
    component.setTitle (title);

    if (description.isNotEmpty())
        component.setDescription (description);
}

/** Handler fuer eine Komponente, die Screenreader als Gruppe ansagen sollen. */
inline std::unique_ptr<juce::AccessibilityHandler> makeGroupHandler (juce::Component& component)
{
    return std::make_unique<juce::AccessibilityHandler> (component, juce::AccessibilityRole::group);
}

/**
 * Unsichtbarer Slider-Stellvertreter fuer einen benutzerdefiniert gezeichneten
 * Griff (z. B. Crossover-Linie, HP/LP-Kante, EQ-Knoten).
 *
 * Er zeichnet nichts, faengt keine Mausklicks (die Ansicht dahinter bleibt
 * bedienbar) und fuellt die Elternflaeche, damit Screenreader eine
 * Fokusflaeche haben. Der Wert laeuft ueber `get`/`set`; Pfeiltasten stellen
 * ihn in 1-%-Schritten (Shift = 10 %), bei `logScale` multiplikativ.
 */
class AccessibleValueArea final : public juce::Component
{
public:
    struct Spec
    {
        juce::String title;
        juce::String description;
        juce::String unit;                 ///< z. B. "Hz", "dB" (nur fuer die Textform)
        double       minValue = 0.0;
        double       maxValue = 1.0;
        bool         logScale = false;     ///< Pfeiltasten multiplikativ (Frequenzen)
        double       step = 0.0;           ///< > 0: diskreter Wert (z. B. Bandtyp), Pfeiltasten in dieser Schrittweite
        std::function<double()>       get; ///< aktueller Wert in Anzeige-Einheiten
        std::function<void (double)>  set;  ///< schreibt den (bereits geklemmten) Wert
    };

    explicit AccessibleValueArea (Spec newSpec)
        : spec (std::move (newSpec))
    {
        setTitle (spec.title);
        setDescription (spec.description);
        setInterceptsMouseClicks (false, false);
        setWantsKeyboardFocus (true);
        setMouseClickGrabsKeyboardFocus (false);
    }

    const Spec& getSpec() const noexcept { return spec; }

    double currentValue() const { return spec.get != nullptr ? spec.get() : spec.minValue; }

    /** Klemmt auf den Bereich und schreibt ueber `set`. */
    void assignValue (double newValue)
    {
        if (spec.set == nullptr || std::isnan (newValue))
            return;

        auto clamped = juce::jlimit (spec.minValue, spec.maxValue, newValue);

        if (spec.step > 0.0)
            clamped = juce::jlimit (spec.minValue, spec.maxValue,
                                    spec.minValue + std::round ((clamped - spec.minValue) / spec.step) * spec.step);

        spec.set (clamped);
        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
    }

    juce::String valueText() const
    {
        const auto value = currentValue();
        const auto text  = juce::String (value, (spec.step >= 1.0 || std::abs (value) >= 100.0) ? 0 : 2);

        return spec.unit.isEmpty() ? text : text + " " + spec.unit;
    }

    /**
     * Standard: der Stellvertreter fuellt die Elternflaeche. Mit `false` setzt der
     * Besitzer die Grenzen selbst (um den Griff), damit Screenreader die richtige
     * Stelle hervorheben.
     */
    void setFillsParent (bool shouldFill)
    {
        fillsParent = shouldFill;

        if (shouldFill)
            fillParent();
    }

    void parentSizeChanged() override        { fillParent(); }
    void parentHierarchyChanged() override   { fillParent(); }

    bool keyPressed (const juce::KeyPress& key) override
    {
        // Ctrl/Alt/Cmd+Pfeil gehoeren dem Host/Editor, nicht dem Stellvertreter.
        if (key.getModifiers().isCommandDown() || key.getModifiers().isAltDown())
            return false;

        int direction = 0;

        if (key.isKeyCode (juce::KeyPress::rightKey) || key.isKeyCode (juce::KeyPress::upKey))
            direction = 1;
        else if (key.isKeyCode (juce::KeyPress::leftKey) || key.isKeyCode (juce::KeyPress::downKey))
            direction = -1;
        else
            return false;

        const auto fraction = key.getModifiers().isShiftDown() ? 0.10 : 0.01;
        const auto value    = currentValue();

        if (spec.step > 0.0)
            assignValue (value + direction * spec.step);
        else if (spec.logScale && spec.minValue > 0.0 && spec.maxValue > spec.minValue)
            assignValue (value * std::pow (spec.maxValue / spec.minValue, direction * fraction));
        else
            assignValue (value + direction * fraction * (spec.maxValue - spec.minValue));

        return true;
    }

protected:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler> (*this,
                                                             juce::AccessibilityRole::slider,
                                                             juce::AccessibilityActions(),
                                                             juce::AccessibilityHandler::Interfaces {
                                                                 std::make_unique<ValueInterface> (*this) });
    }

private:
    class ValueInterface final : public juce::AccessibilityValueInterface
    {
    public:
        explicit ValueInterface (AccessibleValueArea& areaToUse) : area (areaToUse) {}

        bool   isReadOnly() const override                   { return area.spec.set == nullptr; }
        double getCurrentValue() const override              { return area.currentValue(); }
        void   setValue (double newValue) override           { area.assignValue (newValue); }
        juce::String getCurrentValueAsString() const override { return area.valueText(); }
        void   setValueAsString (const juce::String& text) override { area.assignValue (text.getDoubleValue()); }

        AccessibleValueRange getRange() const override
        {
            if (area.spec.maxValue <= area.spec.minValue)
                return {};

            return { { area.spec.minValue, area.spec.maxValue },
                     area.spec.step > 0.0 ? area.spec.step
                                          : (area.spec.maxValue - area.spec.minValue) / 100.0 };
        }

    private:
        AccessibleValueArea& area;
    };

    void fillParent()
    {
        if (! fillsParent)
            return;

        if (auto* parent = getParentComponent())
            setBounds (parent->getLocalBounds());
    }

    Spec spec;
    bool fillsParent = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AccessibleValueArea)
};

/**
 * Unsichtbarer Listeneintrag fuer selbst gezeichnete Zeilen (Settings, Presets).
 * Mausdurchlaessig; Enter/Leertaste und die "press"-Aktion des Screenreaders
 * rufen `onActivate` (nur gesetzt, wenn die Zeile eine Hauptaktion hat).
 */
class AccessibleRow final : public juce::Component
{
public:
    struct Spec
    {
        juce::String title;
        juce::String description;
        std::function<void()> onActivate;   ///< Hauptaktion (leer = keine)
        std::function<void()> onFocus;      ///< Fokus per Tastatur/Screenreader
        bool selected  = false;
        bool checkable = false;
        bool checked   = false;
    };

    AccessibleRow()
    {
        setInterceptsMouseClicks (false, false);
        setWantsKeyboardFocus (true);
        setMouseClickGrabsKeyboardFocus (false);
    }

    const Spec& getSpec() const noexcept { return spec; }

    /** Uebernimmt neue Daten; meldet geaenderte Titel an Screenreader. */
    void setSpec (Spec newSpec)
    {
        const auto titleChanged = newSpec.title != spec.title;

        spec = std::move (newSpec);
        setTitle (spec.title);
        setDescription (spec.description);

        if (titleChanged)
            if (auto* handler = getAccessibilityHandler())
                handler->notifyAccessibilityEvent (juce::AccessibilityEvent::titleChanged);
    }

    /** Fuehrt die Hauptaktion aus; false, wenn es keine gibt. */
    bool activate()
    {
        if (spec.onActivate == nullptr)
            return false;

        // Kopie: der Aufruf darf die Zeile neu befuellen (setSpec) und damit `spec` ersetzen.
        const auto action = spec.onActivate;
        action();
        return true;
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.getModifiers().isCommandDown() || key.getModifiers().isAltDown())
            return false;

        if (key.isKeyCode (juce::KeyPress::returnKey) || key.isKeyCode (juce::KeyPress::spaceKey))
            return activate();

        return false;
    }

    void focusGained (FocusChangeType) override
    {
        if (spec.onFocus != nullptr)
        {
            const auto action = spec.onFocus;
            action();
        }
    }

protected:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        juce::AccessibilityActions actions;

        if (spec.onActivate != nullptr)
            actions.addAction (juce::AccessibilityActionType::press, [this] { activate(); });

        return std::make_unique<Handler> (*this, std::move (actions));
    }

private:
    class Handler final : public juce::AccessibilityHandler
    {
    public:
        Handler (AccessibleRow& rowToUse, juce::AccessibilityActions actions)
            : juce::AccessibilityHandler (rowToUse, juce::AccessibilityRole::listItem, std::move (actions)),
              row (rowToUse)
        {
        }

        juce::AccessibleState getCurrentState() const override
        {
            auto state = juce::AccessibilityHandler::getCurrentState().withSelectable();

            if (row.spec.selected)
                state = state.withSelected();

            if (row.spec.checkable)
            {
                state = state.withCheckable();

                if (row.spec.checked)
                    state = state.withChecked();
            }

            return state;
        }

    private:
        AccessibleRow& row;
    };

    Spec spec;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AccessibleRow)
};

/** Unsichtbarer Listen-Container (Rolle `list`), fuellt die Elternflaeche. */
class AccessibleList final : public juce::Component
{
public:
    explicit AccessibleList (const juce::String& title)
    {
        setTitle (title);
        setInterceptsMouseClicks (false, false);
    }

    int numRows() const noexcept { return (int) rows.size(); }

    AccessibleRow& row (int index) { return *rows[(size_t) index]; }

    /** Legt Zeilen an oder entfernt sie, bis genau `count` vorhanden sind. */
    void resizeRows (int count)
    {
        count = juce::jmax (0, count);

        while ((int) rows.size() > count)
            rows.pop_back();

        while ((int) rows.size() < count)
        {
            rows.push_back (std::make_unique<AccessibleRow>());
            addAndMakeVisible (*rows.back());
        }
    }

    void parentSizeChanged() override        { fillParent(); }
    void parentHierarchyChanged() override   { fillParent(); }

protected:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::list);
    }

private:
    void fillParent()
    {
        if (auto* parent = getParentComponent())
            setBounds (parent->getLocalBounds());
    }

    std::vector<std::unique_ptr<AccessibleRow>> rows;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AccessibleList)
};

} // namespace bfka::ui
