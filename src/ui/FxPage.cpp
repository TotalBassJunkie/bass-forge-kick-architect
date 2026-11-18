#include "ui/FxPage.h"

#include "core/PresetIO.h"
#include "fx/FxFactory.h"
#include "plugin/PluginProcessor.h"
#include "ui/UiPainting.h"
#include "ui/UiTheme.h"

namespace bfka
{

namespace
{
    constexpr int kRowHeight   = 22;
    constexpr int kChainGap    = 8;
    constexpr int kButtonHeight = 22;
    constexpr int kButtonGap   = 3;

    /** Einheitliche Optik der Werkzeugleiste. */
    void styleToolbarButton (juce::TextButton& button, juce::Colour background,
                             juce::Colour textColour)
    {
        button.setColour (juce::TextButton::buttonColourId, background);
        button.setColour (juce::TextButton::textColourOffId, textColour);
        button.setColour (juce::TextButton::textColourOnId, textColour);
    }
} // namespace

FxPage::FxPage (PluginProcessor& processor)
    : proc (processor)
{
    addAndMakeVisible (viewport);
    viewport.setViewedComponent (&cardHolder, false);
    viewport.setScrollBarsShown (true, false);

    // --- Ketten-Befehle ---------------------------------------------------
    styleToolbarButton (bypassButton, ui::theme::panelAlt, ui::theme::text);
    bypassButton.onClick = [this] { toggleBypassAll(); };
    addAndMakeVisible (bypassButton);

    styleToolbarButton (clearButton, ui::theme::panelAlt, ui::theme::text);
    clearButton.onClick = [this] { clearChain(); };
    addAndMakeVisible (clearButton);

    styleToolbarButton (defaultButton, ui::theme::panelAlt, ui::theme::text);
    defaultButton.setTooltip ("Werkskette laden (Hochpass + Finalizer)");
    defaultButton.onClick = [this] { applyDefaultChain(); };
    addAndMakeVisible (defaultButton);

    styleToolbarButton (lockButton, ui::theme::panelAlt, ui::theme::text);
    lockButton.setTooltip ("Kette gegen Loeschen/Umordnen sperren");
    lockButton.onClick = [this] { toggleLock(); };
    addAndMakeVisible (lockButton);

    // --- Presets (B-93) ---------------------------------------------------
    styleToolbarButton (saveButton, ui::theme::panelAlt, ui::theme::text);
    saveButton.setTooltip ("Kick-Preset als .bfkapreset speichern");
    saveButton.onClick = [this] { chooseSavePreset(); };
    addAndMakeVisible (saveButton);

    styleToolbarButton (loadButton, ui::theme::panelAlt, ui::theme::text);
    loadButton.setTooltip ("Kick-Preset laden");
    loadButton.onClick = [this] { chooseLoadPreset(); };
    addAndMakeVisible (loadButton);

    // --- A/B-Vergleich (B-94) ---------------------------------------------
    for (auto* button : { &slotAButton, &slotBButton })
    {
        styleToolbarButton (*button, ui::theme::panelAlt, ui::theme::textDim);
        button->setTooltip ("Klick: abrufen (leer: merken) - Shift-Klick: merken");
        addAndMakeVisible (*button);
    }

    slotAButton.onClick = [this] { recallOrStoreComparison (0); };
    slotBButton.onClick = [this] { recallOrStoreComparison (1); };

    styleToolbarButton (demoButton, ui::theme::accentDeep, ui::theme::ink);
    demoButton.onClick = [this]
    {
        // Baut die Demokette (Multiband + optional Convolver + Dynamic EQ) und
        // startet sie einmal, damit man den Unterschied sofort hoert.
        proc.loadFxDemoChain();
        syncFromProcessor();
        proc.triggerKick();
    };
    addAndMakeVisible (demoButton);

    styleToolbarButton (loopButton, ui::theme::panelAlt, ui::theme::textDim);
    loopButton.onClick = [this]
    {
        loopEnabled = ! loopEnabled;
        lastTriggerMs = juce::Time::getMillisecondCounterHiRes();
        updateToolbarLook();
    };
    addAndMakeVisible (loopButton);

    // --- Modul-Presets (Seitenleiste) -------------------------------------
    styleToolbarButton (saveModuleButton, ui::theme::panelAlt, ui::theme::text);
    saveModuleButton.setTooltip ("Gewaehltes Modul als Modul-Preset speichern");
    saveModuleButton.onClick = [this] { chooseSaveModulePreset(); };
    addAndMakeVisible (saveModuleButton);

    styleToolbarButton (loadModuleButton, ui::theme::panelAlt, ui::theme::text);
    loadModuleButton.setTooltip ("Modul-Preset in den gewaehlten Platz laden");
    loadModuleButton.onClick = [this] { chooseLoadModulePreset(); };
    addAndMakeVisible (loadModuleButton);

    // `+ ADD MODULE` als ein Knopf mit Auswahlmenue. Zwoelf gestapelte
    // Einzelknoepfe haben die halbe Seitenleiste belegt und die Kette
    // verdeckt; im Menue bleibt die Liste aller Typen trotzdem vollstaendig.
    addModuleButton.setTooltip ("Modul an die Kette anhaengen");
    addModuleButton.onClick = [this] { showAddModuleMenu(); };
    addAndMakeVisible (addModuleButton);

    updateToolbarLook();
    syncFromProcessor();
    startTimerHz (15);
}

FxPage::~FxPage() = default;

// ---------------------------------------------------------------------------
// Zustand <-> Seite
// ---------------------------------------------------------------------------
void FxPage::syncFromProcessor()
{
    model.chain() = proc.getFxChain();

    if (selectedSlot >= model.size())
        selectedSlot = model.size() - 1;

    rebuildCards();
    repaint();
}

void FxPage::applyChainToProcessor()
{
    // Add/Remove/Move/Preset aendern die Modulinstanzen: der Audio-Thread darf
    // waehrend des Rebuilds nicht verarbeiten.
    proc.suspendProcessing (true);
    proc.setFxChain (model.chain());
    proc.suspendProcessing (false);

    rebuildCards();
    updateToolbarLook();
    repaint();
}

void FxPage::rebuildCards()
{
    cards.clear();

    for (int i = 0; i < model.size(); ++i)
    {
        // Die Listener-Rolle ist ein privater Basis-Teil dieser Seite; die
        // Umwandlung darf deshalb nur hier (im Member-Kontext) passieren.
        auto card = std::make_unique<ModuleCard> (proc, i, static_cast<ModuleCard::Listener&> (*this));
        cardHolder.addAndMakeVisible (*card);
        cards.push_back (std::move (card));
    }

    layoutCards();

    bypassButton.setButtonText (model.isChainBypassed() ? "BYPASS: ON" : "BYPASS ALL");
    bypassButton.setColour (juce::TextButton::buttonColourId,
                            model.isChainBypassed() ? ui::theme::warn.withAlpha (0.35f)
                                                    : ui::theme::panelAlt);

    updateToolbarLook();
}

void FxPage::layoutCards()
{
    const int width = juce::jmax (240, viewport.getWidth() - 16);

    int y = 0;

    for (auto& card : cards)
    {
        const int height = card->preferredHeight();
        card->setBounds (0, y, width, height);
        y += height + kChainGap;
    }

    cardHolder.setSize (width, juce::jmax (y, viewport.getHeight()));
}

// ---------------------------------------------------------------------------
// Struktur-Aenderungen
// ---------------------------------------------------------------------------
void FxPage::addModule (FxType type)
{
    const auto index = model.addModule (type);

    if (index < 0)
    {
        if (model.isLocked())
            setStatus ("Kette ist gesperrt - erst LOCK loesen.", true);

        return;
    }

    selectedSlot = index;
    applyChainToProcessor();
    selectSlot (index);
}

void FxPage::clearChain()
{
    if (model.isLocked())
    {
        setStatus ("Kette ist gesperrt - erst LOCK loesen.", true);
        return;
    }

    model.clear();
    selectedSlot = -1;
    applyChainToProcessor();
}

void FxPage::toggleBypassAll()
{
    model.setChainBypass (! model.isChainBypassed());
    applyChainToProcessor();
}

// ---------------------------------------------------------------------------
// Presets und A/B (B-93/B-94)
// ---------------------------------------------------------------------------
void FxPage::setStatus (const juce::String& text, bool isError)
{
    statusText     = text;
    statusIsError  = isError;

    repaint (statusArea);
}

void FxPage::chooseSavePreset()
{
    auto directory = PresetIO::ensureUserPresetDirectory();

    chooser = std::make_unique<juce::FileChooser> ("Kick-Preset speichern", directory,
                                                  PresetIO::fileWildcard());

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              PresetInfo info;
                              info.styleId = proc.captureState().getStyleId();

                              juce::String error;

                              if (proc.savePreset (file, info, error))
                                  setStatus ("Preset gespeichert: " + PresetIO::withPresetExtension (file).getFileName());
                              else
                                  setStatus ("Fehler: " + error, true);
                          });
}

