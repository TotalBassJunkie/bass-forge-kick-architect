// B-100 - Library-Overlay: vier Tabs, Suche, Vorschau, Favoriten.
#include "ui/overlays/LibraryOverlay.h"

#include "ui/Icons.h"
#include "ui/Accessibility.h"
#include "ui/UiTheme.h"

#include <cmath>
#include <utility>

namespace bfka
{

namespace
{
    constexpr int kTabBarHeight    = 38;
    constexpr int kSearchHeight    = 26;
    constexpr int kOuterInset      = 14;
    constexpr int kTitleReserve    = 150;
    constexpr int kTabGap          = 6;
    constexpr int kRowHeight       = 34;

    /** Fuenfzackiger Stern fuer den Favoriten-Marker. */
    juce::Path makeStar (juce::Rectangle<float> area)
    {
        juce::Path p;
        const auto c  = area.getCentre();
        const auto r  = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f;
        const auto ri = r * 0.45f;

        for (int i = 0; i < 10; ++i)
        {
            const auto radius = (i % 2 == 0) ? r : ri;
            const auto angle  = juce::MathConstants<float>::pi * 0.5f
                              + (float) i * juce::MathConstants<float>::pi / 5.0f;
            const juce::Point<float> pt { c.x + std::sin (angle) * radius,
                                          c.y - std::cos (angle) * radius };

            if (i == 0)
                p.startNewSubPath (pt);
            else
                p.lineTo (pt);
        }

        p.closeSubPath();
        return p;
    }
} // namespace

// ---------------------------------------------------------------------------
// Listenmodell
// ---------------------------------------------------------------------------

class LibraryOverlay::ListModel final : public juce::ListBoxModel
{
public:
    explicit ListModel (LibraryOverlay& o) : owner (o) {}

    int getNumRows() override
    {
        return (int) owner.visible.size();
    }

    void paintListBoxItem (int rowNumber, juce::Graphics& g,
                           int width, int height, bool rowIsSelected) override
    {
        owner.paintRow (rowNumber, g, width, height, rowIsSelected);
    }

    juce::String getNameForRow (int row) override
    {
        return juce::isPositiveAndBelow (row, (int) owner.visible.size())
                   ? owner.visible[(size_t) row].name
                   : juce::String();
    }

