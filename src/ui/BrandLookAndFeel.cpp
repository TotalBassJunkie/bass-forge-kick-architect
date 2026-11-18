// B-160: Gebrandetes LookAndFeel fuer alle JUCE-Standardkomponenten.
#include "ui/BrandLookAndFeel.h"

#include <cmath>

#include "ui/UiTheme.h"

namespace bfka::ui
{

namespace
{
    /** Rahmenfarbe passend zur Fuellfarbe: hell -> heller, dunkel -> Haarlinie. */
    juce::Colour borderFor (juce::Colour fill) noexcept
    {
        if (fill.getPerceivedBrightness() > 0.22f)
            return fill.brighter (0.30f);

        return theme::hairline;
    }

    /** Helligkeitsstufe fuer Hover/Down, ohne die Farbe zu verschieben. */
    juce::Colour lift (juce::Colour base, float amount) noexcept
    {
        return base.brighter (amount);
    }

    /** Textfarbe, die auf der Fuellfarbe lesbar ist. */
    juce::Colour readableOn (juce::Colour fill) noexcept
    {
        return fill.getPerceivedBrightness() > 0.45f ? theme::background : theme::ink;
    }
} // namespace

BrandLookAndFeel::BrandLookAndFeel()
{
    // Grundfarben, damit auch Komponenten ohne eigene setColour()-Aufrufe
    // (Tooltips, Menues, Dateidialoge) im Brand landen.
    setColour (juce::ResizableWindow::backgroundColourId, theme::background);

    setColour (juce::PopupMenu::backgroundColourId, theme::surfaceRaised);
    setColour (juce::PopupMenu::textColourId, theme::ink);
    setColour (juce::PopupMenu::headerTextColourId, theme::inkDim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, theme::accentDeep);
    setColour (juce::PopupMenu::highlightedTextColourId, theme::ink);

    setColour (juce::TooltipWindow::backgroundColourId, theme::surfaceRaised);
    setColour (juce::TooltipWindow::textColourId, theme::ink);
    setColour (juce::TooltipWindow::outlineColourId, theme::hairline);

    setColour (juce::TextEditor::backgroundColourId, theme::surfaceDeep);
    setColour (juce::TextEditor::textColourId, theme::ink);
    setColour (juce::TextEditor::highlightColourId, theme::accentDeep);
    setColour (juce::TextEditor::highlightedTextColourId, theme::ink);
    setColour (juce::TextEditor::outlineColourId, theme::hairline);
    setColour (juce::TextEditor::focusedOutlineColourId, theme::accent);
    setColour (juce::TextEditor::shadowColourId, juce::Colours::transparentBlack);
    setColour (juce::CaretComponent::caretColourId, theme::accent);

    setColour (juce::Label::textColourId, theme::ink);

    setColour (juce::TextButton::buttonColourId, theme::surfaceAlt);
    setColour (juce::TextButton::buttonOnColourId, theme::accent);
    setColour (juce::TextButton::textColourOffId, theme::inkDim);
    setColour (juce::TextButton::textColourOnId, theme::onAccent);

    setColour (juce::ToggleButton::textColourId, theme::inkDim);
    setColour (juce::ToggleButton::tickColourId, theme::accent);
    setColour (juce::ToggleButton::tickDisabledColourId, theme::inkFaint);

    setColour (juce::ComboBox::backgroundColourId, theme::surfaceAlt);
    setColour (juce::ComboBox::textColourId, theme::ink);
    setColour (juce::ComboBox::outlineColourId, theme::hairline);
    setColour (juce::ComboBox::arrowColourId, theme::inkDim);
    setColour (juce::ComboBox::buttonColourId, theme::surfaceAlt);

    setColour (juce::ComboBox::focusedOutlineColourId, theme::accent);

    setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::ListBox::outlineColourId, theme::hairline);
    setColour (juce::ListBox::textColourId, theme::ink);

