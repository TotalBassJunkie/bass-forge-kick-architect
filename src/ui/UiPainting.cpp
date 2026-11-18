// B-160: Gemeinsame Zeichenbausteine (Rollenfarben, Logo, Chips).
#include "ui/UiPainting.h"

#include "BinaryData.h"
#include "ui/UiTheme.h"

namespace bfka::ui::paint
{

juce::Colour roleColour (Role role) noexcept
{
    switch (role)
    {
        case Role::punch:           return theme::rolePunch;
        case Role::punchEnhancer:   return theme::rolePunchEnh;
        case Role::crunch:          return theme::roleCrunch;
        case Role::rumble:          return theme::roleRumble;
        case Role::rumbleEnhancer:  return theme::roleRumbleEnh;
        case Role::click:           return theme::roleClick;
        case Role::top:             return theme::roleTop;
        case Role::schranzEnhancer: return theme::roleSchranzEnh;
        case Role::none:            break;
    }

    return theme::roleNone;
}

juce::String roleName (Role role)
{
    switch (role)
    {
        case Role::punch:           return "PUNCH";
        case Role::punchEnhancer:   return "PUNCH +";
        case Role::crunch:          return "CRUNCH";
        case Role::rumble:          return "RUMBLE";
        case Role::rumbleEnhancer:  return "RUMBLE +";
        case Role::click:           return "CLICK";
        case Role::top:             return "TOP";
        case Role::schranzEnhancer: return "SCHRANZ +";
        case Role::none:            break;
    }

    return "EMPTY";
}

namespace
{
    juce::Image decode (const char* data, int size)
    {
        if (data == nullptr || size <= 0)
            return {};

        return juce::ImageFileFormat::loadFrom (data, (size_t) size);
    }

    juce::Image& cached (LogoKind kind)
    {
        // Nie abgebaut: die Bilder leben so lange wie das Plugin.
        static juce::Image ink     = decode (BFKA_Assets::logo_ink_png,
                                             BFKA_Assets::logo_ink_pngSize);
        static juce::Image accent  = decode (BFKA_Assets::logo_accent_png,
                                             BFKA_Assets::logo_accent_pngSize);
        static juce::Image natural = decode (BFKA_Assets::logo_natural_png,
                                             BFKA_Assets::logo_natural_pngSize);

        switch (kind)
        {
            case LogoKind::ink:     return ink;
            case LogoKind::accent:  return accent;
            case LogoKind::natural: return natural;
        }

        return ink;
    }
} // namespace

const juce::Image& logoImage (LogoKind kind)
{
    return cached (kind);
}

juce::Rectangle<float> drawLogo (juce::Graphics& g, juce::Rectangle<float> area,
                                 LogoKind kind)
{
    const auto& image = logoImage (kind);

    if (! image.isValid() || area.isEmpty())
        return {};

    const auto scale = juce::jmin (area.getWidth() / (float) image.getWidth(),
                                   area.getHeight() / (float) image.getHeight());

    auto target = juce::Rectangle<float> (image.getWidth() * scale,
                                          image.getHeight() * scale)
                      .withCentre (area.getCentre());

    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (image, target, juce::RectanglePlacement::centred, false);

    return target;
}

void drawChip (juce::Graphics& g, juce::Rectangle<float> area,
               const juce::String& textValue, bool active,
               juce::Colour accentColour)
{
    if (area.isEmpty())
        return;

    const auto fill = active ? accentColour : theme::surfaceAlt;

    theme::paintSurface (g, area, fill, theme::radius);

    g.setColour (active ? accentColour.brighter (0.25f) : theme::hairline);
    g.drawRoundedRectangle (area.reduced (0.5f), theme::radius, 1.0f);

    g.setFont (fonts::labelTracked (9.5f, 0.12f));
    g.setColour (active ? theme::onAccent : theme::inkDim);
    g.drawText (textValue.toUpperCase(), area, juce::Justification::centred, false);
}

void drawDot (juce::Graphics& g, juce::Point<float> centre, float diameter,
              juce::Colour colour)
{
    g.setColour (colour);
    g.fillEllipse (juce::Rectangle<float> (diameter, diameter).withCentre (centre));
}

} // namespace bfka::ui::paint
