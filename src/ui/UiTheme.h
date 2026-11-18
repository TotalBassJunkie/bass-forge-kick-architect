#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "ui/BrandFonts.h"

namespace bfka::ui
{

/**
 * Gestaltungs-Tokens des Plugins (Ticket B-160).
 *
 * Quelle ist das Brand Kit von https://bass-forge-records.com/ (Stand
 * 2026-11-18): warmes Fast-Schwarz, Crimson-Rot als Akzent, harte 2-px-Kanten,
 * Grossbuchstaben-Labels mit Sperrsatz.
 *
 * **Wichtig zur Initialisierung:** `juce::Colour` hat keinen constexpr-Konstruktor.
 * Jede Farbe wird deshalb direkt aus ihrem Rohwert in `theme::tone` gebaut und
 * niemals aus einer anderen `Colour`. Vorher stand hier
 * `inline const Colour textDim = inkDim;` - das haengt von der Reihenfolge der
 * dynamischen Initialisierung ab und kam in einer Uebersetzungseinheit als
 * `0x00000000` an (drei Knoepfe der FX-Seite hatten dadurch unsichtbare Schrift).
 *
 * Die alten Namen (`panel`, `text`, `textDim`, `grid`, ...) bleiben als Alias
 * erhalten, damit nicht migrierte Stellen weiter kompilieren.
 */
namespace theme
{
    /** Rohwerte: die einzige Stelle, an der Farbzahlen stehen. */
    namespace tone
    {
        // Flaechen (warmes Schwarz aus dem Brand Kit)
        inline constexpr juce::uint32 background     = 0xff0b0908;
        inline constexpr juce::uint32 surface        = 0xff151110;
        inline constexpr juce::uint32 surfaceAlt     = 0xff1c1614;
        inline constexpr juce::uint32 surfaceRaised  = 0xff241b19;
        inline constexpr juce::uint32 surfaceDeep    = 0xff080706;
        inline constexpr juce::uint32 hairline       = 0xff2a1f1d;
        inline constexpr juce::uint32 hairlineBright = 0xff3d2c29;

        // Text
        inline constexpr juce::uint32 ink      = 0xffede8e4;
        inline constexpr juce::uint32 inkDim   = 0xffa89f9a;
        inline constexpr juce::uint32 inkFaint = 0xff6b625e;

        // Akzent
        inline constexpr juce::uint32 accent     = 0xffc4362a;
        inline constexpr juce::uint32 accentText = 0xffd75246;
        inline constexpr juce::uint32 accentDeep = 0xff5c1512;
        inline constexpr juce::uint32 onAccent   = 0xffffffff;

        // Status
        inline constexpr juce::uint32 ok    = 0xff5aa86e;
        inline constexpr juce::uint32 warn  = 0xffd9a441;
        inline constexpr juce::uint32 error = 0xffe0503c;

        // Rollenfarben (gedaempfte Ember-Rampe)
        inline constexpr juce::uint32 rolePunch      = 0xffd1483a;
        inline constexpr juce::uint32 rolePunchEnh   = 0xffe2705a;
        inline constexpr juce::uint32 roleCrunch     = 0xffd98a3f;
        inline constexpr juce::uint32 roleRumble     = 0xff3f7f8c;
        inline constexpr juce::uint32 roleRumbleEnh  = 0xff55a2b4;
        inline constexpr juce::uint32 roleClick      = 0xffd9b04a;
        inline constexpr juce::uint32 roleTop        = 0xff7d9e63;
        inline constexpr juce::uint32 roleSchranzEnh = 0xffa7607a;
        inline constexpr juce::uint32 roleNone       = 0xff6b625e;
    } // namespace tone

    // --- Flaechen ----------------------------------------------------------
    inline const juce::Colour background    { tone::background };
    inline const juce::Colour surface       { tone::surface };
    inline const juce::Colour surfaceAlt    { tone::surfaceAlt };
    inline const juce::Colour surfaceRaised { tone::surfaceRaised };
    inline const juce::Colour surfaceDeep   { tone::surfaceDeep };
    inline const juce::Colour hairline      { tone::hairline };
    inline const juce::Colour hairlineBright{ tone::hairlineBright };

    // --- Text --------------------------------------------------------------
    inline const juce::Colour ink      { tone::ink };
    inline const juce::Colour inkDim   { tone::inkDim };
    inline const juce::Colour inkFaint { tone::inkFaint };

