// B-160: Vektor-Icons (16x16-Raster) im Brand-Stil.
#include "ui/Icons.h"

namespace bfka::ui::icons
{

namespace
{
    constexpr float kGrid = 16.0f;

    /** Geometrie eines Icons: Linien und Vollflaechen getrennt. */
    struct Geometry
    {
        juce::Path strokes;
        juce::Path fills;
    };

    juce::Path circlePath (float cx, float cy, float radius, float fromRad, float toRad,
                           int segments = 24)
    {
        juce::Path path;

        for (int i = 0; i <= segments; ++i)
        {
            const auto t = fromRad + (toRad - fromRad) * (float) i / (float) segments;
            const juce::Point<float> point (cx + std::cos (t) * radius,
                                            cy + std::sin (t) * radius);

            if (i == 0)
                path.startNewSubPath (point);
            else
                path.lineTo (point);
        }

        return path;
    }

    void line (juce::Path& path, float x0, float y0, float x1, float y1)
    {
        path.startNewSubPath (x0, y0);
        path.lineTo (x1, y1);
    }

    Geometry build (Glyph glyph)
    {
        Geometry geo;
        auto& s = geo.strokes;
        auto& f = geo.fills;

        switch (glyph)
        {
            case Glyph::play:
                f.startNewSubPath (5.0f, 3.2f);
                f.lineTo (13.2f, 8.0f);
                f.lineTo (5.0f, 12.8f);
                f.closeSubPath();
                break;

            case Glyph::loop:
                s.addRoundedRectangle (3.8f, 4.6f, 8.4f, 6.8f, 2.2f);
                line (s, 8.0f, 4.6f, 8.0f, 2.4f);
                line (s, 8.0f, 2.4f, 11.6f, 2.4f);
                break;

            case Glyph::trash:
                line (s, 2.8f, 4.8f, 13.2f, 4.8f);
                line (s, 6.4f, 4.8f, 6.4f, 2.8f);
                line (s, 9.6f, 4.8f, 9.6f, 2.8f);
                line (s, 6.4f, 2.8f, 9.6f, 2.8f);
                s.startNewSubPath (4.4f, 4.8f);
                s.lineTo (5.2f, 13.2f);
                s.lineTo (10.8f, 13.2f);
                s.lineTo (11.6f, 4.8f);
                line (s, 7.0f, 7.2f, 7.0f, 11.0f);
                line (s, 9.0f, 7.2f, 9.0f, 11.0f);
                break;

            case Glyph::lock:
                s.addRoundedRectangle (4.0f, 7.2f, 8.0f, 6.2f, 1.4f);
                s.addPath (circlePath (8.0f, 7.4f, 2.6f,
                                       juce::MathConstants<float>::pi,
                                       juce::MathConstants<float>::twoPi));
                break;

            case Glyph::power:
                s.addPath (circlePath (8.0f, 8.6f, 4.7f,
                                       juce::MathConstants<float>::pi * 0.70f,
                                       juce::MathConstants<float>::pi * 0.30f));
                line (s, 8.0f, 2.0f, 8.0f, 7.2f);
                break;

            case Glyph::headphones:
                s.addPath (circlePath (8.0f, 8.6f, 4.7f,
                                       juce::MathConstants<float>::pi,
                                       juce::MathConstants<float>::twoPi));
                s.addRoundedRectangle (3.1f, 8.0f, 2.7f, 4.7f, 1.3f);
                s.addRoundedRectangle (10.2f, 8.0f, 2.7f, 4.7f, 1.3f);
                break;

            case Glyph::chevronLeft:
                line (s, 9.6f, 3.4f, 5.4f, 8.0f);
                line (s, 5.4f, 8.0f, 9.6f, 12.6f);
                break;

            case Glyph::chevronRight:
                line (s, 6.4f, 3.4f, 10.6f, 8.0f);
                line (s, 10.6f, 8.0f, 6.4f, 12.6f);
                break;

            case Glyph::chevronDown:
                line (s, 3.4f, 6.0f, 8.0f, 10.6f);
                line (s, 8.0f, 10.6f, 12.6f, 6.0f);
                break;

            case Glyph::chevronUp:
                line (s, 3.4f, 10.0f, 8.0f, 5.4f);
                line (s, 8.0f, 5.4f, 12.6f, 10.0f);
                break;

            case Glyph::plus:
                line (s, 8.0f, 2.8f, 8.0f, 13.2f);
                line (s, 2.8f, 8.0f, 13.2f, 8.0f);
                break;

            case Glyph::cross:
                line (s, 4.2f, 4.2f, 11.8f, 11.8f);
                line (s, 11.8f, 4.2f, 4.2f, 11.8f);
                break;

            case Glyph::search:
                s.addEllipse (2.9f, 2.9f, 7.4f, 7.4f);
                line (s, 9.9f, 9.9f, 13.4f, 13.4f);
                break;

            case Glyph::gear:
                s.addEllipse (4.4f, 4.4f, 7.2f, 7.2f);
                s.addEllipse (6.9f, 6.9f, 2.2f, 2.2f);
                line (s, 8.0f, 0.9f, 8.0f, 3.4f);
                line (s, 8.0f, 12.6f, 8.0f, 15.1f);
                line (s, 0.9f, 8.0f, 3.4f, 8.0f);
                line (s, 12.6f, 8.0f, 15.1f, 8.0f);
                break;

            case Glyph::library:
                line (s, 2.4f, 13.0f, 13.6f, 13.0f);
                line (s, 3.6f, 13.0f, 3.6f, 6.8f);
                line (s, 5.6f, 6.8f, 5.6f, 13.0f);
                line (s, 7.6f, 13.0f, 7.6f, 3.2f);
                line (s, 9.6f, 3.2f, 9.6f, 13.0f);
                line (s, 11.6f, 13.0f, 11.6f, 7.6f);
                break;

            case Glyph::folder:
                s.startNewSubPath (2.2f, 5.2f);
                s.lineTo (6.4f, 5.2f);
                s.lineTo (7.5f, 6.6f);
                s.lineTo (13.8f, 6.6f);
                s.lineTo (13.8f, 12.2f);
                s.lineTo (2.2f, 12.2f);
                s.closeSubPath();
                break;

            case Glyph::download:
                line (s, 8.0f, 2.6f, 8.0f, 10.4f);
                line (s, 4.8f, 7.4f, 8.0f, 10.6f);
                line (s, 11.2f, 7.4f, 8.0f, 10.6f);
                line (s, 3.2f, 13.2f, 12.8f, 13.2f);
                break;

            case Glyph::dice:
                s.addRoundedRectangle (2.6f, 2.6f, 10.8f, 10.8f, 2.2f);
                f.addEllipse (5.0f, 5.0f, 1.9f, 1.9f);
                f.addEllipse (9.1f, 5.0f, 1.9f, 1.9f);
                f.addEllipse (5.0f, 9.1f, 1.9f, 1.9f);
                f.addEllipse (9.1f, 9.1f, 1.9f, 1.9f);
                break;

            case Glyph::sliders:
                line (s, 2.2f, 5.0f, 13.8f, 5.0f);
                line (s, 2.2f, 11.0f, 13.8f, 11.0f);
                f.addEllipse (4.4f, 3.3f, 3.4f, 3.4f);
                f.addEllipse (8.2f, 9.3f, 3.4f, 3.4f);
                break;

            case Glyph::waveform:
                line (s, 2.6f, 6.0f, 2.6f, 10.0f);
                line (s, 4.4f, 3.4f, 4.4f, 12.6f);
                line (s, 6.2f, 5.6f, 6.2f, 10.4f);
                line (s, 8.0f, 2.0f, 8.0f, 14.0f);
                line (s, 9.8f, 5.2f, 9.8f, 10.8f);
                line (s, 11.6f, 3.0f, 11.6f, 13.0f);
                line (s, 13.4f, 6.4f, 13.4f, 9.6f);
                break;

            case Glyph::keyboard:
                s.addRoundedRectangle (1.8f, 4.6f, 12.4f, 6.8f, 1.4f);
                line (s, 4.4f, 7.2f, 4.4f, 9.0f);
                line (s, 8.0f, 7.2f, 8.0f, 9.0f);
                line (s, 11.6f, 7.2f, 11.6f, 9.0f);
                break;

            case Glyph::check:
                line (s, 3.2f, 8.6f, 6.5f, 11.8f);
                line (s, 6.5f, 11.8f, 12.8f, 4.2f);
                break;

            case Glyph::dots:
                f.addEllipse (2.6f, 7.1f, 1.9f, 1.9f);
                f.addEllipse (7.1f, 7.1f, 1.9f, 1.9f);
                f.addEllipse (11.6f, 7.1f, 1.9f, 1.9f);
                break;

            case Glyph::bypass:
                s.addEllipse (2.4f, 2.4f, 11.2f, 11.2f);
                line (s, 4.4f, 11.6f, 11.6f, 4.4f);
                break;

            case Glyph::zoom:
                s.addEllipse (2.8f, 2.8f, 8.0f, 8.0f);
                line (s, 10.0f, 10.0f, 13.6f, 13.6f);
                line (s, 4.8f, 6.8f, 8.8f, 6.8f);
                break;
        }

        return geo;
    }

    void scaleInto (juce::Path& path, juce::Rectangle<float> target, float scale)
    {
        path.applyTransform (juce::AffineTransform::scale (scale)
                                 .translated (target.getX(), target.getY()));
    }
} // namespace

juce::Path buildPath (Glyph glyph)
{
    auto geo = build (glyph);
    geo.strokes.addPath (geo.fills);
    return geo.strokes;
}

void draw (juce::Graphics& g, Glyph glyph, juce::Rectangle<float> area,
           juce::Colour colour, float thickness)
{
    if (area.isEmpty())
        return;

    auto geo = build (glyph);

    if (geo.strokes.isEmpty() && geo.fills.isEmpty())
        return;

    const auto size  = juce::jmin (area.getWidth(), area.getHeight());
    const auto scale = size / kGrid;
    const auto target = juce::Rectangle<float> (size, size).withCentre (area.getCentre());

    scaleInto (geo.strokes, target, scale);
    scaleInto (geo.fills, target, scale);

    g.setColour (colour);

    if (! geo.fills.isEmpty())
        g.fillPath (geo.fills);

    if (! geo.strokes.isEmpty())
        g.strokePath (geo.strokes, juce::PathStrokeType (thickness,
                                                        juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));
}

} // namespace bfka::ui::icons