void FxPage::chooseLoadPreset()
{
    chooser = std::make_unique<juce::FileChooser> ("Kick-Preset laden",
                                                  PresetIO::userPresetDirectory(),
                                                  PresetIO::fileWildcard());

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              juce::String error;

                              if (proc.loadPreset (file, error))
                              {
                                  syncFromProcessor();
                                  setStatus ("Preset geladen: " + file.getFileName());
                              }
                              else
                              {
                                  setStatus ("Fehler: " + error, true);
                              }
                          });
}

void FxPage::chooseSaveModulePreset()
{
    const auto* moduleState = model.module (selectedSlot);

    if (moduleState == nullptr)
    {
        setStatus ("Kein Modul gewaehlt.", true);
        return;
    }

    const auto parsed = fxTypeFromString (moduleState->type);
    const auto name = (parsed.has_value() ? fxDisplayName (*parsed) : moduleState->type)
                      + juce::String ("-") + juce::String (selectedSlot + 1);

    chooser = std::make_unique<juce::FileChooser> ("Modul-Preset speichern",
                                                  PresetIO::ensureUserPresetDirectory(),
                                                  PresetIO::fileWildcard());

    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                              | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, name] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              PresetInfo info;
                              info.name = name;

                              juce::String error;

                              if (proc.saveModulePreset (selectedSlot, file, info, error))
                                  setStatus ("Modul-Preset gespeichert: "
                                             + PresetIO::withPresetExtension (file).getFileName());
                              else
                                  setStatus ("Fehler: " + error, true);
                          });
}

