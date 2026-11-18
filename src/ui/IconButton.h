// B-160: Knopf mit Vektor-Icon und optionalem Label.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "ui/Icons.h"

namespace bfka::ui
{

/**
 * Knopf, der ein Icon (und optional ein Label) zeichnet.
 *
 * Warum nicht `juce::TextButton`: dessen Beschriftung ist Text. Die Referenz
 * und das Brand Kit arbeiten mit klaren Piktogrammen (Play, Loop, Schloss,
 * Papierkorb, Kopfhoerer). Unicode-Symbole waeren schriftabhaengig, deshalb
 * zeichnet dieser Knopf Pfade aus `ui/Icons.h`.
 *
 * Die drei Stile decken alle Faelle im Plugin ab:
 *  - `filled`  - gefuellte Flaeche (Transport, Hauptaktion)
 *  - `outline` - 1-px-Rahmen (Kopfleiste, gleichbleibende Ziele)
 *  - `bare`    - nur Icon, kein eigener Grund (Karten-Flags, Pfeile)
 */
class IconButton final : public juce::Button
{
public:
    enum class Style { filled, outline, bare };

    IconButton (icons::Glyph glyph, const juce::String& label = {},
                Style styleToUse = Style::outline);

    /** Icon austauschen (z. B. Loop an/aus, Play/Pause). */
    void setGlyph (icons::Glyph newGlyph);
    icons::Glyph getGlyph() const noexcept { return badge; }

    /** Label ein-/ausblenden; ist keins gesetzt, wird es immer ausgeblendet. */
    void setLabel (const juce::String& label);
    void setShowLabel (bool shouldShow);

    /** Icon ein-/ausblenden (fuer reine Textknoepfe in derselben Optik). */
    void setShowGlyph (bool shouldShow);

    void setStyle (Style newStyle);

    /** Farbe fuer den aktiven (gedrueckten) Zustand. */
    void setActiveColour (juce::Colour colour);

    /** Farbe des Icons im Ruhezustand. */
    void setGlyphColour (juce::Colour colour);

    /** Groesse des Icons in Pixeln (Standard 14). */
    void setGlyphSize (float pixels);

    void paintButton (juce::Graphics& g, bool shouldDrawButtonAsHighlighted,
                      bool shouldDrawButtonAsDown) override;

private:
    icons::Glyph badge;
    juce::String text;
    Style mode = Style::outline;
    juce::Colour activeColour { 0xffc4362a };
    juce::Colour restingGlyph { 0xffa89f9a };
    float glyphPixels = 14.0f;
    bool showText = true;
    bool showGlyph = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (IconButton)
};

} // namespace bfka::ui
