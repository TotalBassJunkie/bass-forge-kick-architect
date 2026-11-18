// B-160: Gemeinsame Zeichenbausteine (Rollenfarben, Logo, Chips).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/KickState.h"

namespace bfka::ui::paint
{

/** Farbe einer Slot-Rolle aus der Ember-Rampe. */
juce::Colour roleColour (Role role) noexcept;

/** Kurzname der Rolle fuer das Band ("PUNCH", "RUMBLE", ...). */
juce::String roleName (Role role);

// --- Logo ----------------------------------------------------------------

enum class LogoKind
{
    ink,      ///< warme helle Silhouette (Kopfleiste, dunkler Grund)
    accent,   ///< Crimson-Silhouette (Wasserzeichen, Akzentflaechen)
    natural   ///< Originalfarben (nur auf heller Platte benutzen)
};

/**
 * Liefert das eingebettete Logo. Beim ersten Aufruf dekodiert, danach geteilt.
 * Ein leerer Zeiger heisst: Ressource fehlt (dann zeichnet drawLogo nichts).
 */
const juce::Image& logoImage (LogoKind kind);

/**
 * Zeichnet das Logo seitenverhaeltnistreu in `area` (zentriert) und gibt den
 * tatsaechlich benutzten Bereich zurueck.
 */
juce::Rectangle<float> drawLogo (juce::Graphics& g, juce::Rectangle<float> area,
                                 LogoKind kind = LogoKind::ink);

// --- Kleinteile ----------------------------------------------------------

/**
 * Kleines Label-Chip im Brand-Stil: 1-px-Rahmen, Grossbuchstaben, Sperrsatz.
 * `active` fuellt mit der Akzentfarbe.
 */
void drawChip (juce::Graphics& g, juce::Rectangle<float> area,
               const juce::String& textValue, bool active,
               juce::Colour accentColour);

/** Statuspunkt (z. B. "verbunden", "laeuft"). */
void drawDot (juce::Graphics& g, juce::Point<float> centre, float diameter,
              juce::Colour colour);

} // namespace bfka::ui::paint