void FxPage::chooseLoadModulePreset()
{
    if (model.module (selectedSlot) == nullptr)
    {
        setStatus ("Kein Modul gewaehlt.", true);
        return;
    }

    chooser = std::make_unique<juce::FileChooser> ("Modul-Preset laden",
                                                  PresetIO::userPresetDirectory(),
                                                  PresetIO::fileWildcard());

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (file == juce::File())
                                  return;

                              juce::String error;

                              if (proc.loadModulePreset (selectedSlot, file, error))
                              {
                                  syncFromProcessor();
                                  setStatus ("Modul-Preset geladen: " + file.getFileName());
                              }
                              else
                              {
                                  setStatus ("Fehler: " + error, true);
                              }
                          });
}

void FxPage::recallOrStoreComparison (int index)
{
    const auto shift = juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown();

    if (shift || ! proc.hasComparisonState (index))
    {
        proc.storeComparisonState (index);
        setStatus (juce::String (index == 0 ? "A" : "B") + " gemerkt.");
    }
    else if (proc.restoreComparisonState (index))
    {
        syncFromProcessor();
        setStatus (juce::String (index == 0 ? "A" : "B") + " abgerufen.");
    }
    else
    {
        setStatus ("Vergleichszustand nicht verfuegbar.", true);
    }

    updateToolbarLook();
}

void FxPage::toggleLock()
{
    model.setLocked (! model.isLocked());

    setStatus (model.isLocked() ? "Kette gesperrt (nur Regler)." : "Kette entsperrt.");
    updateToolbarLook();
}

void FxPage::applyDefaultChain()
{
    if (model.isLocked())
    {
        setStatus ("Kette ist gesperrt - erst LOCK loesen.", true);
        return;
    }

    model.chain() = FxChainModel::makeDefaultChain();
    selectedSlot = model.size() > 0 ? 0 : -1;

    applyChainToProcessor();
    setStatus ("Werkskette geladen.");
}