    setColour (juce::ScrollBar::thumbColourId, theme::hairlineBright);
    setColour (juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);
    setColour (juce::ScrollBar::backgroundColourId, juce::Colours::transparentBlack);

    setColour (juce::Slider::rotarySliderFillColourId, theme::accent);
    setColour (juce::Slider::rotarySliderOutlineColourId, theme::hairline);
    setColour (juce::Slider::thumbColourId, theme::ink);
    setColour (juce::Slider::trackColourId, theme::accent);
    setColour (juce::Slider::backgroundColourId, theme::surfaceDeep);
    setColour (juce::Slider::textBoxTextColourId, theme::ink);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxHighlightColourId, theme::accentDeep);

    setColour (juce::TableHeaderComponent::backgroundColourId, theme::surface);
    setColour (juce::TableHeaderComponent::textColourId, theme::inkDim);
    setColour (juce::TableHeaderComponent::outlineColourId, theme::hairline);
    setColour (juce::TableHeaderComponent::highlightColourId, theme::surfaceAlt);

    setColour (juce::GroupComponent::outlineColourId, theme::hairline);
    setColour (juce::GroupComponent::textColourId, theme::inkDim);

    setColour (juce::AlertWindow::backgroundColourId, theme::surface);
    setColour (juce::AlertWindow::textColourId, theme::ink);
    setColour (juce::AlertWindow::outlineColourId, theme::hairline);

    setColour (juce::FileBrowserComponent::currentPathBoxBackgroundColourId, theme::surfaceDeep);
    setColour (juce::FileBrowserComponent::currentPathBoxTextColourId, theme::ink);
    setColour (juce::FileBrowserComponent::currentPathBoxArrowColourId, theme::inkDim);
    setColour (juce::FileBrowserComponent::filenameBoxBackgroundColourId, theme::surfaceDeep);
    setColour (juce::FileBrowserComponent::filenameBoxTextColourId, theme::ink);
}

BrandLookAndFeel& BrandLookAndFeel::get()
{
    // Absichtlich nie abgebaut: JUCE-Komponenten koennen waehrend des Shutdowns
    // noch zeichnen, und die Reihenfolge globaler Destruktoren ist hier nicht
    // kontrollierbar.
    static BrandLookAndFeel* instance = new BrandLookAndFeel();
    return *instance;
}

// ---------------------------------------------------------------------------
// Schrift
// ---------------------------------------------------------------------------
juce::Typeface::Ptr BrandLookAndFeel::getTypefaceForFont (const juce::Font& font)
{
    // Nur eingreifen, wenn keine Schrift explizit gesetzt ist. Sonst wuerde
    // jedes `FontOptions().withTypeface(displayTypeface)` ueberschrieben.
    if (font.getTypefacePtr() != nullptr)
        return nullptr;

    const auto style = font.getTypefaceStyle().toLowerCase();

    if (style.contains ("bold"))
        return fonts::archivoBold();

    if (style.contains ("medium") || style.contains ("semibold"))
        return fonts::archivoSemiBold();

    return fonts::archivoRegular();
}

juce::Font BrandLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    const auto height = juce::jlimit (9.5f, 12.5f, (float) buttonHeight * 0.42f);
    return fonts::labelTracked (height, 0.11f);
}

juce::Font BrandLookAndFeel::getComboBoxFont (juce::ComboBox& box)
{
    return fonts::labelTracked (juce::jlimit (10.0f, 12.5f, (float) box.getHeight() * 0.40f), 0.06f);
}

juce::Font BrandLookAndFeel::getLabelFont (juce::Label& label)
{
    return fonts::body (juce::jlimit (9.5f, 14.0f, (float) label.getHeight() * 0.68f));
}

juce::Font BrandLookAndFeel::getPopupMenuFont()
{
    return fonts::bodyStrong (12.5f);
}

