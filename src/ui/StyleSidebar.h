// B-82: Linke Style-Sidebar der KICK-Seite.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

#include "library/ChaosEngine.h"
#include "ui/IconButton.h"

namespace bfka
{

class StyleModel;
class UserStyles;

/**
 * Linke Leiste der KICK-Seite (Ticket B-82, neu gestaltet in B-160).
 *
 * Sie ist der Startpunkt der Arbeit: oben das Wuerfeln (RANDOMIZE), darunter
 * die vier CHAOS-Bereiche, dann die Stil-Liste (FREE BUILD + Factory + eigene)
 * und unten "+ ADD STYLE".
 *
 * Vorher lagen ROLL, ADD STYLE und die CHAOS-Knoepfe als gleich grosse,
 * gleich helle Bloecke uebereinander, und die Liste war ohne Modell leer. Jetzt
 * gibt es eine klare Rangfolge: eine Hauptaktion (RANDOMIZE), eine
 * Einstellungsgruppe (CHAOS) und eine Liste, die den Rest der Hoehe bekommt.
 *
 * Breite 210 px; nur Message-Thread.
 */
class StyleSidebar final : public juce::Component
{
public:
    StyleSidebar();
    ~StyleSidebar() override;

    /** Beide Zeiger duerfen nullptr sein (dann nur FREE BUILD). */
    void setModel (const StyleModel* model, const UserStyles* userStyles);

    void setActiveStyle (const juce::String& styleId);
    juce::String activeStyle() const;

    void setAccentFor (juce::Colour accent);
    juce::Colour accent() const;

    /** Roll-Zaehler (Anzeige "ROLLS 3"). */
    void setRollCount (int count);
    int  rollCount() const noexcept;

    /** Anzahl der Zeilen in der Liste inkl. FREE BUILD. */
    int rowCount() const;
    /** Anzeigename der Zeile (Diagnose/Test). */
    juce::String rowName (int row) const;
    /** Style-Id der Zeile; "" bei FREE BUILD. */
    juce::String rowStyleId (int row) const;

    int preferredWidth() const noexcept;   ///< 210

    /** N20: Bereich des gemalten "CHAOS"-Gruppenlabels bzw. der Chaos-Knoepfe
        (Diagnose/Test, dieselbe Aufteilung wie paint()/resized()). */
    juce::Rectangle<int> chaosLabelBounds() const;
    juce::Rectangle<int> chaosButtonsBounds() const;

    std::function<void (const juce::String& styleId)> onStyleSelected;   // "" = FREE BUILD
    std::function<void()>                   onRandomizeRequested;
    std::function<void (ChaosFlags)>         onChaosToggled;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class StyleListModel;
    std::unique_ptr<StyleListModel> listModel;

    juce::ListBox    list { "Styles", nullptr };

    /** Hinweis unter FREE BUILD, solange keine Factory-Styles geladen sind. */
    juce::Label      emptyHint;
    ui::IconButton       randomizeButton { ui::icons::Glyph::dice, "RANDOMIZE", ui::IconButton::Style::filled };
    juce::TextButton addStyleButton  { "+ ADD STYLE" };
    juce::TextButton chaosPitch   { "PITCH" };
    juce::TextButton chaosStretch { "STRETCH" };
    juce::TextButton chaosChain   { "CHAIN" };
    juce::TextButton chaosModules { "MODULES" };

    std::vector<juce::String> styleIds, styleNames;
    juce::String activeId;
    juce::Colour accentColour { 0xffc4362a };
    int rollCounter = 0;
    ChaosFlags chaosFlags;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StyleSidebar)
};

} // namespace bfka
