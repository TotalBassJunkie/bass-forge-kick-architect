// B-160: Knopf mit Vektor-Icon und optionalem Label.
#include "ui/IconButton.h"

#include "ui/UiTheme.h"

namespace bfka::ui
{

IconButton::IconButton (icons::Glyph glyph, const juce::String& label, Style styleToUse)
    : juce::Button (label), badge (glyph), text (label), mode (styleToUse)
{
    setShowLabel (! label.isEmpty());
}

void IconButton::setGlyph (icons::Glyph newGlyph)
{
    if (badge == newGlyph)
        return;

    badge = newGlyph;
    repaint();
}

void IconButton::setLabel (const juce::String& label)
{
    text = label;
    setButtonText (label);
    setShowLabel (! label.isEmpty());
}

void IconButton::setShowLabel (bool shouldShow)
{
    showText = shouldShow;
    repaint();
}

void IconButton::setShowGlyph (bool shouldShow)
{
    showGlyph = shouldShow;
    repaint();
}

void IconButton::setStyle (Style newStyle)
{
    mode = newStyle;
    repaint();
}

void IconButton::setActiveColour (juce::Colour colour)
{
    activeColour = colour;
    repaint();
}

void IconButton::setGlyphColour (juce::Colour colour)
{
    restingGlyph = colour;
    repaint();
}

void IconButton::setGlyphSize (float pixels)
{
    glyphPixels = pixels;
    repaint();
}

void IconButton::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const auto on     = getToggleState();
    const auto usable = isEnabled();

    // --- Grund -------------------------------------------------------------
    // `filled` ist die Hauptaktion und immer in der Akzentfarbe gefuellt;
    // `outline`/`bare` fuellen nur im aktiven (gedrueckten) Zustand.
    const auto accentFill = (mode == Style::filled);
    auto baseFill = (accentFill || on) ? activeColour : theme::surfaceAlt;

    if (! usable)
        baseFill = baseFill.withMultipliedAlpha (0.45f);
    else if (isDown)
        baseFill = baseFill.brighter (0.16f);
    else if (isHighlighted)
        baseFill = baseFill.brighter (0.07f);

    if (mode == Style::filled || (mode == Style::outline && (on || isHighlighted || isDown)))
    {
        g.setColour (baseFill);
        g.fillRoundedRectangle (bounds, theme::radius);
    }

    if (mode != Style::bare)
    {
        const auto border = on ? activeColour.brighter (0.28f)
                               : (isHighlighted ? theme::hairlineBright : theme::hairline);
        g.setColour (usable ? border : border.withMultipliedAlpha (0.5f));
        g.drawRoundedRectangle (bounds, theme::radius, 1.0f);
    }

    // --- Icon und Text -----------------------------------------------------
    auto glyphColour = (accentFill || on)
                           ? theme::onAccent
                           : (usable ? restingGlyph : restingGlyph.withMultipliedAlpha (0.5f));

    if (! on && ! accentFill && isHighlighted && usable)
        glyphColour = theme::ink;

    const auto drawText = showText && text.isNotEmpty();
    const auto drawBadge = showGlyph;
    const auto glyphArea = [&]
    {
        juce::Rectangle<float> area (glyphPixels, glyphPixels);

        if (drawText && drawBadge)
        {
            const auto font   = fonts::labelTracked (9.5f, 0.13f);
            const auto textW  = juce::GlyphArrangement::getStringWidth (font, text.toUpperCase());
            const auto total  = glyphPixels + 7.0f + textW;
            const auto startX = bounds.getCentreX() - total * 0.5f;

            return area.withPosition (startX, bounds.getCentreY() - glyphPixels * 0.5f);
        }

        return area.withCentre (bounds.getCentre());
    }();

    if (drawBadge && drawText)
    {
        icons::draw (g, badge, glyphArea, glyphColour,
                     juce::jlimit (1.1f, 1.8f, glyphPixels * 0.115f));
    }
    else if (drawBadge)
    {
        icons::draw (g, badge, glyphArea, glyphColour,
                     juce::jlimit (1.1f, 1.8f, glyphPixels * 0.115f));
    }

    if (drawText)
    {
        auto textArea = drawBadge
                            ? bounds.withTrimmedLeft (glyphArea.getRight() - bounds.getX() + 7.0f)
                            : bounds;

        g.setFont (fonts::labelTracked (9.5f, 0.13f));
        g.setColour ((accentFill || on)
                         ? theme::onAccent
                         : (usable ? (isHighlighted ? theme::ink : theme::inkDim)
                                   : theme::inkFaint));
        g.drawText (text.toUpperCase(), textArea.toNearestInt(),
                    juce::Justification::centredLeft, false);
    }
}

} // namespace bfka::ui
