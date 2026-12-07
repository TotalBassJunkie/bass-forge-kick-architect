#include "plugin/PluginEditor.h"
#include "plugin/PluginProcessor.h"

#include "core/PresetIO.h"
#include "core/Prefs.h"
#include "core/Version.h"
#include "ui/BrandLookAndFeel.h"
#include "ui/FxPage.h"
#include "ui/IconButton.h"
#include "ui/KickPage.h"
#include "ui/UiPainting.h"
#include "ui/UiTheme.h"
#include "ui/overlays/DialogHost.h"
#include "ui/overlays/LibraryOverlay.h"
#include "ui/overlays/PresetManagerOverlay.h"
#include "ui/overlays/SettingsOverlay.h"

namespace bfka
{

using namespace ui;

namespace
{
    constexpr int kLogoTileSize   = 44;
    constexpr int kTabWidth       = 74;
    constexpr int kTabHeight      = 28;
    constexpr int kActionHeight   = 28;
    constexpr int kEdgeInset      = 16;
    constexpr int kZoneGap        = 18;
} // namespace

PluginEditor::PluginEditor (PluginProcessor& processor)
    : juce::AudioProcessorEditor (&processor),
      proc (processor)
{
    lookAndFeel = &BrandLookAndFeel::get();
    setLookAndFeel (lookAndFeel);

    setResizable (true, true);
    setResizeLimits (kMinWidth, kMinHeight, 2400, 1600);
    setSize (kDefaultWidth, kDefaultHeight);

    // --- Seiten-Tabs -------------------------------------------------------
    for (auto* tab : { &kickTabButton, &fxTabButton })
    {
        tab->setClickingTogglesState (true);
        tab->setRadioGroupId (0x4b49434b);   // "KICK"
        tab->setColour (juce::TextButton::buttonColourId, theme::surfaceAlt);
        tab->setColour (juce::TextButton::buttonOnColourId, theme::accent);
        tab->setColour (juce::TextButton::textColourOffId, theme::inkDim);
        tab->setColour (juce::TextButton::textColourOnId, theme::onAccent);
        addAndMakeVisible (*tab);
    }

    kickTabButton.setConnectedEdges (juce::Button::ConnectedOnRight);
    fxTabButton.setConnectedEdges (juce::Button::ConnectedOnLeft);

    kickTabButton.onClick = [this] { showPage (false); };
    fxTabButton.onClick   = [this] { showPage (true); };

    // --- Gleichbleibende Ziele rechts --------------------------------------
    const auto setupAction = [this] (IconButton& button)
    {
        button.setStyle (IconButton::Style::outline);
        button.setGlyphSize (13.0f);
        addAndMakeVisible (button);
    };

    setupAction (libraryButton);
    setupAction (presetsButton);
    setupAction (gearButton);

    libraryButton.onClick = [this] { openLibrary(); };
    presetsButton.onClick = [this] { openPresetManager(); };
    gearButton.onClick    = [this] { openSettings(); };

    libraryButton.setTooltip ("Library oeffnen: Samples, Presets, FX-Ketten");
    presetsButton.setTooltip ("Preset-Manager oeffnen");
    gearButton.setTooltip ("Setup: Voreinstellungen des Plugins");

    // --- Preset-Leiste -----------------------------------------------------
    previousPresetButton.setStyle (IconButton::Style::bare);
    previousPresetButton.setGlyphSize (12.0f);
    previousPresetButton.setTooltip ("Vorheriges Preset");
    previousPresetButton.onClick = [this] { stepPreset (-1); };
    addAndMakeVisible (previousPresetButton);

    nextPresetButton.setStyle (IconButton::Style::bare);
    nextPresetButton.setGlyphSize (12.0f);
    nextPresetButton.setTooltip ("Naechstes Preset");
    nextPresetButton.onClick = [this] { stepPreset (1); };
    addAndMakeVisible (nextPresetButton);

    presetNameButton.setStyle (IconButton::Style::bare);
    presetNameButton.setShowGlyph (false);
    presetNameButton.setTooltip ("Preset-Liste oeffnen");
    presetNameButton.onClick = [this] { openPresetManager(); };
    addAndMakeVisible (presetNameButton);

    // --- Fusszeile ---------------------------------------------------------
    versionLabel.setText ("v" + Version::get(), juce::dontSendNotification);
    versionLabel.setFont (theme::microFont());
    versionLabel.setColour (juce::Label::textColourId, theme::inkFaint);
    versionLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (versionLabel);

    noteLabel.setText ("MIDI -", juce::dontSendNotification);
    noteLabel.setFont (theme::microFont());
    noteLabel.setColour (juce::Label::textColourId, theme::inkFaint);
    noteLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (noteLabel);

    // --- Seiten -----------------------------------------------------------
    kickPageComponent = std::make_unique<KickPage> (proc);
    addAndMakeVisible (*kickPageComponent);

    fxPageComponent = std::make_unique<FxPage> (proc);
    addChildComponent (*fxPageComponent);

    // --- Overlay-Schicht (B-105) ------------------------------------------
    prefs = std::make_unique<Prefs> (Prefs::defaultFile());
    prefs->load();

    presetManager = std::make_unique<PresetManager> (PresetIO::ensureUserPresetDirectory());
    presetManager->scan();

    overlayHostComponent = std::make_unique<OverlayHost>();
    addChildComponent (*overlayHostComponent);

    refreshPresetStrip();
    showPage (false);

    // N27: Austausch der Kette durch den Host/Preset/Undo mitbekommen.
    proc.addChangeListener (this);

    // resized() explizit: die Kinder entstehen erst nach setSize().
    resized();
    startTimerHz (8);
}

PluginEditor::~PluginEditor()
{
    proc.removeChangeListener (this);

    setLookAndFeel (nullptr);
    lookAndFeel = nullptr;
}

// ---------------------------------------------------------------------------
// Preset-Leiste
// ---------------------------------------------------------------------------
void PluginEditor::refreshPresetStrip()
{
    const auto name = proc.captureState().getPresetName();
    const auto shown = name.isNotEmpty() ? name : juce::String ("INIT PATCH");

    lastShownPresetName = name;
    presetNameButton.setLabel (shown);
    presetNameButton.setShowLabel (true);
    presetNameButton.setShowGlyph (false);

    const auto hasPresets = presetManager != nullptr
                            && ! presetManager->entries().empty();

    previousPresetButton.setEnabled (hasPresets);
    nextPresetButton.setEnabled (hasPresets);
}

void PluginEditor::stepPreset (int delta)
{
    if (presetManager == nullptr)
        return;

    presetManager->scan();

    const auto& entries = presetManager->entries();

    if (entries.empty())
        return;

    const auto count = (int) entries.size();

    // Bei -1 (kein Preset geladen) beginnt "weiter" beim ersten Eintrag.
    auto next = presetIndex;

    if (next < 0)
        next = delta >= 0 ? 0 : count - 1;
    else
        next = (next + delta % count + count) % count;

    presetIndex = juce::jlimit (0, count - 1, next);

    const auto& entry = entries[(size_t) presetIndex];

    juce::String error;

    if (proc.loadPreset (entry.file, error))
    {
        if (kickPageComponent != nullptr)
            kickPageComponent->syncFromProcessor();

        refreshPresetStrip();
    }
}

// ---------------------------------------------------------------------------
// Overlays
// ---------------------------------------------------------------------------
void PluginEditor::openLibrary()
{
    if (overlayHostComponent == nullptr)
        return;

    auto overlay = std::make_unique<LibraryOverlay>();

    // PRESETS-Tab aus dem Nutzer-Ordner fuellen (B-100). Die uebrigen Tabs
    // bleiben leer, solange der Content-Index nicht angebunden ist.
    std::vector<LibraryItem> items;

    if (presetManager != nullptr)
    {
        presetManager->scan();

        for (const auto& entry : presetManager->entries())
            items.push_back ({ entry.name,
                               entry.file.getParentDirectory().getFileName(),
                               entry.file.getFullPathName(),
                               false });
    }

    overlay->setItems (LibraryOverlay::Tab::presets, std::move (items));
    overlay->onCloseRequested = [this]
    {
        if (overlayHostComponent != nullptr)
            overlayHostComponent->pop();
    };

    // N29: Doppelklick laedt den Eintrag.
    overlay->onItemActivated = [this] (const juce::String& payload)
    {
        activateLibraryItem (payload);
    };

    overlayHostComponent->push (std::move (overlay));
}

bool PluginEditor::activateLibraryItem (const juce::String& payload)
{
    const juce::File file (payload);

    if (payload.isEmpty() || ! file.existsAsFile())
        return false;

    juce::String error;

    proc.beginStateEdit ("Preset laden");
    const auto loaded = proc.loadPreset (file, error);

    if (! loaded)
        return false;

    proc.endStateEdit();

    presetIndex = -1;

    if (kickPageComponent != nullptr)
        kickPageComponent->syncFromProcessor();

    if (fxPageComponent != nullptr)
        fxPageComponent->syncFromProcessor();

    refreshPresetStrip();

    // Der Aufruf kommt aus der Liste des Overlays: erst nach dem Rueckkehren
    // schliessen, sonst stirbt das Overlay in seinem eigenen Handler.
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PluginEditor> (this)]
                                     {
                                         if (safe != nullptr && safe->overlayHostComponent != nullptr)
                                             safe->overlayHostComponent->pop();
                                     });

    return true;
}

