// B-160: Eingebettete Brand-Schriften (Archivo + Bebas Neue).
#pragma once

#include <juce_graphics/juce_graphics.h>

namespace bfka::ui::fonts
{

/**
 * Zugriff auf die im Binaerartefakt eingebetteten Schriften.
 *
 * Das Brand Kit der Website benutzt fuer Fliesstext **Archivo** und fuer
 * Auszeichnung/Display **Bebas Neue** (beide OFL). Sie liegen unter
 * `resources/fonts/` und werden per `juce_add_binary_data` mitgeliefert, weil
 * ein VST3 seine Dateien nicht neben sich erwarten darf.
 *
 * Die Typefaces entstehen beim ersten Zugriff und werden danach geteilt; das
 * Laden ist damit einmalig teuer und danach gratis. Alle Funktionen sind
 * thread-safe genug fuer den Message-Thread (JUCE baut Typefaces intern
 * referenzgezaehlt auf).
 *
 * Wichtig: Die Zeiger bleiben Eigentum dieser Datei. Nicht freigeben.
 */
juce::Typeface::Ptr archivoRegular();
juce::Typeface::Ptr archivoMedium();
juce::Typeface::Ptr archivoSemiBold();
juce::Typeface::Ptr archivoBold();

/** Bebas Neue: stark kondensierte Display-Schrift fuer Titel und Zahlen. */
juce::Typeface::Ptr bebasDisplay();

/** true, wenn die Schriften geladen werden konnten (Diagnose/Test). */
bool fontsAvailable();

// --- Bequeme Font-Konstruktion -------------------------------------------

/** Fliesstext (Archivo, 400). */
juce::Font body (float height);

/** Betonte Zeile (Archivo, 500). */
juce::Font bodyStrong (float height);

/** Beschriftung, Knopftext (Archivo, 600). */
juce::Font label (float height);

/** Ueberschrift, stark (Archivo, 700). */
juce::Font heading (float height);

/** Display in Bebas Neue (Titel, grosse Zahlen). */
juce::Font display (float height);

/**
 * Dieselben Schnitte mit Sperrsatz (Tracking).
 *
 * `emTracking` ist der Abstand je Zeichen in em (0.14 = Brand-Vorgabe fuer
 * kleine Grossbuchstaben-Labels). JUCE rechnet beim Kerning in Fonthoehen,
 * deshalb wird der Wert hier auf die Hoehe umgerechnet.
 */
juce::Font labelTracked (float height, float emTracking);
juce::Font headingTracked (float height, float emTracking);
juce::Font displayTracked (float height, float emTracking);
juce::Font bodyTracked (float height, float emTracking);

} // namespace bfka::ui::fonts