void FxPage::updateToolbarLook()
{
    const auto locked = model.isLocked();

    lockButton.setButtonText (locked ? "LOCKED" : "LOCK");
    lockButton.setColour (juce::TextButton::buttonColourId,
                          locked ? ui::theme::warn.withAlpha (0.35f) : ui::theme::panelAlt);

    // A/B: belegt = heller, aktiv = Akzent.
    const auto styleSlot = [this] (juce::TextButton& button, int index)
    {
        const auto hasState = proc.hasComparisonState (index);
        const auto isActive = proc.activeComparisonSlot() == index;

        button.setColour (juce::TextButton::buttonColourId,
                          isActive ? ui::theme::accent.withAlpha (0.35f)
                                   : (hasState ? ui::theme::panel.brighter (0.12f) : ui::theme::panelAlt));
        button.setColour (juce::TextButton::textColourOffId,
                          hasState ? ui::theme::text : ui::theme::textDim);
    };

    styleSlot (slotAButton, 0);
    styleSlot (slotBButton, 1);

    loopButton.setColour (juce::TextButton::buttonColourId,
                          loopEnabled ? ui::theme::ok.withAlpha (0.35f) : ui::theme::panelAlt);
    loopButton.setColour (juce::TextButton::textColourOffId,
                          loopEnabled ? ui::theme::text : ui::theme::textDim);
}

void FxPage::moduleCardMoveRequested (int slot, int delta)
{
    if (! model.moveModule (slot, slot + delta))
        return;

    selectedSlot = juce::jlimit (0, model.size() - 1, slot + delta);
    applyChainToProcessor();
    selectSlot (selectedSlot);
}

void FxPage::moduleCardDuplicateRequested (int slot)
{
    const auto copy = model.duplicateModule (slot);

    if (copy < 0)
        return;

    selectedSlot = copy;
    applyChainToProcessor();
    selectSlot (copy);
}

void FxPage::moduleCardRemoveRequested (int slot)
{
    if (! model.removeModule (slot))
        return;

    selectedSlot = juce::jlimit (-1, model.size() - 1, slot - 1);
    applyChainToProcessor();
}

void FxPage::selectSlot (int slot)
{
    if (! juce::isPositiveAndBelow (slot, (int) cards.size()))
        return;

    selectedSlot = slot;

    const auto& card = cards[(size_t) slot];

    if (viewport.getViewPositionY() > card->getY()
        || viewport.getViewPositionY() + viewport.getHeight() < card->getBottom())
        viewport.setViewPosition (0, juce::jmax (0, card->getY() - 8));

    repaint();
}

// ---------------------------------------------------------------------------
// Sidebar
// ---------------------------------------------------------------------------
juce::Rectangle<int> FxPage::chainListArea() const
{
    return listArea;
}

void FxPage::showAddModuleMenu()
{
    juce::PopupMenu menu;
    std::vector<FxType> offered;

    for (int i = 0; i < kNumFxTypes; ++i)
    {
        const auto type = (FxType) i;

        if (! FxFactory::get().isRegistered (type))
            continue;

        offered.push_back (type);
        menu.addItem ((int) offered.size(), fxDisplayName (type));
    }

    if (offered.empty())
        return;

    menu.showMenuAsync (juce::PopupMenu::Options()
                            .withTargetComponent (&addModuleButton)
                            .withMinimumWidth (180),
                        [this, offered] (int result)
                        {
                            if (result <= 0 || result > (int) offered.size())
                                return;

                            addModule (offered[(size_t) result - 1]);
                        });
}

void FxPage::resizedSidebar()
{
    constexpr int kLabelHeight  = 14;
    constexpr int kStatusHeight = 30;

    const int contentTop = sidebarBounds.getY() + 30;
    const int left       = sidebarBounds.getX() + 10;
    const int width      = sidebarBounds.getWidth() - 20;

    int bottom = sidebarBounds.getBottom() - 10;

    // unten: "+ ADD MODULE"
    addArea      = { left, bottom - kButtonHeight, width, kButtonHeight };
    addLabelArea = { left, addArea.getY() - kLabelHeight, width, kLabelHeight };
    bottom       = addLabelArea.getY() - 6;

    // darueber: Modul-Presets (SAVE/LOAD)
    modulePresetArea = { left, bottom - kButtonHeight, width, kButtonHeight };
    moduleLabelArea  = { left, modulePresetArea.getY() - kLabelHeight, width, kLabelHeight };
    bottom           = moduleLabelArea.getY() - 6;

    // darueber: Statuszeile der Preset-Aktionen
    statusArea = { left, bottom - kStatusHeight, width, kStatusHeight };
    bottom     = statusArea.getY() - 6;

    listArea = { left, contentTop, width, juce::jmax (0, bottom - contentTop) };

    addModuleButton.setBounds (addArea);

    // Modul-Presets nebeneinander: zwei Aktionen gleicher Rangordnung.
    const auto halfWidth = (modulePresetArea.getWidth() - 6) / 2;

    saveModuleButton.setBounds (modulePresetArea.getX(), modulePresetArea.getY(),
                                halfWidth, kButtonHeight);
    loadModuleButton.setBounds (modulePresetArea.getX() + halfWidth + 6,
                                modulePresetArea.getY(), halfWidth, kButtonHeight);
}