// ---------------------------------------------------------------------------
// Knoepfe
// ---------------------------------------------------------------------------
void BrandLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                            const juce::Colour& backgroundColour,
                                            bool isHighlighted, bool isDown)
{
    auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);

    if (bounds.isEmpty())
        return;

    auto fill = backgroundColour;

    if (! button.isEnabled())
        fill = fill.withMultipliedAlpha (0.45f);
    else if (isDown)
        fill = lift (fill, 0.16f);
    else if (isHighlighted)
        fill = lift (fill, 0.075f);

    g.setColour (fill);
    g.fillRoundedRectangle (bounds, theme::radius);

    // 1-px-Rahmen; bei gedruecktem Knopf in der Akzentfarbe.
    auto border = borderFor (backgroundColour);

    if (isDown)
        border = theme::accent;
    else if (isHighlighted)
        border = border.brighter (0.35f);

    g.setColour (button.isEnabled() ? border : border.withMultipliedAlpha (0.5f));
    g.drawRoundedRectangle (bounds, theme::radius, 1.0f);
}

void BrandLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button,
                                       bool isHighlighted, bool /*isDown*/)
{
    const auto on = button.getToggleState();
    auto colour = button.findColour (on ? juce::TextButton::textColourOnId
                                        : juce::TextButton::textColourOffId);

    if (! button.isEnabled())
        colour = colour.withMultipliedAlpha (0.5f);
    else if (isHighlighted && ! on)
        colour = colour.brighter (0.30f);

    g.setFont (getTextButtonFont (button, button.getHeight()));
    g.setColour (colour);
    g.drawText (button.getButtonText(), button.getLocalBounds().reduced (5, 0),
                juce::Justification::centred, false);

}

void BrandLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& button,
                                         bool isHighlighted, bool /*isDown*/)
{
    const auto bounds = button.getLocalBounds().toFloat();
    const auto boxSize = juce::jmin (16.0f, bounds.getHeight() - 2.0f);
    auto box = juce::Rectangle<float> (boxSize, boxSize)
                   .withY (bounds.getCentreY() - boxSize * 0.5f)
                   .withX (bounds.getX() + 1.0f);

    drawTickBox (g, button, box.getX(), box.getY(), box.getWidth(), box.getHeight(),
                 button.getToggleState(), button.isEnabled(), isHighlighted, false);

    g.setFont (fonts::labelTracked (10.5f, 0.10f));
    g.setColour (button.getToggleState() ? theme::ink : theme::inkDim);
    g.drawText (button.getButtonText(),
                bounds.withTrimmedLeft (boxSize + 8.0f).toNearestInt(),
                juce::Justification::centredLeft, false);
}

void BrandLookAndFeel::drawTickBox (juce::Graphics& g, juce::Component& component,
                                    float x, float y, float w, float h, bool ticked,
                                    bool isEnabled, bool isHighlighted, bool /*isDown*/)
{
    auto box = juce::Rectangle<float> (x, y, w, h).reduced (0.5f);

    g.setColour (ticked ? theme::accent : theme::surfaceDeep);
    g.fillRoundedRectangle (box, theme::radiusSmall);

    g.setColour (ticked ? theme::accent.brighter (0.35f)
                        : (isHighlighted ? theme::hairlineBright : theme::hairline));
    g.drawRoundedRectangle (box, theme::radiusSmall, 1.0f);

    if (ticked)
    {
        // Haken als zwei Striche - kein Font-Glyph, damit es auf jeder
        // Schriftkonfiguration gleich aussieht.
        juce::Path tick;
        const auto cx = box.getX() + w * 0.26f;
        const auto cy = box.getCentreY();
        tick.startNewSubPath (cx, cy);
        tick.lineTo (cx + w * 0.17f, cy + h * 0.20f);
        tick.lineTo (cx + w * 0.48f, cy - h * 0.18f);

        g.setColour (isEnabled ? theme::onAccent : theme::inkDim);
        g.strokePath (tick, juce::PathStrokeType (juce::jmax (1.4f, h * 0.13f),
                                                  juce::PathStrokeType::curved,
                                                  juce::PathStrokeType::rounded));
    }
    juce::ignoreUnused (component);
}