void PluginEditor::openSettings()
{
    if (overlayHostComponent == nullptr || prefs == nullptr)
        return;

    auto overlay = std::make_unique<SettingsOverlay> (*prefs);

    // Eine Zeile je Sektion aus prefs.json (B-101).
    std::vector<SettingsRow> rows;

    for (const auto& section : Prefs::sections())
        rows.push_back ({ section,
                          section.toLowerCase() + ".enabled",
                          section + " aktiv",
                          "bool" });

    overlay->setRows (std::move (rows));
    overlay->onCloseRequested = [this]
    {
        if (overlayHostComponent != nullptr)
            overlayHostComponent->pop();
    };

    overlayHostComponent->push (std::move (overlay));
}

void PluginEditor::openPresetManager()
{
    if (overlayHostComponent == nullptr || presetManager == nullptr)
        return;

    presetManager->scan();

    auto overlay = std::make_unique<PresetManagerOverlay> (*presetManager);
    auto* raw = overlay.get();

    raw->onPresetActivated = [this] (const juce::File& file)
    {
        juce::String error;

        if (const auto data = PresetIO::loadKickPreset (file, error))
        {
            proc.beginStateEdit ("Preset laden");
            proc.applyState (data->state);
            proc.endStateEdit();

            if (kickPageComponent != nullptr)
                kickPageComponent->syncFromProcessor();
        }

        presetIndex = -1;
        refreshPresetStrip();

        if (overlayHostComponent != nullptr)
            overlayHostComponent->pop();
    };

    raw->onCloseRequested = [this]
    {
        if (overlayHostComponent != nullptr)
            overlayHostComponent->pop();
    };

    overlayHostComponent->push (std::move (overlay));
}