void FxPage::paintSidebar (juce::Graphics& g)
{
    // Gleiche Leiste wie auf der KICK-Seite: eine Stufe heller als die Seite,
    // Haarlinie rechts, Grossbuchstaben-Ueberschrift mit Sperrsatz.
    const auto bounds = sidebarBounds.toFloat();

    g.setColour (ui::theme::surfaceAlt);
    g.fillRoundedRectangle (bounds, ui::theme::radius);

    g.setColour (ui::theme::hairline);
    g.drawRoundedRectangle (bounds.reduced (0.5f), ui::theme::radius, 1.0f);

    auto header = sidebarBounds.withHeight (30).reduced (10, 8);

    g.setFont (ui::theme::sectionFont());
    g.setColour (ui::theme::inkDim);
    g.drawText ("FX CHAIN", header, juce::Justification::centredLeft, false);

    g.setFont (ui::theme::microFont());
    g.setColour (ui::theme::inkFaint);
    g.drawText (juce::String (model.size()) + " MODULE", header,
                juce::Justification::centredRight, false);

    auto list = chainListArea();

    if (model.size() == 0)
    {
        g.setFont (ui::theme::bodyAt (11.0f));
        g.setColour (ui::theme::inkFaint);
        g.drawFittedText ("Die Kette ist leer.\nUnten ein Modul anhaengen.",
                          list.reduced (2, 2), juce::Justification::topLeft, 3);
    }
    else
    {
        for (int i = 0; i < model.size(); ++i)
        {
            auto row = list.removeFromTop (kRowHeight);

            if (row.getY() >= chainListArea().getBottom())
                break;

            const auto selected = (i == selectedSlot);
            const auto rowArea  = row.reduced (0, 1);

            if (selected)
            {
                g.setColour (ui::theme::surfaceRaised);
                g.fillRoundedRectangle (rowArea.toFloat(), ui::theme::radius);

                g.setColour (ui::theme::accent);
                g.fillRect (rowArea.withWidth (2).toFloat());
            }

            const auto* moduleState = model.module (i);

            if (moduleState == nullptr)
                continue;

            const auto parsed = fxTypeFromString (moduleState->type);
            const auto name = parsed.has_value() ? fxDisplayName (*parsed) : moduleState->type;

            // Platz-Nummer klein links, Name danach - wie in der Kettenliste
            // eines Racks.
            auto number = rowArea.withTrimmedRight (rowArea.getWidth() - 18);

            g.setFont (ui::theme::microFont());
            g.setColour (selected ? ui::theme::accentText : ui::theme::inkFaint);
            g.drawText (juce::String (i + 1), number, juce::Justification::centred, false);

            auto nameArea = rowArea.withTrimmedLeft (20).withTrimmedRight (34);

            g.setFont (ui::theme::labelAt (11.0f));
            g.setColour (moduleState->enabled ? ui::theme::ink : ui::theme::inkFaint);
            g.drawText (name, nameArea, juce::Justification::centredLeft, true);

            if (! moduleState->enabled)
            {
                g.setFont (ui::theme::microFont());
                g.setColour (ui::theme::inkFaint);
                g.drawText ("OFF", rowArea.withTrimmedLeft (rowArea.getWidth() - 34),
                            juce::Justification::centredRight, false);
            }
        }
    }

    // Gruppenlabels der beiden unteren Bloecke
    g.setFont (ui::theme::sectionFont());
    g.setColour (ui::theme::inkFaint);
    g.drawText ("MODULE PRESET", moduleLabelArea, juce::Justification::centredLeft, false);

    // Statuszeile der Preset-Aktionen (zwei Zeilen, gekuerzt).
    if (statusText.isNotEmpty())
    {
        g.setFont (ui::theme::bodyAt (10.5f));
        g.setColour (statusIsError ? ui::theme::error : ui::theme::inkDim);
        g.drawFittedText (statusText, statusArea, juce::Justification::topLeft, 2);
    }
}

void FxPage::mouseDown (const juce::MouseEvent& event)
{
    if (! chainListArea().contains (event.getPosition()))
        return;

    const int index = (event.getPosition().y - chainListArea().getY()) / kRowHeight;

    if (juce::isPositiveAndBelow (index, model.size()))
        selectSlot (index);
}

