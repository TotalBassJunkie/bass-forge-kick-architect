#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// B-89: Fenster-Resize, UIScaler und HiDPI (70..200 %).

namespace bfka
{

/**
 * Skaliert das Editor-Fenster zwischen 70 % und 200 % (Ticket B-89).
 *
 * Die Komponenten werden NICHT nachgebaut: der Wurzelkomponente wird eine
 * Affine-Transformation (Faktor) zugewiesen, ihre Groesse bleibt die
 * Entwurfsgroesse. Das Host-Fenster hat Entwurfsgroesse * Faktor
 * (windowBoundsFor). Die Entwurfsgroesse bleibt die Bezugsgroesse.
 */
class UiScaler
{
public:
    static constexpr int kMinPercent     = 70;
    static constexpr int kMaxPercent     = 200;
    static constexpr int kDefaultPercent = 100;
    static constexpr int kStepPercent    = 10;

    /** Entwurfsgroesse ohne Skalierung (= PluginEditor kDefaultWidth/-Height). */
    static constexpr int kDesignWidth  = 1280;
    static constexpr int kDesignHeight = 840;

    /** Editor-Minimum (= PluginEditor kMinWidth/-Height; hier dupliziert,
        damit UiScaler nicht von PluginEditor.h abhaengt). */
    static constexpr int kEditorMinWidth  = 1100;
    static constexpr int kEditorMinHeight = 700;

    UiScaler();

    /** Prozentwert setzen (wird auf 70..200 geklemmt und auf 10er gerundet). */
    void setPercent (int percent);
    int  percent() const noexcept;

    /** Faktor fuer Layout-Rechnungen (0.70 .. 2.00). */
    float scaleFactor() const noexcept;

    /** Naechster/ voriger Rasterschritt. */
    int nextPercent() const noexcept;
    int previousPercent() const noexcept;

    /** Fenstergroesse fuer einen Prozentwert. */
    static juce::Rectangle<int> windowBoundsFor (int percent);

    /**
     * true, wenn das Host-Fenster (windowBoundsFor) das Editor-Minimum
     * kEditorMinWidth x kEditorMinHeight erreicht und der Prozentwert im
     * erlaubten Raster liegt.
     */
    static bool isReadable (int percent);

    /** Prozentfaktor mal Komponenten-DPI-Faktor (auch gebrochene DPI). */
    static float effectiveScale (const juce::Component& c, int percent);

    /** Setzt die Transformation (Faktor) und die Entwurfsgroesse an der Wurzel. */
    void applyTo (juce::Component& root) const;

    /** Merkt sich den Faktor in einer Komponente (Repaint). */
    void applyTo (juce::Component& root, int percent);

private:
    int currentPercent = kDefaultPercent;
};

} // namespace bfka