// ---------------------------------------------------------------------------
// Seiten
// ---------------------------------------------------------------------------
void PluginEditor::showPage (bool showFxPage)
{
    fxPageVisible = showFxPage;

    if (kickPageComponent != nullptr)
    {
        kickPageComponent->setVisible (! showFxPage);

        if (! showFxPage)
            kickPageComponent->syncFromProcessor();
    }

    if (fxPageComponent != nullptr)
    {
        fxPageComponent->setVisible (showFxPage);

        if (showFxPage)
            fxPageComponent->syncFromProcessor();
    }

    kickTabButton.setToggleState (! showFxPage, juce::dontSendNotification);
    fxTabButton.setToggleState (showFxPage, juce::dontSendNotification);

    repaint (headerArea);
    resized();
}

void PluginEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // Beide Seiten neu lesen; die FX-Seite baut ihre Karten (und damit die
    // Struktur-Editoren) auf den neuen Modulen neu auf.
    if (kickPageComponent != nullptr)
        kickPageComponent->syncFromProcessor();

    if (fxPageComponent != nullptr)
        fxPageComponent->syncFromProcessor();

    refreshPresetStrip();
}

void PluginEditor::timerCallback()
{
    const auto note = proc.getLastNote();
    noteLabel.setText (note < 0 ? juce::String ("MIDI -") : "MIDI " + juce::String (note),
                       juce::dontSendNotification);

    // Der Preset-Name kann sich durch Laden/Speichern von aussen aendern.
    const auto name = proc.captureState().getPresetName();

    if (name != lastShownPresetName)
    {
        lastShownPresetName = name;
        refreshPresetStrip();
    }
}