    void listBoxItemClicked (int row, const juce::MouseEvent&) override
    {
        if (juce::isPositiveAndBelow (row, (int) owner.visible.size()))
        {
            owner.selected = row;
            owner.list.repaint();
        }
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        owner.activateItem (row);
    }

private:
    LibraryOverlay& owner;
};

// ---------------------------------------------------------------------------
// Aufbau
// ---------------------------------------------------------------------------

LibraryOverlay::LibraryOverlay()
{
    // N37: Gruppe fuer Screenreader. Enter aktiviert den gewaehlten Eintrag, Esc schliesst.
    ui::setAccessibleInfo (*this, "Library", "Presets, sounds, FX chains and own sounds; Enter loads the selected entry");
    setFocusContainerType (FocusContainerType::keyboardFocusContainer);
    setWantsKeyboardFocus (true);

    static const char* const tabNames[4] = { "PRESETS", "SOUNDS", "FX CHAINS", "MY SOUNDS" };

    for (int i = 0; i < 4; ++i)
    {
        auto& b = tabButtons[i];
        b.setButtonText (tabNames[i]);
        b.setColour (juce::TextButton::buttonColourId, ui::theme::panelAlt);
        b.setColour (juce::TextButton::buttonOnColourId, ui::theme::accent);
        b.setColour (juce::TextButton::textColourOffId, ui::theme::textDim);
        b.setColour (juce::TextButton::textColourOnId, ui::theme::onAccent);
        b.setClickingTogglesState (true);
        b.setRadioGroupId (0x4c494252);   // "LIBR"

        if (i == 0)
            b.setConnectedEdges (juce::Button::ConnectedOnRight);
        else if (i == 3)
            b.setConnectedEdges (juce::Button::ConnectedOnLeft);
        else
            b.setConnectedEdges (juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight);

        b.onClick = [this, i] { setTab ((Tab) i); };
        addAndMakeVisible (b);
    }

    searchBox.setTitle ("Search library");
    searchBox.setMultiLine (false);
    searchBox.setReturnKeyStartsNewLine (false);
    searchBox.setColour (juce::TextEditor::backgroundColourId, ui::theme::panelDeep);
    searchBox.setColour (juce::TextEditor::textColourId, ui::theme::text);
    searchBox.setColour (juce::TextEditor::outlineColourId, ui::theme::grid);
    searchBox.setColour (juce::TextEditor::focusedOutlineColourId, ui::theme::accent);
    searchBox.setTextToShowWhenEmpty ("Suchen...", ui::theme::textDim);
    searchBox.onTextChange = [this]
    {
        search = searchBox.getText();
        rebuildFilter();
    };
    addAndMakeVisible (searchBox);

    listModel = std::make_unique<ListModel> (*this);
    list.setTitle ("Library entries");
    list.setModel (listModel.get());
    list.setRowHeight (kRowHeight);
    list.setColour (juce::ListBox::backgroundColourId, ui::theme::panelDeep);
    list.setColour (juce::ListBox::outlineColourId, ui::theme::grid);
    list.setOutlineThickness (1);
    addAndMakeVisible (list);

    selectTab (Tab::presets);
    rebuildFilter();
}

LibraryOverlay::~LibraryOverlay()
{
    list.setModel (nullptr);
}

// ---------------------------------------------------------------------------
// Daten
// ---------------------------------------------------------------------------

void LibraryOverlay::setItems (Tab tab, std::vector<LibraryItem> items)
{
    itemsByTab[(size_t) tab] = std::move (items);
    rebuildFilter();
}

void LibraryOverlay::setTab (Tab tab)
{
    selectTab (tab);
    rebuildFilter();
}

LibraryOverlay::Tab LibraryOverlay::tab() const noexcept
{
    return currentTab;
}

void LibraryOverlay::setSearchText (const juce::String& text)
{
    search = text;

    if (searchBox.getText() != text)
        searchBox.setText (text, juce::dontSendNotification);

    rebuildFilter();
}

juce::String LibraryOverlay::searchText() const
{
    return search;
}

void LibraryOverlay::selectTab (Tab tab)
{
    const int idx = juce::jlimit (0, 3, (int) tab);
    currentTab = (Tab) idx;

    for (int i = 0; i < 4; ++i)
        tabButtons[i].setToggleState (i == idx, juce::dontSendNotification);
}

void LibraryOverlay::rebuildFilter()
{
    visible.clear();
    visibleSource.clear();

    const auto& source = itemsByTab[(size_t) currentTab];
    const auto  needle = search.trim();
    const bool  all    = needle.isEmpty();

    for (int i = 0; i < (int) source.size(); ++i)
    {
        const auto& item = source[(size_t) i];

        if (all
            || item.name.containsIgnoreCase (needle)
            || item.subtitle.containsIgnoreCase (needle))
        {
            visible.push_back (item);
            visibleSource.push_back (i);
        }
    }

    // Spiegel der sichtbaren Namen je Tab (Feld aus dem Vertrag), damit ein
    // Tabwechsel die letzte Trefferliste nachvollziehbar haelt.
    auto& names = filters[(size_t) currentTab];
    names.clear();

    for (const auto& item : visible)
        names.add (item.name);

    selected = visible.empty() ? -1 : 0;

    list.updateContent();

    if (selected >= 0)
        list.selectRow (selected, false, true);
    else
        list.deselectAllRows();

    list.repaint();
    repaint();
}

int LibraryOverlay::visibleCount() const
{
    return (int) visible.size();
}

juce::String LibraryOverlay::visibleName (int index) const
{
    if (! juce::isPositiveAndBelow (index, (int) visible.size()))
        return {};

    return visible[(size_t) index].name;
}

juce::String LibraryOverlay::previewText() const
{
    if (! juce::isPositiveAndBelow (selected, (int) visible.size()))
        return {};

    return visible[(size_t) selected].subtitle;
}

void LibraryOverlay::toggleFavourite (int visibleIndex)
{
    if (! juce::isPositiveAndBelow (visibleIndex, (int) visible.size()))
        return;

    // Schreibender Zugriff auf die Quelle, damit der Zustand Tab- und Filter-
    // wechsel ueberlebt.
    const auto sourceIndex = visibleSource[(size_t) visibleIndex];
    auto& item = itemsByTab[(size_t) currentTab][(size_t) sourceIndex];

    item.favourite = ! item.favourite;
    visible[(size_t) visibleIndex].favourite = item.favourite;

    list.repaintRow (visibleIndex);
}

bool LibraryOverlay::isFavourite (int visibleIndex) const
{
    if (! juce::isPositiveAndBelow (visibleIndex, (int) visible.size()))
        return false;

    return visible[(size_t) visibleIndex].favourite;
}

// ---------------------------------------------------------------------------
// Darstellung
// ---------------------------------------------------------------------------

void LibraryOverlay::resized()
{
    auto area = getLocalBounds().reduced (kOuterInset, kOuterInset - 2);

    headerArea = area.removeFromTop (kTabBarHeight);

    auto buttonRow = headerArea.withTrimmedLeft (kTitleReserve);
    const int buttonW = juce::jmax (40, (buttonRow.getWidth() - 3 * kTabGap) / 4);

    for (int i = 0; i < 4; ++i)
    {
        tabButtons[i].setBounds (buttonRow.removeFromLeft (buttonW));

        if (i < 3)
            buttonRow.removeFromLeft (kTabGap);
    }

    area.removeFromTop (8);

    searchArea = area.removeFromTop (kSearchHeight)
                     .withWidth (juce::jmin (380, area.getWidth()));

    // Links im Feld bleibt Platz fuer die Lupe; das Textfeld beginnt danach.
    searchBox.setBounds (searchArea.withTrimmedLeft (28).reduced (0, 1));

    separatorY = searchArea.getBottom() + 9;
    area.removeFromTop (18);

    auto content = area;
    auto gap = 12;

    listArea    = content.removeFromLeft (juce::roundToInt (content.getWidth() * 0.6f) - gap / 2);
    content.removeFromLeft (gap);
    previewArea = content;

    list.setBounds (listArea);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    list.setOutlineThickness (0);
}

void LibraryOverlay::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    // Flaechen: Grund, Kopftrenner, Liste, Vorschau. Dieselbe Sprache wie die
    // Seiten darunter - warmes Schwarz, Haarlinien, keine Schatten.
    g.setColour (ui::theme::surface);
    g.fillRect (bounds);

