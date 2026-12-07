// B-82: Linke Style-Sidebar der KICK-Seite.
#include "ui/StyleSidebar.h"

#include "library/StyleModel.h"
#include "library/UserStyles.h"
#include "ui/UiTheme.h"

#include <juce_graphics/juce_graphics.h>

namespace bfka
{

namespace
{
    constexpr int kPad          = 10;
    constexpr int kHeaderHeight = 20;
    constexpr int kRandomHeight = 30;
    constexpr int kGroupLabel   = 14;
    constexpr int kChaosHeight  = 24;
    constexpr int kAddHeight    = 24;
    constexpr int kRowHeight    = 26;
    constexpr int kGap          = 6;

    /** N20: gemeinsame Zeilenaufteilung fuer paint() und resized(), damit beide
        nie auseinanderlaufen. */
    struct Regions
    {
        juce::Rectangle<int> header, randomize, chaosLabel, chaosArea, listHeader, rest;
    };

    Regions computeRegions (juce::Rectangle<int> local)
    {
        Regions r;
        auto area = local.reduced (kPad, kPad - 2);

        r.header = area.removeFromTop (kHeaderHeight);
        area.removeFromTop (kGap);

        r.randomize = area.removeFromTop (kRandomHeight);
        area.removeFromTop (kGap + 2);

        r.chaosLabel = area.removeFromTop (kGroupLabel);
        area.removeFromTop (2);

        r.chaosArea = area.removeFromTop (2 * kChaosHeight + 4);
        area.removeFromTop (kGap + 2);

        r.listHeader = area.removeFromTop (16);
        area.removeFromTop (2);

        r.rest = area;
        return r;
    }
} // namespace

// --- Listenmodell ----------------------------------------------------------

class StyleSidebar::StyleListModel final : public juce::ListBoxModel
{
public:
    explicit StyleListModel (StyleSidebar& ownerToUse) : owner (ownerToUse) {}

    int getNumRows() override { return owner.rowCount(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height,
                           bool rowIsSelected) override
    {
        if (row < 0 || row >= owner.rowCount())
            return;

        const auto isFree   = (row == 0);
        const auto isActive = (owner.rowStyleId (row) == owner.activeStyle());
        const auto area     = juce::Rectangle<int> (0, 0, width, height);

        // Zeilen-Flaechen: aktiv > Auswahl > Ruhe. Alles bleibt flach (Brand:
        // keine Verlaeufe in Listen, keine Schatten).
        if (isActive)
        {
            g.setColour (ui::theme::surfaceRaised);
            g.fillRect (area);

            g.setColour (owner.accent());
            g.fillRect (area.getX(), area.getY(), 2, area.getHeight());
        }
        else if (rowIsSelected)
        {
            g.setColour (ui::theme::surface);
            g.fillRect (area);
        }

        // Trennlinie nur zwischen Stil-Zeilen, nicht ueber FREE BUILD.
        if (! isFree)
        {
            g.setColour (ui::theme::hairline.withAlpha (0.55f));
            g.fillRect (area.getX() + 10, area.getBottom() - 1, width - 14, 1);
        }

        const auto colour = isActive ? ui::theme::ink
                                     : (isFree ? ui::theme::inkDim : ui::theme::inkFaint);

        g.setFont (isFree ? ui::theme::trackedFont (9.5f, 0.14f)
                          : ui::theme::bodyAt (11.5f));
        g.setColour (colour);
        g.drawText (owner.rowName (row), area.reduced (12, 0).withTrimmedRight (6),
                    juce::Justification::centredLeft, false);

        if (isActive)
        {
            // Punkt rechts: zeigt die aktive Zeile auch bei gescrollter Liste.
            g.setColour (owner.accent());
            g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f)
                               .withCentre ({ (float) area.getRight() - 12.0f,
                                              (float) area.getCentreY() }));
        }
    }

    void listBoxItemClicked (int row, const juce::MouseEvent&) override
    {
        chooseRow (row);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        chooseRow (row);
    }

private:
    /** Klick/Doubleclick: uebernimmt die Zeile und meldet sie nach aussen.
        Die Auswahl selbst hat der ListBox bereits gesetzt; ein zusaetzliches
        selectRow() aus dem Callback heraus waere re-entrant. */
    void chooseRow (int row)
    {
        if (row < 0 || row >= owner.rowCount())
            return;

        owner.activeId = owner.rowStyleId (row);
        owner.list.repaint();
        owner.repaint();

        if (owner.onStyleSelected)
            owner.onStyleSelected (owner.activeId);
    }

    StyleSidebar& owner;
};

// --- StyleSidebar ----------------------------------------------------------