// ---------------------------------------------------------------------------
// Zeichnen
// ---------------------------------------------------------------------------
void PluginEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);

    // --- Kopfleiste --------------------------------------------------------
    const auto header = headerArea.toFloat();

    g.setGradientFill (juce::ColourGradient (theme::surface, header.getTopLeft(),
                                             theme::background, header.getBottomLeft(),
                                             false));
    g.fillRect (header);

    theme::drawRuleH (g, 0.0f, (float) getWidth(), header.getBottom() - 1.0f, theme::hairline);

    // --- Logo-Kachel -------------------------------------------------------
    const auto tile = logoTileArea.toFloat();

    theme::paintPanel (g, tile, theme::surfaceAlt);

    paint::drawLogo (g, tile.reduced (5.0f), paint::LogoKind::ink);

    // --- Wortmarke ---------------------------------------------------------
    auto word = wordmarkArea;

    g.setColour (theme::ink);
    g.setFont (fonts::displayTracked (20.0f, 0.10f));
    g.drawText ("BASS FORGE", word.removeFromTop (26), juce::Justification::centredLeft, false);

    g.setColour (theme::inkFaint);
    g.setFont (fonts::labelTracked (8.0f, 0.24f));
    g.drawText ("KICK ARCHITECT", word.removeFromTop (14), juce::Justification::centredLeft,
                false);

    // --- Trennlinien zwischen den Zonen -----------------------------------
    g.setColour (theme::hairline);
    g.fillRect (juce::Rectangle<float> ((float) kickTabButton.getX() - 10.0f, header.getY() + 16.0f,
                                        1.0f, header.getHeight() - 32.0f));

    // --- Fusszeile ---------------------------------------------------------
    const auto footer = footerArea.toFloat();

    theme::drawRuleH (g, 0.0f, (float) getWidth(), footer.getY(), theme::hairline);

    auto footerText = footerArea.reduced (kEdgeInset, 0);

    g.setFont (fonts::labelTracked (8.0f, 0.22f));
    g.setColour (theme::inkFaint);
    g.drawText ("BASS FORGE RECORDS", footerText, juce::Justification::centredLeft, false);

    const auto brandWidth = juce::GlyphArrangement::getStringWidth (fonts::labelTracked (8.0f, 0.22f),
                                                                   "BASS FORGE RECORDS");
    footerText.removeFromLeft ((int) brandWidth + 10);

    g.setColour (theme::accent.withAlpha (0.55f));
    paint::drawDot (g, { (float) footerText.getX(), footer.getCentreY() }, 3.0f,
                    theme::accent.withAlpha (0.7f));

    footerText.removeFromLeft (10);
    g.setColour (theme::inkFaint);
    g.setFont (fonts::body (9.5f));
    g.drawText ("bass-forge-records.com", footerText, juce::Justification::centredLeft, false);
}

