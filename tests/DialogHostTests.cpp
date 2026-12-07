#include <catch2/catch_test_macros.hpp>

#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

#include "ui/overlays/DialogHost.h"

using namespace bfka;

// Der Overlay-Host stapelt Overlays im Editor-Fenster. Kein Modal-Loop:
// Escape schliesst, Klicks bleiben im Fenster. Die Tests pruefen die
// Stapelverwaltung und einen Zeichenlauf ohne Absturz.
namespace
{
    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    /** Minimales Overlay, das nur eine Flaeche fuellt. */
    struct DummyOverlay : juce::Component
    {
        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colours::red);
        }
    };
} // namespace

TEST_CASE ("Overlay: push/pop verwaltet den Stapel", "[ui][overlay]")
{
    JuceGuiScope gui;

    OverlayHost h;
    REQUIRE_FALSE (h.isOpen());

    h.push (std::make_unique<DummyOverlay>());
    REQUIRE (h.isOpen());
    REQUIRE (h.depth() == 1);

    h.push (std::make_unique<DummyOverlay>());
    REQUIRE (h.depth() == 2);

    h.pop();
    REQUIRE (h.depth() == 1);

    h.pop();
    REQUIRE_FALSE (h.isOpen());
}

TEST_CASE ("Overlay: Escape schliesst das oberste", "[ui][overlay]")
{
    JuceGuiScope gui;

    OverlayHost h;
    h.push (std::make_unique<DummyOverlay>());
    h.push (std::make_unique<DummyOverlay>());
    REQUIRE (h.depth() == 2);

    REQUIRE (h.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    REQUIRE (h.depth() == 1);
}

TEST_CASE ("Overlay: onAllClosed feuert einmal", "[ui][overlay]")
{
    JuceGuiScope gui;

    OverlayHost h;
    int closed = 0;
    h.onAllClosed = [&closed] { ++closed; };

    h.push (std::make_unique<DummyOverlay>());
    h.pop();
    REQUIRE (closed == 1);

    // Zweites pop auf leerem Stapel darf nicht erneut melden.
    h.pop();
    REQUIRE (closed == 1);
}

TEST_CASE ("Overlay: nullptr wird ignoriert", "[ui][overlay]")
{
    JuceGuiScope gui;

    OverlayHost h;
    h.push (nullptr);
    REQUIRE_FALSE (h.isOpen());
}

TEST_CASE ("Overlay: rendert ohne Absturz", "[ui][overlay]")
{
    JuceGuiScope gui;

    OverlayHost h;
    h.push (std::make_unique<DummyOverlay>());
    h.setBoundsToParent ({ 0, 0, 800, 600 });

    juce::Image image (juce::Image::ARGB, 800, 600, true);
    juce::Graphics g (image);

    h.paintEntireComponent (g, true);

    REQUIRE (h.depth() == 1);
}

namespace
{
    /** Overlay mit zwei fokussierbaren Kindern (N33). */
    struct FocusableOverlay : juce::Component
    {
        FocusableOverlay()
        {
            first.setWantsKeyboardFocus (true);
            second.setWantsKeyboardFocus (true);
            addAndMakeVisible (first);
            addAndMakeVisible (second);
        }

        void resized() override
        {
            first.setBounds (10, 10, 80, 24);
            second.setBounds (10, 50, 80, 24);
        }

        juce::TextButton first { "A" }, second { "B" };
    };
} // namespace

TEST_CASE ("Overlay: Fokus-Falle holt Fokus aus der Seite dahinter zurueck (N33)",
           "[ui][overlay][n33]")
{
    JuceGuiScope gui;

    // Gemeinsames Fenster: Seite (mit Button) und Overlay-Host als Geschwister.
    juce::Component window;
    window.setSize (600, 400);

    juce::TextButton pageButton { "DEMO" };
    pageButton.setWantsKeyboardFocus (true);
    window.addAndMakeVisible (pageButton);

    OverlayHost h;
    window.addChildComponent (h);
    h.setBounds (0, 0, 600, 400);

    SECTION ("ohne offenes Overlay greift die Falle nicht")
    {
        CHECK_FALSE (h.reclaimFocusIfOutside (&pageButton));
    }

    auto overlay = std::make_unique<FocusableOverlay>();
    auto* raw = overlay.get();
    h.push (std::move (overlay));

    // Fokus auf der Seite dahinter wird zurueckgeholt, Fokus im Overlay nicht.
    CHECK (h.reclaimFocusIfOutside (&pageButton));
    CHECK_FALSE (h.reclaimFocusIfOutside (&raw->first));
    CHECK_FALSE (h.reclaimFocusIfOutside (&h));

    // Fokus ausserhalb unserer Komponenten (nullptr) bleibt unberuehrt.
    CHECK_FALSE (h.reclaimFocusIfOutside (nullptr));

    // Tab wird vom Host geschluckt (rotiert im Overlay), auch rueckwaerts.
    CHECK (h.keyPressed (juce::KeyPress (juce::KeyPress::tabKey)));
    CHECK (h.keyPressed (juce::KeyPress (juce::KeyPress::tabKey, juce::ModifierKeys::shiftModifier, 0)));

    // Nach dem Schliessen ist die Falle wieder aus.
    h.pop();
    CHECK_FALSE (h.reclaimFocusIfOutside (&pageButton));
    CHECK_FALSE (h.keyPressed (juce::KeyPress (juce::KeyPress::tabKey)));
}
