#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "ui/UiScaler.h"
#include "plugin/PluginEditor.h"

// B-89: Fenster-Resize, UIScaler und HiDPI (70..200 %).

using namespace bfka;
using Catch::Matchers::WithinAbs;

// N21: UiScaler dupliziert die Editor-Masse, um PluginEditor.h nicht einzubinden.
static_assert (UiScaler::kDesignWidth     == PluginEditor::kDefaultWidth,  "UiScaler/Editor Breite");
static_assert (UiScaler::kDesignHeight    == PluginEditor::kDefaultHeight, "UiScaler/Editor Hoehe");
static_assert (UiScaler::kEditorMinWidth  == PluginEditor::kMinWidth,      "UiScaler/Editor Min-Breite");
static_assert (UiScaler::kEditorMinHeight == PluginEditor::kMinHeight,     "UiScaler/Editor Min-Hoehe");

namespace
{
    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };
} // namespace

TEST_CASE ("Scaler: Klemmen und Raster", "[ui][scaler]")
{
    JuceGuiScope gui;

    UiScaler s;
    s.setPercent (45);
    REQUIRE (s.percent() == 70);

    s.setPercent (260);
    REQUIRE (s.percent() == 200);

    s.setPercent (134);
    REQUIRE (s.percent() == 130);
}

TEST_CASE ("Scaler: Faktor", "[ui][scaler]")
{
    JuceGuiScope gui;

    UiScaler s;
    s.setPercent (150);
    REQUIRE_THAT (s.scaleFactor(), WithinAbs (1.5, 1e-6));
}

TEST_CASE ("Scaler: Schrittweite", "[ui][scaler]")
{
    JuceGuiScope gui;

    UiScaler s;
    s.setPercent (100);
    REQUIRE (s.nextPercent() == 110);
    REQUIRE (s.previousPercent() == 90);

    s.setPercent (200);
    REQUIRE (s.nextPercent() == 200);

    s.setPercent (70);
    REQUIRE (s.previousPercent() == 70);
}

TEST_CASE ("Scaler: Fenstergroesse", "[ui][scaler]")
{
    JuceGuiScope gui;

    const auto b = UiScaler::windowBoundsFor (100);
    REQUIRE (b.getWidth() == UiScaler::kDesignWidth);
    REQUIRE (b.getHeight() == UiScaler::kDesignHeight);

    const auto b2 = UiScaler::windowBoundsFor (200);
    REQUIRE (b2.getWidth() == 2 * UiScaler::kDesignWidth);
}

TEST_CASE ("Scaler: Fenstergroesse nutzt das 10-%-Raster", "[ui][scaler]")
{
    JuceGuiScope gui;

    // Wie scaleFactor/applyTo: 75 % rastet auf 80 %, sonst passen Fenster und Transform nicht.
    REQUIRE (UiScaler::windowBoundsFor (75) == UiScaler::windowBoundsFor (80));
    REQUIRE (UiScaler::windowBoundsFor (50) == UiScaler::windowBoundsFor (UiScaler::kMinPercent));
}

TEST_CASE ("Scaler: Lesbarkeit im erlaubten Bereich", "[ui][scaler]")
{
    JuceGuiScope gui;

    // 70 % lag frueher faelschlich im lesbaren Bereich (N21): Fenster < Editor-Minimum.
    REQUIRE_FALSE (UiScaler::isReadable (70));
    REQUIRE (UiScaler::isReadable (100));
    REQUIRE (UiScaler::isReadable (200));
    REQUIRE_FALSE (UiScaler::isReadable (50));
}

TEST_CASE ("Scaler: isReadable prueft Editor-Minimum", "[ui][scaler]")
{
    JuceGuiScope gui;

    // 70 % von 1280x840 = 896x588, unter dem Editor-Minimum 1100x700.
    const auto small = UiScaler::windowBoundsFor (70);
    REQUIRE (small.getWidth() < UiScaler::kEditorMinWidth);
    REQUIRE_FALSE (UiScaler::isReadable (70));
    REQUIRE_FALSE (UiScaler::isReadable (80));

    REQUIRE (UiScaler::isReadable (100));
}

TEST_CASE ("Scaler: effectiveScale multipliziert Prozent und DPI", "[ui][scaler]")
{
    JuceGuiScope gui;

    juce::Component c;
    const auto dpi = juce::Component::getApproximateScaleFactorForComponent (&c);
    REQUIRE_THAT (UiScaler::effectiveScale (c, 150), WithinAbs (1.5 * dpi, 1e-5));
}

TEST_CASE ("Scaler: applyTo setzt Groesse und Transformation", "[ui][scaler]")
{
    JuceGuiScope gui;

    juce::Component root;
    UiScaler s;
    s.applyTo (root, 150);

    // Ein Modell: Groesse bleibt Entwurfsgroesse, Transformation = Faktor.
    REQUIRE (root.getWidth() == UiScaler::kDesignWidth);
    REQUIRE (root.getHeight() == UiScaler::kDesignHeight);
    REQUIRE_THAT (root.getTransform().mat00, WithinAbs (1.5, 1e-5));
    REQUIRE_THAT (root.getTransform().mat11, WithinAbs (1.5, 1e-5));
}