    // --- Akzent ------------------------------------------------------------
    inline const juce::Colour accent     { tone::accent };
    inline const juce::Colour accentText { tone::accentText };
    inline const juce::Colour accentDeep { tone::accentDeep };
    inline const juce::Colour onAccent   { tone::onAccent };

    // --- Status ------------------------------------------------------------
    inline const juce::Colour ok    { tone::ok };
    inline const juce::Colour warn  { tone::warn };
    inline const juce::Colour error { tone::error };

    // --- Rollenfarben ------------------------------------------------------
    inline const juce::Colour rolePunch      { tone::rolePunch };
    inline const juce::Colour rolePunchEnh   { tone::rolePunchEnh };
    inline const juce::Colour roleCrunch     { tone::roleCrunch };
    inline const juce::Colour roleRumble     { tone::roleRumble };
    inline const juce::Colour roleRumbleEnh  { tone::roleRumbleEnh };
    inline const juce::Colour roleClick      { tone::roleClick };
    inline const juce::Colour roleTop        { tone::roleTop };
    inline const juce::Colour roleSchranzEnh { tone::roleSchranzEnh };
    inline const juce::Colour roleNone       { tone::roleNone };

    // --- Alte Namen (bleiben gueltig, je direkt aus dem Rohwert) -----------
    inline const juce::Colour panel     { tone::surface };
    inline const juce::Colour panelAlt  { tone::surfaceAlt };
    inline const juce::Colour panelDeep { tone::surfaceDeep };
    inline const juce::Colour accentDim { tone::accentDeep };
    inline const juce::Colour text      { tone::ink };
    inline const juce::Colour textDim   { tone::inkDim };
    inline const juce::Colour grid      { tone::hairline };
    inline const juce::Colour bandLow   { tone::roleRumble };
    inline const juce::Colour bandMid   { tone::roleTop };
    inline const juce::Colour bandHigh  { tone::roleClick };

    // --- Radien (Brand: 2 px, hart) ----------------------------------------
    inline constexpr float radius       = 2.0f;
    inline constexpr float radiusSmall  = 1.5f;
    inline constexpr float radiusLarge  = 3.0f;

    // --- Masse -------------------------------------------------------------
    inline constexpr int headerHeight    = 64;
    inline constexpr int footerHeight    = 26;
    inline constexpr int sidebarWidth    = 210;
    inline constexpr int toolbarHeight   = 44;
    inline constexpr int cardHeaderH     = 26;
    inline constexpr int cardGap         = 10;
    inline constexpr int cardPadding     = 12;
    inline constexpr int knobSize        = 46;
    inline constexpr int knobCols        = 6;
    inline constexpr int knobRowHeight   = 66;
    inline constexpr int sectionGap      = 12;

    // --- Typografie --------------------------------------------------------
    /** Grosse Auszeichnung (Bebas, 30 px). */
    inline juce::Font titleFont()
    {
        return fonts::displayTracked (30.0f, 0.02f);
    }

    /** Abschnitts-Ueberschrift (Archivo 700, Sperrsatz). */
    inline juce::Font sectionFont()
    {
        return fonts::headingTracked (10.5f, 0.14f);
    }

    /** Kartentitel (Archivo 600). */
    inline juce::Font cardTitleFont()
    {
        return fonts::label (12.5f);
    }

    /** Fliesstext (Archivo 400). */
    inline juce::Font bodyFont()
    {
        return fonts::body (12.5f);
    }

    /** Kleine Nebenzeile (Archivo 500). */
    inline juce::Font smallFont()
    {
        return fonts::bodyStrong (10.5f);
    }

    /** Mikro-Label mit Brand-Sperrsatz. */
    inline juce::Font microFont()
    {
        return fonts::labelTracked (9.0f, 0.16f);
    }

    /** Fliesstext in einer bestimmten Groesse (Archivo 400). */
    inline juce::Font bodyAt (float height)   { return fonts::body (height); }

    /** Betonte Zeile in einer bestimmten Groesse (Archivo 500). */
    inline juce::Font strongAt (float height) { return fonts::bodyStrong (height); }

    /** Beschriftung in einer bestimmten Groesse (Archivo 600). */
    inline juce::Font labelAt (float height)  { return fonts::label (height); }

