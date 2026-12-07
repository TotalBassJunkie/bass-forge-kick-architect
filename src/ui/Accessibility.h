#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <functional>
#include <memory>
#include <utility>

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

        spec.set (juce::jlimit (spec.minValue, spec.maxValue, newValue));
        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
    }

    juce::String valueText() const
    {
        const auto value = currentValue();
        const auto text  = juce::String (value, std::abs (value) >= 100.0 ? 0 : 2);

        return spec.unit.isEmpty() ? text : text + " " + spec.unit;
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

        if (spec.logScale && spec.minValue > 0.0 && spec.maxValue > spec.minValue)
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
                     (area.spec.maxValue - area.spec.minValue) / 100.0 };
        }

    private:
        AccessibleValueArea& area;
    };

    void fillParent()
    {
        if (auto* parent = getParentComponent())
            setBounds (parent->getLocalBounds());
    }

    Spec spec;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AccessibleValueArea)
};

} // namespace bfka::ui