    g.setColour (ui::theme::hairline);
    g.drawRect (bounds, 1.0f);

    // --- Kopfzeile --------------------------------------------------------
    auto header = headerArea;

    g.setFont (ui::theme::titleFont());
    g.setColour (ui::theme::ink);
    g.drawText ("LIBRARY", header.withWidth (kTitleReserve).reduced (0, 2),
                juce::Justification::centredLeft, false);

    g.setColour (ui::theme::hairline);
    g.fillRect (juce::Rectangle<float> ((float) kOuterInset, (float) header.getBottom(),
                                        (float) (getWidth() - 2 * kOuterInset), 1.0f));

    // --- Suchfeld mit Lupe -------------------------------------------------
    {
        const auto field = searchArea.toFloat().reduced (0.5f);

        ui::theme::paintSurface (g, field, ui::theme::surfaceDeep, ui::theme::radius);

        g.setColour (ui::theme::hairline);
        g.drawRoundedRectangle (field, ui::theme::radius, 1.0f);

        ui::icons::draw (g, ui::icons::Glyph::search,
                         juce::Rectangle<float> (12.0f, 12.0f)
                             .withCentre ({ (float) searchArea.getX() + 14.0f,
                                            (float) searchArea.getCentreY() }),
                         ui::theme::inkFaint, 1.3f);
    }

    // --- Listenrahmen ------------------------------------------------------
    ui::theme::paintPanel (g, listArea.toFloat().expanded (6.0f, 6.0f),
                           ui::theme::surfaceDeep, ui::theme::radius);

