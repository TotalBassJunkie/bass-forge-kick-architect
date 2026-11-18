// B-160: Gebrandetes LookAndFeel fuer alle JUCE-Standardkomponenten.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bfka::ui
{

/**
 * Ein LookAndFeel fuer das gesamte Plugin.
 *
 * Ohne eigenen LookAndFeel zeichnet JUCE Knoepfe, Regler, Comboboxen und Menues
 * im Studio-Default: graue Kaesten mit runden Ecken, Systemschrift, harte
 * Verlaeufe. Das war der Hauptgrund, warum das Plugin "nach JUCE" aussah.
 *
 * Hier bekommt jede Standardkomponente die Formsprache des Brand Kits:
 *  - harte 2-px-Kanten, 1-px-Haarlinien, keine Schatten
 *  - warmes Schwarz (`theme::surface`, `theme::surfaceAlt`)
 *  - Grossbuchstaben-Labels mit Sperrsatz in Archivo
 *  - Crimson nur als Akzent (Wert, Auswahl, aktiver Zustand)
 *
 * Wichtig: Die vom Aufrufer gesetzten `Colour`-IDs bleiben wirksam. Der
 * LookAndFeel entscheidet ueber Geometrie, Schrift und Rahmen; die Farbe einer
 * Komponente darf weiterhin ueber `setColour()` gesteuert werden (z. B. MUTE
 * rot, SOLO gruen). Deshalb wird `backgroundColour` benutzt und nicht ersetzt.
 *
 * Lebenszeit: eine Instanz pro Prozess, nie abgebaut (`get()`). Ein Editor
 * setzt sie mit `setLookAndFeel()` und nimmt sie im Destruktor ueber
 * `setLookAndFeel (nullptr)` wieder zurueck - so bleibt ein Test, der mehrere
 * Editoren baut, unkritisch.
 */
class BrandLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    BrandLookAndFeel();
    ~BrandLookAndFeel() override = default;

    /** Prozessweite Instanz. */
    static BrandLookAndFeel& get();

    // --- Schrift -----------------------------------------------------------
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getPopupMenuFont() override;

    // --- Knoepfe -----------------------------------------------------------
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&,
                         bool shouldDrawButtonAsHighlighted,
                         bool shouldDrawButtonAsDown) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&,
                           bool shouldDrawButtonAsHighlighted,
                           bool shouldDrawButtonAsDown) override;
    void drawTickBox (juce::Graphics&, juce::Component&, float x, float y, float w, float h,
                      bool ticked, bool isEnabled, bool shouldDrawButtonAsHighlighted,
                      bool shouldDrawButtonAsDown) override;

    // --- Regler ------------------------------------------------------------
    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPosProportional, float rotaryStartAngle,
                           float rotaryEndAngle, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;

    // --- Auswahl, Menue, Scrollen -----------------------------------------
    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH,
                       juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area,
                            bool isSeparator, bool isActive, bool isHighlighted, bool isTicked,
                            bool hasSubMenu, const juce::String& text,
                            const juce::String& shortcutKeyText, const juce::Drawable* icon,
                            const juce::Colour* textColour) override;
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height,
                        bool isScrollbarVertical, int thumbStartPosition, int thumbSize,
                        bool isMouseOver, bool isMouseDown) override;

    // --- Textfelder, Tooltip ----------------------------------------------
    void fillTextEditorBackground (juce::Graphics&, int width, int height,
                                   juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int width, int height,
                                juce::TextEditor&) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BrandLookAndFeel)
};

} // namespace bfka::ui
