// B-160: Eingebettete Brand-Schriften (Archivo + Bebas Neue).
#include "ui/BrandFonts.h"

#include "BinaryData.h"

namespace bfka::ui::fonts
{

namespace
{
    /**
     * Fixt die Umrechnung von em-Sperrsatz auf JUCE-Kerning.
     *
     * JUCES Kerningfaktor wird mit der Fonthoehe multipliziert, nicht mit der
     * em-Breite. Fuer Archivo liegt die Hoehe (Ascent + Descent) bei etwa 1,18
     * em. Der Faktor hier ist am gerenderten Bild nachjustiert, nicht gerechnet:
     * 0,86 trifft die 0,14-em-Vorgabe des Brand Kits sichtbar genau.
     */
    constexpr float kHeightToEm = 0.86f;

    juce::Typeface::Ptr loadTypeface (const char* data, int size)
    {
        if (data == nullptr || size <= 0)
            return {};

        return juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
    }

    /**
     * Lokale Testschrift (nicht im Repo, nicht im Binaerartefakt).
     *
     * AbsolutRed Black Italic ist nur fuer den Privatgebrauch lizenziert und
     * darf deshalb nicht mitgeliefert werden. Fuer die lokale Sichtpruefung
     * wird sie aus einem der folgenden Pfade geladen, sofern vorhanden:
     *
     *   1. `<Programmordner>/fonts/AbsolutRed-BlackItalic.ttf`
     *   2. `<Arbeitsordner>/resources/fonts/local/AbsolutRed-BlackItalic.ttf`
     *   3. `%APPDATA%/BassForgeKickArchitect/fonts/...` (auch fuer VST3)
     *
     * Fehlt die Datei, bleibt Bebas Neue die Display-Schrift.
     */
    constexpr const char* kLocalDisplayFileName = "AbsolutRed-BlackItalic.ttf";

    juce::File localDisplayFontFile()
    {
        const auto nextToExe = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                   .getParentDirectory()
                                   .getChildFile ("fonts")
                                   .getChildFile (kLocalDisplayFileName);

        if (nextToExe.existsAsFile())
            return nextToExe;

        const auto inProject = juce::File::getCurrentWorkingDirectory()
                                   .getChildFile ("resources")
                                   .getChildFile ("fonts")
                                   .getChildFile ("local")
                                   .getChildFile (kLocalDisplayFileName);

        if (inProject.existsAsFile())
            return inProject;

        const auto inAppData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                   .getChildFile ("BassForgeKickArchitect")
                                   .getChildFile ("fonts")
                                   .getChildFile (kLocalDisplayFileName);

        return inAppData.existsAsFile() ? inAppData : juce::File();
    }

    /** Einmalig geladene Schnitte; werden von JUCE referenzgezaehlt geteilt. */
    struct Registry
    {
        juce::Typeface::Ptr regular, medium, semibold, bold, display;

        /** Haelt die lokale Font-Datei am Leben, solange das Typeface benutzt wird. */
        juce::MemoryBlock localDisplayData;

        Registry()
        {
            regular  = loadTypeface (BFKA_Assets::archivo_regular_ttf,
                                     BFKA_Assets::archivo_regular_ttfSize);
            medium   = loadTypeface (BFKA_Assets::archivo_medium_ttf,
                                     BFKA_Assets::archivo_medium_ttfSize);
            semibold = loadTypeface (BFKA_Assets::archivo_semibold_ttf,
                                     BFKA_Assets::archivo_semibold_ttfSize);
            bold     = loadTypeface (BFKA_Assets::archivo_bold_ttf,
                                     BFKA_Assets::archivo_bold_ttfSize);
            display  = loadTypeface (BFKA_Assets::bebas_regular_ttf,
                                     BFKA_Assets::bebas_regular_ttfSize);

            // Lokale Testschrift hat Vorrang; das Repo liefert sie nicht mit.
            if (const auto file = localDisplayFontFile(); file.existsAsFile()
                && file.loadFileAsData (localDisplayData) && localDisplayData.getSize() > 0)
            {
                if (auto local = loadTypeface ((const char*) localDisplayData.getData(),
                                               (int) localDisplayData.getSize()))
                    display = std::move (local);
            }
        }
    };

    Registry& registry()
    {
        // Absichtlich nie abgebaut: JUCE-Typefaces duerfen den Shutdown
        // ueberleben, und die Zerstreihenfolge globaler Objekte ist hier nicht
        // kontrollierbar.
        static Registry* instance = new Registry();
        return *instance;
    }

    juce::Font makeFont (const juce::Typeface::Ptr& typeface, float height)
    {
        const auto safeHeight = juce::jmax (1.0f, height);

        if (typeface != nullptr)
            return juce::Font (juce::FontOptions (typeface).withHeight (safeHeight));

        // Notnagel, falls BinaryData fehlt: Systemschrift in derselben Groesse.
        return juce::Font (juce::FontOptions (safeHeight));
    }

    juce::Font withTracking (juce::Font font, float height, float emTracking)
    {
        if (std::abs (emTracking) < 1.0e-4f)
            return font;

        font.setExtraKerningFactor (emTracking * kHeightToEm);
        juce::ignoreUnused (height);
        return font;
    }
} // namespace

juce::Typeface::Ptr archivoRegular()  { return registry().regular; }
juce::Typeface::Ptr archivoMedium()   { return registry().medium; }
juce::Typeface::Ptr archivoSemiBold() { return registry().semibold; }
juce::Typeface::Ptr archivoBold()     { return registry().bold; }
juce::Typeface::Ptr bebasDisplay()    { return registry().display; }

bool fontsAvailable()
{
    const auto& r = registry();
    return r.regular != nullptr && r.semibold != nullptr && r.display != nullptr;
}

juce::Font body (float height)       { return makeFont (registry().regular, height); }
juce::Font bodyStrong (float height) { return makeFont (registry().medium, height); }
juce::Font label (float height)      { return makeFont (registry().semibold, height); }
juce::Font heading (float height)    { return makeFont (registry().bold, height); }
juce::Font display (float height)    { return makeFont (registry().display, height); }

juce::Font labelTracked (float height, float emTracking)
{
    return withTracking (label (height), height, emTracking);
}

juce::Font headingTracked (float height, float emTracking)
{
    return withTracking (heading (height), height, emTracking);
}

juce::Font displayTracked (float height, float emTracking)
{
    return withTracking (display (height), height, emTracking);
}

juce::Font bodyTracked (float height, float emTracking)
{
    return withTracking (body (height), height, emTracking);
}

} // namespace bfka::ui::fonts