StyleSidebar::StyleSidebar()
{
    listModel = std::make_unique<StyleListModel> (*this);
    list.setModel (listModel.get());
    list.setRowHeight (kRowHeight);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    list.setOutlineThickness (0);
    list.setRowSelectedOnMouseDown (true);
    addAndMakeVisible (list);

    // Ohne genres.json bleibt die Liste bis auf FREE BUILD leer. Das ist ein
    // Zustand, kein Fehler - der Hinweis sagt, was fehlt, statt eine leere
    // Flaeche zu zeigen.
    emptyHint.setText ("Noch keine Styles installiert.", juce::dontSendNotification);
    emptyHint.setFont (ui::theme::bodyAt (10.5f));
    emptyHint.setColour (juce::Label::textColourId, ui::theme::inkFaint);
    emptyHint.setJustificationType (juce::Justification::topLeft);
    emptyHint.setInterceptsMouseClicks (false, false);
    addChildComponent (emptyHint);

    randomizeButton.setActiveColour (ui::theme::accent);
    randomizeButton.setGlyphSize (13.0f);
    randomizeButton.setTooltip ("Style-Regeln auf die Slots wuerfeln");
    randomizeButton.onClick = [this]
    {
        if (onRandomizeRequested)
            onRandomizeRequested();
    };
    addAndMakeVisible (randomizeButton);

    // "+ ADD STYLE" hat (noch) keinen Callback im Vertrag; der Knopf bleibt
    // sichtbar, ist aber als "nicht verbunden" gezeichnet (deaktiviert).
    addStyleButton.setEnabled (false);
    addStyleButton.setTooltip ("Eigene Styles anlegen (folgt mit dem Style-Editor)");
    addStyleButton.setColour (juce::TextButton::buttonColourId, ui::theme::surfaceDeep);
    addStyleButton.setColour (juce::TextButton::textColourOffId, ui::theme::inkFaint);
    addAndMakeVisible (addStyleButton);

    // CHAOS startet aus: die vier Bereiche sind im Modell voreingestellt true,
    // die Engine dahinter ist aber noch nicht angebunden. Ein Schalter, der
    // "an" zeigt und nichts tut, waere eine Luege im UI.
    chaosFlags = ChaosFlags { false, false, false, false };

    auto setupChaos = [this] (juce::TextButton& button, bool ChaosFlags::* flag)
    {
        button.setClickingTogglesState (true);
        button.setColour (juce::TextButton::buttonColourId, ui::theme::surfaceDeep);
        button.setColour (juce::TextButton::buttonOnColourId, ui::theme::accent);
        button.setColour (juce::TextButton::textColourOffId, ui::theme::inkFaint);
        button.setColour (juce::TextButton::textColourOnId, ui::theme::onAccent);

        button.setToggleState (chaosFlags.*flag, juce::dontSendNotification);

        auto* buttonPtr = &button;   // Zeiger, nicht Referenz: der Callback lebt laenger.

        button.onClick = [this, buttonPtr, flag]
        {
            chaosFlags.*flag = buttonPtr->getToggleState();

            if (onChaosToggled)
                onChaosToggled (chaosFlags);

            repaint();
        };

        addAndMakeVisible (button);
    };

    setupChaos (chaosPitch,   &ChaosFlags::pitch);
    setupChaos (chaosStretch, &ChaosFlags::stretch);
    setupChaos (chaosChain,   &ChaosFlags::fxChain);
    setupChaos (chaosModules, &ChaosFlags::fxModules);
}

StyleSidebar::~StyleSidebar()
{
    // Das Listenmodell haelt eine Referenz auf *this; vor dem Abbau abhaengen.
    list.setModel (nullptr);
}

void StyleSidebar::setModel (const StyleModel* model, const UserStyles* userStyles)
{
    styleIds.clear();
    styleNames.clear();

    if (model != nullptr)
    {
        for (const auto& styleDef : model->styles())
        {
            styleIds.push_back (styleDef.id);
            styleNames.push_back (styleDef.display.isNotEmpty() ? styleDef.display
                                                                : styleDef.id);
        }
    }

    if (userStyles != nullptr)
    {
        for (const auto& userStyle : userStyles->entries())
        {
            styleIds.push_back (userStyle.id);
            styleNames.push_back (userStyle.name.isNotEmpty() ? userStyle.name
                                                              : userStyle.id);
        }
    }

    emptyHint.setVisible (styleIds.empty());

    if (listModel != nullptr)
        list.updateContent();

    list.repaint();
    repaint();
}

void StyleSidebar::setActiveStyle (const juce::String& styleId)
{
    activeId = styleId;

    int row = 0;

    if (styleId.isNotEmpty())
    {
        row = -1;

        for (int i = 0; i < (int) styleIds.size(); ++i)
        {
            if (styleIds[(size_t) i] == styleId)
            {
                row = i + 1;
                break;
            }
        }
    }

    // Auswahl ohne Callback: selectRow() meldet nichts nach aussen.
    if (row >= 0 && row < rowCount())
        list.selectRow (row);
    else
        list.deselectAllRows();

    repaint();
}