// ---------------------------------------------------------------------------
// Regler
// ---------------------------------------------------------------------------
void BrandLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                         float sliderPos, float startAngle, float endAngle,
                                         juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat();
    const auto size   = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const auto centre = bounds.getCentre();
    const auto radius = size * 0.5f - 1.0f;

    if (radius <= 2.0f)
        return;

    const auto enabled   = slider.isEnabled();
    const auto thickness = juce::jmax (2.0f, size * 0.055f);
    const auto arcRadius = radius - thickness * 0.5f;
    const auto angle     = startAngle + sliderPos * (endAngle - startAngle);

    const auto trackColour = slider.findColour (juce::Slider::rotarySliderOutlineColourId);
    const auto fillColour  = slider.findColour (juce::Slider::rotarySliderFillColourId)
                                 .withMultipliedAlpha (enabled ? 1.0f : 0.45f);

    // 1) Spur
    juce::Path track;
    track.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f,
                         startAngle, endAngle, true);
    g.setColour (trackColour);
    g.strokePath (track, juce::PathStrokeType (thickness, juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded));

    // 2) Wertbogen
    if (sliderPos > 0.001f)
    {
        juce::Path value;
        value.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f,
                             startAngle, angle, true);
        g.setColour (fillColour);
        g.strokePath (value, juce::PathStrokeType (thickness, juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
    }

    // 3) Korpus: leichter Verlauf, damit der Regler nicht flach wirkt.
    const auto bodyRadius = arcRadius - thickness * 0.9f;
    auto body = juce::Rectangle<float> (bodyRadius * 2.0f, bodyRadius * 2.0f)
                    .withCentre (centre);

    g.setGradientFill (juce::ColourGradient (theme::surfaceRaised, body.getTopLeft(),
                                             theme::surfaceDeep, body.getBottomLeft(), false));
    g.fillEllipse (body);

    g.setColour (enabled ? theme::hairline : theme::hairline.withMultipliedAlpha (0.6f));
    g.drawEllipse (body.reduced (0.5f), 1.0f);

    // 4) Zeiger
    juce::Path pointer;
    pointer.startNewSubPath (centre.x + std::sin (angle) * bodyRadius * 0.34f,
                             centre.y - std::cos (angle) * bodyRadius * 0.34f);
    pointer.lineTo (centre.x + std::sin (angle) * bodyRadius * 0.82f,
                    centre.y - std::cos (angle) * bodyRadius * 0.82f);

    g.setColour (enabled ? theme::ink : theme::inkFaint);
    g.strokePath (pointer, juce::PathStrokeType (juce::jmax (1.3f, size * 0.035f),
                                                 juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded));
}

void BrandLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height,
                                         float sliderPos, float minSliderPos, float maxSliderPos,
                                         juce::Slider::SliderStyle style, juce::Slider& slider)
{
    juce::ignoreUnused (minSliderPos, maxSliderPos);

    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat();
    const auto fill   = slider.findColour (juce::Slider::trackColourId);
    const auto track  = slider.findColour (juce::Slider::backgroundColourId);

    const auto vertical = style == juce::Slider::LinearVertical
                          || style == juce::Slider::LinearBarVertical;

    if (vertical)
    {
        auto rail = juce::Rectangle<float> (2.0f, bounds.getHeight()).withCentre (bounds.getCentre());

        g.setColour (track);
        g.fillRoundedRectangle (rail, 1.0f);

        auto filled = rail.withTop (juce::jlimit (bounds.getY(), bounds.getBottom(), sliderPos));
        g.setColour (fill);
        g.fillRoundedRectangle (filled, 1.0f);
        return;
    }

    auto rail = juce::Rectangle<float> (bounds.getWidth(), 3.0f)
                    .withCentre ({ bounds.getCentreX(), bounds.getCentreY() });

    g.setColour (track);
    g.fillRoundedRectangle (rail, 1.5f);

    auto filled = rail.withRight (juce::jlimit (bounds.getX(), bounds.getRight(), sliderPos));
    g.setColour (fill);
    g.fillRoundedRectangle (filled, 1.5f);

    // Griff nur bei echten Slidern, nicht bei Balken (LinearBar).
    if (style == juce::Slider::LinearHorizontal)
    {
        const auto pointerSize = 10.0f;
        auto knob = juce::Rectangle<float> (pointerSize, pointerSize)
                        .withCentre ({ sliderPos, bounds.getCentreY() });

        g.setColour (theme::ink);
        g.fillRoundedRectangle (knob, theme::radiusSmall);
        g.setColour (theme::background);
        g.drawRoundedRectangle (knob.reduced (0.5f), theme::radiusSmall, 1.0f);
    }
}

