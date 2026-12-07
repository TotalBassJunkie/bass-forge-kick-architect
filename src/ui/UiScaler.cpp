#include "ui/UiScaler.h"

#include <cmath>

// B-89: Fenster-Resize, UIScaler und HiDPI (70..200 %).

namespace bfka
{

namespace
{
    /** Klemmt auf 70..200 und rundet danach auf den naechsten 10er-Schritt. */
    int normalizePercent (int percent) noexcept
    {
        auto p = juce::jlimit (UiScaler::kMinPercent, UiScaler::kMaxPercent, percent);
        p = ((p + 5) / 10) * 10;

        return juce::jlimit (UiScaler::kMinPercent, UiScaler::kMaxPercent, p);
    }
} // namespace

UiScaler::UiScaler() = default;

void UiScaler::setPercent (int percent)
{
    currentPercent = normalizePercent (percent);
}

int UiScaler::percent() const noexcept
{
    return currentPercent;
}

float UiScaler::scaleFactor() const noexcept
{
    return (float) currentPercent / 100.0f;
}

int UiScaler::nextPercent() const noexcept
{
    return juce::jmin (kMaxPercent, currentPercent + kStepPercent);
}

int UiScaler::previousPercent() const noexcept
{
    return juce::jmax (kMinPercent, currentPercent - kStepPercent);
}

juce::Rectangle<int> UiScaler::windowBoundsFor (int percent)
{
    // Gleiches 10-%-Raster wie scaleFactor/applyTo, sonst passen Fenster und Transform nicht.
    const auto factor = (double) normalizePercent (percent) / 100.0;

    const auto w = (int) std::lround ((double) kDesignWidth * factor);
    const auto h = (int) std::lround ((double) kDesignHeight * factor);

    return { 0, 0, w, h };
}

bool UiScaler::isReadable (int percent)
{
    // Ausserhalb des erlaubten Rasters ist das Fenster nicht lesbar
    // (z. B. direkt uebergebene 50 %).
    if (percent < kMinPercent || percent > kMaxPercent)
        return false;

    // Das Host-Fenster (Entwurfsgroesse * Faktor) muss das echte
    // Editor-Minimum erreichen, sonst wird das Layout abgeschnitten.
    const auto bounds = windowBoundsFor (normalizePercent (percent));

    return bounds.getWidth() >= kEditorMinWidth
           && bounds.getHeight() >= kEditorMinHeight;
}

float UiScaler::effectiveScale (const juce::Component& c, int percent)
{
    // Prozentfaktor mal vom System/Host gelieferter (ggf. gebrochener) DPI-Faktor.
    return (float) normalizePercent (percent) / 100.0f
           * juce::Component::getApproximateScaleFactorForComponent (&c);
}

void UiScaler::applyTo (juce::Component& root) const
{
    // Ein Modell: Wurzel behaelt die Entwurfsgroesse, die Transformation
    // skaliert. Das Host-Fenster nutzt windowBoundsFor (percent).
    root.setTransform (juce::AffineTransform::scale (scaleFactor()));
    root.setSize (kDesignWidth, kDesignHeight);
}

void UiScaler::applyTo (juce::Component& root, int percent)
{
    setPercent (percent);
    applyTo (root);
}

} // namespace bfka