    /** Label mit Brand-Sperrsatz (Standard fuer Ueberschriften im UI). */
    inline juce::Font trackedFont (float height = 10.0f, float em = 0.14f)
    {
        return fonts::labelTracked (height, em);
    }

    /** Grosse Zahl im Display-Schnitt (BPM, Werte). */
    inline juce::Font numberFont (float height = 17.0f)
    {
        return fonts::displayTracked (height, 0.04f);
    }

    // --- Zeichnen ----------------------------------------------------------

    /** Einfache Flaeche mit optionalem Rahmen (Ersatz fuer paintPanel). */
    inline void paintSurface (juce::Graphics& g, juce::Rectangle<float> area,
                              juce::Colour fill, float corner = radius)
    {
        if (area.isEmpty())
            return;

        g.setColour (fill);
        g.fillRoundedRectangle (area, corner);
    }

    /** Flaeche mit 1-px-Haarlinie. */
    inline void paintPanel (juce::Graphics& g, juce::Rectangle<float> area,
                            juce::Colour fill, float corner = radius)
    {
        if (area.isEmpty())
            return;

        paintSurface (g, area, fill, corner);

        g.setColour (hairline);
        g.drawRoundedRectangle (area.reduced (0.5f), corner, 1.0f);
    }

    /**
     * Leicht erhabene Flaeche: oben einen Hauch heller, nach unten dunkler.
     * Das ersetzt Schatten (das Brand Kit benutzt keine Glows).
     */
    inline void paintRaised (juce::Graphics& g, juce::Rectangle<float> area,
                             juce::Colour fill, float corner = radius)
    {
        if (area.isEmpty())
            return;

        g.setGradientFill (juce::ColourGradient (fill.brighter (0.055f), area.getTopLeft(),
                                                 fill.darker (0.10f), area.getBottomLeft(),
                                                 false));
        g.fillRoundedRectangle (area, corner);

        g.setColour (hairline);
        g.drawRoundedRectangle (area.reduced (0.5f), corner, 1.0f);
    }

    /** Vertiefte Flaeche (Regler-Rahmen, Wellenform-Fenster). */
    inline void paintWell (juce::Graphics& g, juce::Rectangle<float> area,
                           float corner = radius)
    {
        if (area.isEmpty())
            return;

        paintSurface (g, area, surfaceDeep, corner);

        g.setColour (juce::Colour (0x66000000));
        g.drawRoundedRectangle (area.reduced (0.5f), corner, 1.0f);
    }

    /** 1-px-Trennlinie waagerecht. */
    inline void drawRuleH (juce::Graphics& g, float x0, float x1, float y,
                           juce::Colour colour = hairline)
    {
        g.setColour (colour);
        g.fillRect (juce::Rectangle<float> (x0, y, x1 - x0, 1.0f));
    }

    /** 1-px-Trennlinie senkrecht. */
    inline void drawRuleV (juce::Graphics& g, float x, float y0, float y1,
                           juce::Colour colour = hairline)
    {
        g.setColour (colour);
        g.fillRect (juce::Rectangle<float> (x, y0, 1.0f, y1 - y0));
    }

    /** Kleines Label im Brand-Sperrsatz, linksbuendig. */
    inline void drawLabel (juce::Graphics& g, const juce::String& textValue,
                           juce::Rectangle<int> area, juce::Colour colour,
                           juce::Justification justification = juce::Justification::centredLeft)
    {
        g.setFont (sectionFont());
        g.setColour (colour);
        g.drawText (textValue.toUpperCase(), area, justification, false);
    }

    /** Logarithmische Abbildung [minHz, maxHz] -> [0, 1]. */
    inline float freqToNorm (double hz, double minHz, double maxHz) noexcept
    {
        const auto lo = std::log (juce::jmax (1.0, minHz));
        const auto hi = std::log (juce::jmax (lo + 1.0, maxHz));
        const auto v  = std::log (juce::jlimit (minHz, maxHz, hz));

        return (float) ((v - lo) / (hi - lo));
    }

    /** Umkehrung von freqToNorm(). */
    inline double normToFreq (float norm, double minHz, double maxHz) noexcept
    {
        const auto lo = std::log (juce::jmax (1.0, minHz));
        const auto hi = std::log (juce::jmax (lo + 1.0, maxHz));

        return std::exp (lo + juce::jlimit (0.0f, 1.0f, norm) * (float) (hi - lo));
    }
} // namespace theme

} // namespace bfka::ui