// ---------------------------------------------------------------------------
// Auswahl und Menue
// ---------------------------------------------------------------------------
void BrandLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool isButtonDown,
                                     int buttonX, int buttonY, int buttonW, int buttonH,
                                     juce::ComboBox& box)
{
    const auto bounds = juce::Rectangle<float> ((float) width, (float) height).reduced (0.5f);

    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (bounds, theme::radius);

    const auto focused = box.hasKeyboardFocus (false);
    g.setColour (focused ? theme::accent : theme::hairline);
    g.drawRoundedRectangle (bounds, theme::radius, 1.0f);

    // Pfeil
    juce::Path arrow;
    const auto cx = (float) buttonX + (float) buttonW * 0.5f;
    const auto cy = (float) buttonY + (float) buttonH * 0.5f;
    const auto s  = 3.2f;

    arrow.startNewSubPath (cx - s, cy - s * 0.5f);
    arrow.lineTo (cx, cy + s * 0.6f);
    arrow.lineTo (cx + s, cy - s * 0.5f);

    g.setColour (box.findColour (juce::ComboBox::arrowColourId)
                    .withAlpha (box.isEnabled() ? 1.0f : 0.4f));
    g.strokePath (arrow, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved,
                                              juce::PathStrokeType::rounded));

    if (isButtonDown)
    {
        g.setColour (theme::accent.withAlpha (0.10f));
        g.fillRoundedRectangle (bounds, theme::radius);
    }
}

void BrandLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (6, 1, box.getWidth() - 22, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

void BrandLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    const auto bounds = juce::Rectangle<float> ((float) width, (float) height).reduced (0.5f);

    g.setColour (theme::surfaceRaised);
    g.fillRoundedRectangle (bounds, theme::radius);
    g.setColour (theme::hairline);
    g.drawRoundedRectangle (bounds, theme::radius, 1.0f);
}

void BrandLookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area,
                                          bool isSeparator, bool isActive, bool isHighlighted,
                                          bool isTicked, bool hasSubMenu,
                                          const juce::String& text,
                                          const juce::String& shortcutKeyText,
                                          const juce::Drawable* icon,
                                          const juce::Colour* textColour)
{
    if (isSeparator)
    {
        auto line = area.reduced (8, 0).withHeight (1).withY (area.getCentreY());
        g.setColour (theme::hairline);
        g.fillRect (line);
        return;
    }

    auto row = area.reduced (1, 1);

    if (isHighlighted && isActive)
    {
        g.setColour (theme::accentDeep);
        g.fillRoundedRectangle (row.toFloat(), theme::radiusSmall);
    }

    auto colour = (textColour != nullptr ? *textColour
                                         : theme::ink.withAlpha (isActive ? 1.0f : 0.45f));

    if (isHighlighted && isActive)
        colour = theme::ink;

    g.setFont (fonts::bodyStrong (12.0f));
    g.setColour (colour);

    auto textArea = row.withTrimmedLeft (isTicked ? 22 : 10).withTrimmedRight (12);

    if (shortcutKeyText.isNotEmpty())
    {
        auto shortcut = textArea.removeFromRight (60);
        g.setFont (fonts::body (11.0f));
        g.setColour (theme::inkFaint);
        g.drawText (shortcutKeyText, shortcut, juce::Justification::centredRight, true);

        g.setFont (fonts::bodyStrong (12.0f));
        g.setColour (colour);
    }

    g.drawText (text, textArea, juce::Justification::centredLeft, true);

    if (isTicked)
    {
        juce::Path tick;
        const auto cx = (float) row.getX() + 9.0f;
        const auto cy = (float) row.getCentreY();
        tick.startNewSubPath (cx - 3.5f, cy);
        tick.lineTo (cx - 0.5f, cy + 3.0f);
        tick.lineTo (cx + 4.0f, cy - 3.5f);

        g.setColour (theme::accent);
        g.strokePath (tick, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                  juce::PathStrokeType::rounded));
    }

    if (hasSubMenu)
    {
        juce::Path arrow;
        const auto cx = (float) row.getRight() - 12.0f;
        const auto cy = (float) row.getCentreY();
        arrow.startNewSubPath (cx - 2.0f, cy - 4.0f);
        arrow.lineTo (cx + 2.5f, cy);
        arrow.lineTo (cx - 2.0f, cy + 4.0f);

        g.setColour (theme::inkDim);
        g.strokePath (arrow, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
    }

    juce::ignoreUnused (icon);
}

void BrandLookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y,
                                      int width, int height, bool isScrollbarVertical,
                                      int thumbStartPosition, int thumbSize,
                                      bool isMouseOver, bool isMouseDown)
{
    if (thumbSize <= 0)
        return;

    const auto thickness = 5.0f;

    juce::Rectangle<float> thumb;

    if (isScrollbarVertical)
        thumb = juce::Rectangle<float> ((float) x + ((float) width - thickness) * 0.5f,
                                        (float) thumbStartPosition, thickness, (float) thumbSize);
    else
        thumb = juce::Rectangle<float> ((float) thumbStartPosition,
                                        (float) y + ((float) height - thickness) * 0.5f,
                                        (float) thumbSize, thickness);

    auto colour = theme::hairlineBright;

    if (isMouseDown)
        colour = theme::accent;
    else if (isMouseOver)
        colour = colour.brighter (0.35f);

    g.setColour (colour);
    g.fillRoundedRectangle (thumb, thickness * 0.5f);
}

// ---------------------------------------------------------------------------
// Textfeld und Tooltip
// ---------------------------------------------------------------------------
void BrandLookAndFeel::fillTextEditorBackground (juce::Graphics& g, int width, int height,
                                                 juce::TextEditor& editor)
{
    juce::ignoreUnused (width, height);

    g.setColour (editor.findColour (juce::TextEditor::backgroundColourId));
    g.fillRoundedRectangle (editor.getLocalBounds().toFloat().reduced (0.5f), theme::radius);
}

void BrandLookAndFeel::drawTextEditorOutline (juce::Graphics& g, int width, int height,
                                              juce::TextEditor& editor)
{
    if (! editor.isEnabled())
        return;

    const auto focused = editor.hasKeyboardFocus (true);
    g.setColour (focused ? theme::accent
                         : editor.findColour (juce::TextEditor::outlineColourId));
    g.drawRoundedRectangle (juce::Rectangle<float> ((float) width, (float) height).reduced (0.5f),
                            theme::radius, 1.0f);
}

void BrandLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text,
                                    int width, int height)
{
    const auto bounds = juce::Rectangle<float> ((float) width, (float) height).reduced (0.5f);

    g.setColour (theme::surfaceRaised);
    g.fillRoundedRectangle (bounds, theme::radius);
    g.setColour (theme::hairline);
    g.drawRoundedRectangle (bounds, theme::radius, 1.0f);

    g.setFont (fonts::body (11.5f));
    g.setColour (theme::ink);
    g.drawFittedText (text, juce::Rectangle<int> (width, height).reduced (7, 4),
                      juce::Justification::centredLeft, 4);
}

} // namespace bfka::ui