// ---------------------------------------------------------------------------
// Standard-Component
// ---------------------------------------------------------------------------
void FxPage::paint (juce::Graphics& g)
{
    g.fillAll (ui::theme::background);

    // Toolbar: Titel links, Kennzahlen rechts - gleiche Sprache wie die KICK-Seite.
    auto toolbar = getLocalBounds().removeFromTop (ui::theme::toolbarHeight);

    g.setFont (ui::theme::sectionFont());
    g.setColour (ui::theme::inkDim);
    g.drawText ("FX RACK", toolbar.reduced (14, 0), juce::Justification::centredLeft, false);

    // Modulzahl und Latenz stehen in der Fusszeile - rechts in der Toolbar
    // lagen sie unter den Aktionsknoepfen.
    if (! footerArea.isEmpty())
    {
        g.setFont (ui::theme::microFont());
        g.setColour (ui::theme::inkFaint);
        g.drawText (juce::String (proc.getEngineModuleCount()) + " MODULE     LATENZ "
                        + juce::String (proc.getLatencySamples()) + " SMP",
                    footerArea, juce::Justification::centredRight, false);


    }

    paintSidebar (g);

    // Leerzustand: ohne Module bleibt sonst eine grosse schwarze Flaeche.
    if (model.size() == 0)
    {
        auto empty = viewport.getBounds().toFloat();

        auto logo = juce::Rectangle<float> (46.0f, 46.0f)
                        .withCentre ({ empty.getCentreX() - 128.0f, empty.getCentreY() });

        g.setOpacity (0.14f);
        ui::paint::drawLogo (g, logo, ui::paint::LogoKind::accent);
        g.setOpacity (1.0f);

        auto text = juce::Rectangle<int> (320, 40)
                        .withCentre (empty.getCentre().toInt())
                        .withX ((int) empty.getCentreX() - 96);

        g.setFont (ui::theme::strongAt (12.5f));
        g.setColour (ui::theme::inkDim);
        g.drawText ("Die FX-Kette ist leer", text.removeFromTop (18),
                    juce::Justification::centredLeft, false);

        g.setFont (ui::theme::bodyAt (11.0f));
        g.setColour (ui::theme::inkFaint);
        g.drawText ("Links unten ADD MODULE oder oben FX DEMO.", text.removeFromTop (16),
                    juce::Justification::centredLeft, false);
    }
}

void FxPage::resized()
{
    auto area = getLocalBounds().reduced (14, 10);

    footerArea = area.removeFromBottom (16).withTrimmedTop (4);

    auto toolbar = area.removeFromTop (36);

    // Links: die Kette bearbeiten. Rechts: hoeren und vergleichen.
    bypassButton.setBounds (toolbar.removeFromLeft (92).reduced (0, 1));
    toolbar.removeFromLeft (4);
    clearButton.setBounds (toolbar.removeFromLeft (70).reduced (0, 1));
    toolbar.removeFromLeft (4);
    defaultButton.setBounds (toolbar.removeFromLeft (86).reduced (0, 1));
    toolbar.removeFromLeft (4);
    lockButton.setBounds (toolbar.removeFromLeft (74).reduced (0, 1));

    toolbar.removeFromLeft (14);

    saveButton.setBounds (toolbar.removeFromLeft (64).reduced (0, 1));
    toolbar.removeFromLeft (4);
    loadButton.setBounds (toolbar.removeFromLeft (64).reduced (0, 1));

    toolbar.removeFromLeft (14);

    slotAButton.setBounds (toolbar.removeFromLeft (28).reduced (0, 1));
    toolbar.removeFromLeft (3);
    slotBButton.setBounds (toolbar.removeFromLeft (28).reduced (0, 1));

    // Rechtsbuendig: Demo und Loop
    loopButton.setBounds (toolbar.removeFromRight (64).reduced (0, 1));
    toolbar.removeFromRight (4);
    demoButton.setBounds (toolbar.removeFromRight (88).reduced (0, 1));

    area.removeFromTop (8);

    sidebarBounds = area.removeFromLeft (236);
    resizedSidebar();

    area.removeFromLeft (12);
    viewport.setBounds (area);

    layoutCards();
}

void FxPage::timerCallback()
{
    for (auto& card : cards)
        card->refresh();

    repaint();
}

} // namespace bfka
