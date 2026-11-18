// B-160: Vektor-Icons (16x16-Raster) im Brand-Stil.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bfka::ui::icons
{

/**
 * Icons des Plugins.
 *
 * Warum eigene Pfade und keine Font-Glyphen: Emoji oder Unicode-Symbole haengen
 * von der installierten Schrift ab, sind unterschiedlich dick und passen nicht
 * zum 2-px-Raster des Brand Kits. Diese Pfade sind auf einem 16x16-Raster
 * definiert, werden auf die gewuenschte Groesse skaliert und mit der
 * Akzentfarbe gezeichnet.
 */
enum class Glyph
{
    play,
    loop,
    trash,
    lock,
    power,
    headphones,
    chevronLeft,
    chevronRight,
    chevronDown,
    chevronUp,
    plus,
    cross,
    search,
    gear,
    library,
    folder,
    download,
    dice,
    sliders,
    waveform,
    keyboard,
    check,
    dots,
    bypass,
    zoom
};

/** Pfad im 16x16-Raster. */
juce::Path buildPath (Glyph glyph);

/**
 * Zeichnet ein Icon zentriert in `area`. `thickness` ist die Strichstaerke in
 * Pixeln der Zielgroesse (Standard: 1.5).
 */
void draw (juce::Graphics& g, Glyph glyph, juce::Rectangle<float> area,
           juce::Colour colour, float thickness = 1.5f);

} // namespace bfka::ui::icons