bool PluginEditor::keyPressed (const juce::KeyPress& key)
{
    const bool controlDown = key.getModifiers().isCommandDown();

    if (controlDown && key.getKeyCode() == 'Z')
    {
        const bool shiftDown = key.getModifiers().isShiftDown();
        const bool changed = shiftDown ? proc.redo() : proc.undo();

        if (changed)
        {
            if (kickPageComponent != nullptr)
                kickPageComponent->syncFromProcessor();

            if (fxPageComponent != nullptr)
                fxPageComponent->syncFromProcessor();

            refreshPresetStrip();
        }

        return true;
    }

    return false;
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------
void PluginEditor::layoutHeader()
{
    auto header = headerArea.reduced (kEdgeInset, 0);

    logoTileArea = juce::Rectangle<int> (header.getX(),
                                         header.getCentreY() - kLogoTileSize / 2,
                                         kLogoTileSize, kLogoTileSize);

    const auto wordX = logoTileArea.getRight() + 12;
    wordmarkArea = juce::Rectangle<int> (wordX, header.getCentreY() - 20, 158, 40);

    // Rechts: fester Satz Zielknoepfe, von rechts nach links gesetzt.
    auto actions = header.removeFromRight (286).withSizeKeepingCentre (286, kActionHeight);

    gearButton.setBounds (actions.removeFromRight (78));
    actions.removeFromRight (6);
    presetsButton.setBounds (actions.removeFromRight (88));
    actions.removeFromRight (6);
    libraryButton.setBounds (actions.removeFromRight (92));

    // Seiten-Tabs links nach der Wortmarke.
    auto tabs = juce::Rectangle<int> (wordmarkArea.getRight() + kZoneGap,
                                      header.getCentreY() - kTabHeight / 2,
                                      kTabWidth * 2, kTabHeight);

    kickTabButton.setBounds (tabs.removeFromLeft (kTabWidth));
    fxTabButton.setBounds (tabs);

    // Preset-Leiste zwischen Tabs und Zielknoepfen.
    const auto stripLeft  = fxTabButton.getRight() + kZoneGap + 10;
    const auto stripRight = libraryButton.getX() - kZoneGap;

    if (stripRight - stripLeft > 150)
    {
        auto strip = juce::Rectangle<int> (stripLeft, header.getCentreY() - kActionHeight / 2,
                                           stripRight - stripLeft, kActionHeight)
                         .withSizeKeepingCentre (juce::jmin (320, stripRight - stripLeft),
                                                 kActionHeight);

        previousPresetButton.setBounds (strip.removeFromLeft (24));
        strip.removeFromLeft (2);
        nextPresetButton.setBounds (strip.removeFromRight (24));
        strip.removeFromRight (2);
        presetNameButton.setBounds (strip);

        previousPresetButton.setVisible (true);
        nextPresetButton.setVisible (true);
        presetNameButton.setVisible (true);
    }
    else
    {
        previousPresetButton.setVisible (false);
        nextPresetButton.setVisible (false);
        presetNameButton.setVisible (false);
    }
}

void PluginEditor::resized()
{
    auto area = getLocalBounds();

    headerArea = area.removeFromTop (theme::headerHeight);
    footerArea = area.removeFromBottom (theme::footerHeight);
    contentArea = area;

    layoutHeader();

    // Fusszeile: Markenzeile wird gemalt, rechts Version und Note.
    auto footer = footerArea.reduced (kEdgeInset, 0);

    versionLabel.setBounds (footer.removeFromRight (52));
    noteLabel.setBounds (footer.removeFromRight (72));

    if (fxPageComponent != nullptr)
        fxPageComponent->setBounds (contentArea);

    if (kickPageComponent != nullptr)
        kickPageComponent->setBounds (contentArea);

    // Die Overlay-Schicht deckt den ganzen Editor ab (B-105).
    if (overlayHostComponent != nullptr)
        overlayHostComponent->setBoundsToParent (getLocalBounds());
}

} // namespace bfka