juce::String StyleSidebar::activeStyle() const
{
    return activeId;
}

void StyleSidebar::setAccentFor (juce::Colour accent)
{
    accentColour = accent;
    randomizeButton.setActiveColour (accent);
    repaint();
}

juce::Colour StyleSidebar::accent() const
{
    return accentColour;
}

void StyleSidebar::setRollCount (int count)
{
    rollCounter = juce::jmax (0, count);
    repaint();
}

int StyleSidebar::rollCount() const noexcept
{
    return rollCounter;
}

int StyleSidebar::rowCount() const
{
    return 1 + (int) styleIds.size();
}

juce::String StyleSidebar::rowName (int row) const
{
    if (row == 0)
        return "FREE BUILD";

    const auto index = row - 1;

    if (index >= 0 && index < (int) styleNames.size())
        return styleNames[(size_t) index];

    return {};
}

juce::String StyleSidebar::rowStyleId (int row) const
{
    if (row <= 0)
        return {};

    const auto index = row - 1;

    if (index < (int) styleIds.size())
        return styleIds[(size_t) index];

    return {};
}

int StyleSidebar::preferredWidth() const noexcept
{
    return ui::theme::sidebarWidth;
}

void StyleSidebar::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    // Leiste liegt eine Stufe ueber dem Seitenhintergrund, mit Haarlinie rechts.
    g.setColour (ui::theme::surfaceAlt);
    g.fillRect (bounds);

    g.setColour (ui::theme::hairline);
    g.fillRect (juce::Rectangle<float> (bounds.getRight() - 1.0f, bounds.getY(), 1.0f,
                                        bounds.getHeight()));

    const auto regions = computeRegions (getLocalBounds());

    // --- Kopfzeile: "STYLE" links, Roll-Zaehler rechts --------------------
    const auto header = regions.header;

    g.setFont (ui::theme::sectionFont());
    g.setColour (ui::theme::inkDim);
    g.drawText ("STYLE", header, juce::Justification::centredLeft, false);

    g.setFont (ui::theme::microFont());
    g.setColour (rollCounter > 0 ? ui::theme::accentText : ui::theme::inkFaint);
    g.drawText ("ROLLS " + juce::String (rollCounter), header,
                juce::Justification::centredRight, false);

    // --- CHAOS-Gruppenlabel (die Knoepfe selbst sind Kinder) --------------
    g.setFont (ui::theme::microFont());
    g.setColour (ui::theme::inkFaint);
    g.drawText ("CHAOS", regions.chaosLabel, juce::Justification::centredLeft, false);

    // --- Listenkopf -------------------------------------------------------
    const auto listHeader = regions.listHeader;

    g.setFont (ui::theme::microFont());
    g.setColour (ui::theme::inkFaint);
    g.drawText ("STYLES", listHeader, juce::Justification::centredLeft, false);

    g.setColour (ui::theme::hairline);
    g.fillRect (juce::Rectangle<float> ((float) listHeader.getX(),
                                        (float) listHeader.getBottom(), (float) listHeader.getWidth(),
                                        1.0f));
}

juce::Rectangle<int> StyleSidebar::chaosLabelBounds() const
{
    return computeRegions (getLocalBounds()).chaosLabel;
}

juce::Rectangle<int> StyleSidebar::chaosButtonsBounds() const
{
    return computeRegions (getLocalBounds()).chaosArea;
}

void StyleSidebar::resized()
{
    const auto regions = computeRegions (getLocalBounds());
    auto area = regions.rest;

    randomizeButton.setBounds (regions.randomize);

    auto chaos = regions.chaosArea;

    const auto halfWidth = (chaos.getWidth() - 4) / 2;
    const auto placeChaos = [&chaos, halfWidth] (juce::TextButton& left, juce::TextButton& right)
    {
        auto row = chaos.removeFromTop (kChaosHeight);

        left.setBounds (row.removeFromLeft (halfWidth));
        right.setBounds (row.removeFromRight (halfWidth));
    };

    placeChaos (chaosPitch, chaosStretch);
    area.removeFromTop (4);
    placeChaos (chaosChain, chaosModules);

    // Liste + "+ ADD STYLE" unten (Listenkopf wird gemalt).
    addStyleButton.setBounds (area.removeFromBottom (kAddHeight));
    area.removeFromBottom (kGap);

    list.setBounds (area);

    // Hinweis sitzt unter der FREE-BUILD-Zeile, nicht darueber.
    emptyHint.setBounds (area.withTrimmedTop (kRowHeight + 6).withTrimmedLeft (10));
}

} // namespace bfka