    if (visible.empty())
    {
        auto empty = listArea.reduced (14, 16);

        g.setFont (ui::theme::strongAt (12.0f));
        g.setColour (ui::theme::inkDim);
        g.drawText (search.isNotEmpty() ? "Kein Treffer" : "Noch keine Eintraege",
                    empty.removeFromTop (18), juce::Justification::centredLeft, false);

        g.setFont (ui::theme::bodyAt (10.5f));
        g.setColour (ui::theme::inkFaint);
        g.drawText (search.isNotEmpty() ? "Suchbegriff aendern."
                                        : "Presets erscheinen hier, sobald welche gespeichert sind.",
                    empty.removeFromTop (15), juce::Justification::centredLeft, false);
    }

    // --- Vorschau ----------------------------------------------------------
    ui::theme::paintPanel (g, previewArea.toFloat(), ui::theme::surfaceAlt, ui::theme::radius);

    auto preview = previewArea.reduced (14, 12);

    g.setFont (ui::theme::sectionFont());
    g.setColour (ui::theme::inkFaint);
    g.drawText ("VORSCHAU", preview.removeFromTop (14),
                juce::Justification::centredLeft, false);

    preview.removeFromTop (6);

    const bool hasSelection = juce::isPositiveAndBelow (selected, (int) visible.size());
    const juce::String heading = hasSelection ? visible[(size_t) selected].name
                                              : juce::String ("Keine Auswahl");

    g.setFont (ui::theme::labelAt (15.0f));
    g.setColour (hasSelection ? ui::theme::ink : ui::theme::inkDim);
    g.drawText (heading, preview.removeFromTop (22), juce::Justification::centredLeft, true);

    g.setFont (ui::theme::bodyAt (11.5f));
    g.setColour (ui::theme::inkDim);
    g.drawFittedText (previewText(), preview, juce::Justification::topLeft, 8);

    // Fusszeile der Vorschau: was ein Doppelklick tut.
    if (hasSelection)
    {
        g.setFont (ui::theme::microFont());
        g.setColour (ui::theme::accentText);
        g.drawText ("DOPPELKLICK: LADEN", previewArea.reduced (14, 10),
                    juce::Justification::centredRight, false);
    }
}

void LibraryOverlay::paintRow (int rowNumber, juce::Graphics& g, int width, int height,
                               bool rowIsSelected)
{
    if (! juce::isPositiveAndBelow (rowNumber, (int) visible.size()))
        return;

    const auto& item = visible[(size_t) rowNumber];
    auto row = juce::Rectangle<int> (0, 0, width, height);

    if (rowIsSelected)
    {
        g.setColour (ui::theme::accent.withAlpha (0.18f));
        g.fillRect (row);
    }

    auto starArea = row.removeFromRight (height).toFloat().reduced (9.0f);

    if (item.favourite)
    {
        g.setColour (ui::theme::warn);
        g.fillPath (makeStar (starArea));
    }

    auto text = row.reduced (10, 2);

    g.setColour (rowIsSelected ? ui::theme::text : ui::theme::text.brighter (0.1f));
    g.setFont (ui::theme::cardTitleFont());
    g.drawText (item.name, text.removeFromTop (height / 2 - 1),
                juce::Justification::centredLeft, true);

    g.setColour (ui::theme::textDim);
    g.setFont (ui::theme::smallFont());
    g.drawText (item.subtitle, text, juce::Justification::centredLeft, true);

    g.setColour (ui::theme::grid);
    g.drawHorizontalLine (height - 1, 6.0f, (float) width - 6.0f);
}

// ---------------------------------------------------------------------------
// Eingaben
// ---------------------------------------------------------------------------

void LibraryOverlay::activateItem (int visibleIndex)
{
    if (! juce::isPositiveAndBelow (visibleIndex, (int) visible.size()))
        return;

    selected = visibleIndex;
    list.repaint();

    if (onItemActivated)
    {
        // Kopie: der Empfaenger darf das Overlay (und damit `visible`) abbauen.
        const auto payload = visible[(size_t) visibleIndex].payload;
        onItemActivated (payload);
    }
}

std::unique_ptr<juce::AccessibilityHandler> LibraryOverlay::createAccessibilityHandler()
{
    return ui::makeGroupHandler (*this);
}

bool LibraryOverlay::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey)
    {
        activateItem (selected);
        return true;
    }

    if (key.getKeyCode() == juce::KeyPress::escapeKey)
    {
        if (onCloseRequested)
            onCloseRequested();

        return true;
    }

    return false;
}

} // namespace bfka
