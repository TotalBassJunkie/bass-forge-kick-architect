#include "ui/SlotCard.h"

#include <cmath>

#include "plugin/PluginProcessor.h"
#include "ui/UiPainting.h"
#include "ui/UiTheme.h"

namespace bfka
{

namespace
{
    constexpr int kBandHeight  = 20;
    constexpr int kNameHeight  = 22;
    constexpr int kFlagsHeight = 24;
    constexpr int kPad         = 8;
    constexpr int kGap         = 5;

    /** Normalisierter APVTS-Wert (0, wenn der Parameter fehlt). */
    float readParam (PluginProcessor& proc, const juce::String& id)
    {
        if (auto* value = proc.parameters().getRawParameterValue (id))
            return value->load();

        return 0.0f;
    }

    void styleKnob (juce::Slider& slider)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        // Kein JUCE-Textfeld: Wert und Beschriftung zeichnet die Karte selbst,
        // damit Typografie und Abstaende zum Raster passen.
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setColour (juce::Slider::rotarySliderFillColourId, ui::theme::accent);
        slider.setColour (juce::Slider::rotarySliderOutlineColourId, ui::theme::hairline);
    }
} // namespace

SlotCard::SlotCard (PluginProcessor& processor, int slot, Listener& owner)
    : proc (processor),
      cardOwner (owner),
      slotIndex_ (slot)
{
    buildControls();
    setSize (180, kPreferredHeight);
}

SlotCard::~SlotCard()
{
    // Ein Zug, der mit der Karte endet (Seitenwechsel, Editor zu), schliesst
    // seinen Undo-Schritt, damit die Historie nicht offen bleibt.
    if (undoEditOpen)
        proc.endStateEdit();
}

void SlotCard::buildControls()
{
    // --- Rollenband: Schalter fuer die zweite Reglerseite ------------------
    pageButton.setStyle (ui::IconButton::Style::bare);
    pageButton.setGlyphColour (ui::theme::inkDim);
    pageButton.setGlyphSize (11.0f);
    pageButton.setTooltip ("Zweite Reglerseite: TRIM und FADES");
    pageButton.onClick = [this]
    {
        setPage ((page + 1) % pageCount());
    };
    addAndMakeVisible (pageButton);

    // --- Namenszeile: Laden und Loeschen ---------------------------------
    loadButton.setStyle (ui::IconButton::Style::bare);
    loadButton.setGlyphSize (12.0f);
    loadButton.setTooltip ("Sample in diesen Slot laden");
    loadButton.onClick = [this] { cardOwner.slotCardLoadRequested (slotIndex_); };
    addAndMakeVisible (loadButton);

    clearButton.setStyle (ui::IconButton::Style::bare);
    clearButton.setGlyphSize (12.0f);
    clearButton.setActiveColour (ui::theme::error);
    clearButton.setTooltip ("Slot leeren");
    clearButton.onClick = [this] { cardOwner.slotCardClearRequested (slotIndex_); };
    addAndMakeVisible (clearButton);

    // --- Fahnen ----------------------------------------------------------
    lockFlag.setTooltip ("Slot gegen Randomizer und Stilwechsel sperren");
    lockFlag.setActiveColour (ui::theme::accent);
    lockFlag.onClick = [this]
    {
        proc.setSlotLocked (slotIndex_, ! locked);
        locked = ! locked;
        lockFlag.setToggleState (locked, juce::dontSendNotification);
        repaint();
        cardOwner.slotCardChanged (slotIndex_);
    };
    addAndMakeVisible (lockFlag);

    muteFlag.setTooltip ("Slot stumm schalten");
    muteFlag.setActiveColour (ui::theme::error);
    muteFlag.onClick = [this]
    {
        const auto id = "l" + juce::String (slotIndex_) + "_mute";
        const auto* desc = ParameterRegistry::get().find (id);

        if (desc == nullptr)
            return;

        writeParam (*desc, readParam (proc, id) >= 0.5f ? 0.0 : 1.0);
        refreshFlags (proc.captureState());
        repaint();
        cardOwner.slotCardChanged (slotIndex_);
    };
    addAndMakeVisible (muteFlag);

    soloFlag.setTooltip ("Nur diesen Slot spielen");
    soloFlag.setActiveColour (ui::theme::ok);
    soloFlag.onClick = [this]
    {
        const auto id = "l" + juce::String (slotIndex_) + "_solo";
        const auto* desc = ParameterRegistry::get().find (id);

        if (desc == nullptr)
            return;

        writeParam (*desc, readParam (proc, id) >= 0.5f ? 0.0 : 1.0);
        refreshFlags (proc.captureState());
        repaint();
        cardOwner.slotCardChanged (slotIndex_);
    };
    addAndMakeVisible (soloFlag);

    keyFlag.setTooltip ("KEY TRACK: Slot folgt der gespielten MIDI-Note");
    keyFlag.setActiveColour (ui::theme::warn);
    keyFlag.onClick = [this]
    {
        proc.setSlotKeyTracked (slotIndex_, ! keyTracked);
        keyTracked = ! keyTracked;
        keyFlag.setToggleState (keyTracked, juce::dontSendNotification);
        repaint();
        cardOwner.slotCardChanged (slotIndex_);
    };
    addAndMakeVisible (keyFlag);

    // --- Regler ----------------------------------------------------------
    static const char* const primaryIds[]   { "vol", "pitch", "stretch" };
    static const char* const secondaryIds[] { "trimstart", "trimend", "fadein", "fadeout" };

    const auto addKnob = [this] (const juce::String& suffix, bool isPrimary)
    {
        const auto id = "l" + juce::String (slotIndex_) + "_" + suffix;
        const auto* desc = ParameterRegistry::get().find (id);

        if (desc == nullptr)
            return;

        Knob knob;
        knob.desc = desc;
        knob.primary = isPrimary;
        knob.slider = std::make_unique<juce::Slider>();

        auto& slider = *knob.slider;
        styleKnob (slider);

        // ID = Parameter-ID: macht die Regler fuer Tests und Accessibility greifbar.
        slider.setComponentID (id);

        // Kein Raster: der Wert ist normalisiert (0..1), ein Intervall wuerde ihn
        // auf 4 Stellen runden — bei dB waere das ein sichtbarer Anzeigefehler.
        slider.setRange (0.0, 1.0, 0.0);
        slider.setDoubleClickReturnValue (true, desc->normalisedDefault());
        slider.setValue (readParam (proc, id), juce::dontSendNotification);

        // Anzeigetext in Anzeige-Einheiten (dB, Halbtoene, %).
        slider.textFromValueFunction = [desc] (double v) { return desc->format ((float) v); };
        slider.updateText();

        auto* const sliderPointer = &slider;

        slider.onValueChange = [this, desc, sliderPointer]
        {
            writeParam (*desc, sliderPointer->getValue());
            repaint();
            cardOwner.slotCardChanged (slotIndex_);
        };

        // H1/M18: Ein Reglerzug ist EINE Aenderung. Waehrend des Zugs gehen nur
        // die Slot-Parameter live in die Voice; Vorab-Rendering (WSOLA) und der
        // Undo-Punkt (voller Zustand) kommen einmal am Ende.
        slider.onDragStart = [this] { dragging = true; };
        slider.onDragEnd   = [this] { finishDrag(); };

        addChildComponent (slider);   // Sichtbarkeit steuert die Seite
        knobs.push_back (std::move (knob));
    };

    for (const auto* suffix : primaryIds)
        addKnob (suffix, true);

    for (const auto* suffix : secondaryIds)
        addKnob (suffix, false);

    setPage (0);
}

void SlotCard::setPage (int newPage)
{
    page = juce::jlimit (0, pageCount() - 1, newPage);

    for (auto& knob : knobs)
    {
        if (knob.slider == nullptr)
            continue;

        const auto visible = (knob.primary && page == 0) || (! knob.primary && page == 1);
        knob.slider->setVisible (visible);
    }

    // Chevron zeigt an, dass es weitergeht: zugeklappt = runter, offen = hoch.
    pageButton.setGlyph (page == 0 ? ui::icons::Glyph::chevronDown
                                   : ui::icons::Glyph::chevronUp);

    resized();
    repaint();
}

void SlotCard::writeParam (const ParamDesc& desc, double normalised)
{
    if (dragging && ! undoEditOpen)
    {
        // Erste Aenderung des Zugs: Zustand VOR der Aenderung merken (ein
        // `captureState()` je Zug). Ein Klick ohne Aenderung legt nichts an.
        proc.beginStateEdit ("Slot-Regler");
        undoEditOpen = true;
    }

    if (auto* parameter = proc.parameters().getParameter (desc.id))
        parameter->setValueNotifyingHost ((float) juce::jlimit (0.0, 1.0, normalised));

    // Sofort in den Renderer: der naechste Kick klingt mit dem neuen Wert.
    if (dragging)
    {
        proc.applySlotSettingsLive (slotIndex_);
        preRenderPending = true;
    }
    else
    {
        proc.applySlotSettings (slotIndex_);
    }
}

void SlotCard::finishDrag()
{
    dragging = false;

    // Der letzte Wert wird immer vorgerendert, auch wenn der Zug mitten in
    // einer Bewegung endet.
    if (preRenderPending)
    {
        preRenderPending = false;
        proc.applySlotSettings (slotIndex_);
    }

    if (undoEditOpen)
    {
        undoEditOpen = false;
        proc.endStateEdit();
    }
}

void SlotCard::refreshFlags (const KickState& state)
{
    const auto prefix = "l" + juce::String (slotIndex_) + "_";

    locked     = state.isLocked (slotIndex_);
    keyTracked = state.isKeyTracked (slotIndex_);
    muted      = readParam (proc, prefix + "mute") >= 0.5f;
    soloed     = readParam (proc, prefix + "solo") >= 0.5f;

    lockFlag.setToggleState (locked, juce::dontSendNotification);
    muteFlag.setToggleState (muted, juce::dontSendNotification);
    soloFlag.setToggleState (soloed, juce::dontSendNotification);
    keyFlag.setToggleState (keyTracked, juce::dontSendNotification);
}

void SlotCard::refreshKnobs()
{
    for (auto& knob : knobs)
    {
        if (knob.slider == nullptr || knob.desc == nullptr)
            continue;

        auto& slider = *knob.slider;

        if (slider.isMouseButtonDown())
            continue;

        const auto value = readParam (proc, knob.desc->id);

        if (std::abs ((float) slider.getValue() - value) > 1.0e-4f)
            slider.setValue (value, juce::dontSendNotification);

        slider.updateText();
    }
}

void SlotCard::refresh (const KickState& state)
{
    const auto& sample = state.getSample (slotIndex_);

    stateHasSample = sample.has_value() && sample->isValid();
    sampleName     = stateHasSample ? sample->fileName : juce::String();
    role           = state.getRole (slotIndex_);
    sampleLength   = proc.getSlotEnvelope (slotIndex_).lengthSeconds;

    detailText = stateHasSample
                     ? (sampleLength > 0.0 ? juce::String (sampleLength * 1000.0, 0) + " ms"
                                           : juce::String ("-"))
                     : juce::String ("LEER");

    const auto prefix = "l" + juce::String (slotIndex_) + "_";

    if (const auto* volume = ParameterRegistry::get().find (prefix + "vol"))
        volumeDb = volume->toEngineering (state.getParam (volume->id));

    refreshFlags (state);
    refreshKnobs();

    clearButton.setEnabled (stateHasSample);
    clearButton.setAlpha (stateHasSample ? 1.0f : 0.35f);

    // Ein leerer Slot soll nicht mit einem belegten um Aufmerksamkeit
    // konkurrieren: Regler und Fahnen werden gedaempft, nicht versteckt
    // (die Parameter gelten weiter und bleiben bedienbar).
    const auto contentAlpha = stateHasSample ? 1.0f : 0.45f;

    for (auto& knob : knobs)
        if (knob.slider != nullptr)
            knob.slider->setAlpha (contentAlpha);

    loadButton.setAlpha (stateHasSample ? 0.75f : 1.0f);
    lockFlag.setAlpha (contentAlpha);
    muteFlag.setAlpha (contentAlpha);
    soloFlag.setAlpha (contentAlpha);
    keyFlag.setAlpha (contentAlpha);

    repaint();
}

// ---------------------------------------------------------------------------
// Zeichnen
// ---------------------------------------------------------------------------
void SlotCard::paintBand (juce::Graphics& g, juce::Rectangle<int> area) const
{
    const auto accent = ui::paint::roleColour (role);
    const auto band   = area.toFloat();

    // Grundflaeche des Bandes
    g.setColour (accent.withAlpha (stateHasSample ? 0.14f : 0.05f));
    g.fillRect (band);

    // Rollenfarbe als schmale Kante links - der schnellste Weg, einen Part zu finden.
    g.setColour (accent.withAlpha (stateHasSample ? 1.0f : 0.32f));
    g.fillRect (band.withWidth (3.0f));

    // Beschriftung: Rollenname links, Seiten-Schalter rechts (Kind).
    g.setFont (ui::theme::trackedFont (9.5f, 0.15f));
    g.setColour (stateHasSample ? ui::theme::ink : ui::theme::inkFaint);
    g.drawText (bandLabel(), area.withTrimmedLeft (9).withTrimmedRight (20),
                juce::Justification::centredLeft, false);

    // Der Pegel steht als Zahl unter dem VOL-Regler; eine zweite Linie im Band
    // waere doppelt und wirkt wie eine Unterstreichung.
}

void SlotCard::paintKnobs (juce::Graphics& g) const
{
    // Auf der Detailseite stehen vier Regler in derselben Breite. Die
    // Beschriftung wird dort kleiner und enger gesetzt, damit "TRIM START"
    // nicht abgeschnitten wird.
    auto visibleKnobs = 0;

    for (const auto& knob : knobs)
        if (knob.slider != nullptr && knob.slider->isVisible())
            ++visibleKnobs;

    const auto captionFont = visibleKnobs >= 4 ? ui::theme::trackedFont (6.8f, 0.06f)
                                              : ui::theme::trackedFont (7.8f, 0.14f);

    for (const auto& knob : knobs)
    {
        if (knob.desc == nullptr || knob.area.isEmpty() || knob.slider == nullptr)
            continue;

        if (! knob.slider->isVisible())
            continue;

        auto cell = knob.area;

        // Beschriftung oben. Bei vier Reglern ist die Zelle schmal ("TRIM
        // START" passt dann nicht in voller Breite), deshalb wird die Schrift
        // eingepasst statt in die Nachbarzelle zu laufen.
        g.setFont (captionFont);
        g.setColour (ui::theme::inkFaint);
        g.drawFittedText (knob.desc->displayName.toUpperCase(), cell.removeFromTop (11),
                          juce::Justification::centred, 1, 0.85f);

        // Wert unten - im Display-Schnitt, damit die Zahl zuerst ins Auge faellt.
        auto valueRow = cell.removeFromBottom (14);
        const auto valueText = knob.desc->format ((float) knob.slider->getValue());
        const auto touched = knob.slider->isMouseButtonDown();

        g.setFont (ui::theme::numberFont (12.0f));
        g.setColour (touched ? ui::theme::accentText : ui::theme::ink);
        g.drawText (valueText, valueRow, juce::Justification::centred, false);
    }
}

juce::String SlotCard::bandLabel() const
{
    if (role != Role::none)
        return ui::paint::roleName (role);

    return "SLOT " + juce::String (slotIndex_ + 1);
}

void SlotCard::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto accent = ui::paint::roleColour (role);

    // --- Karte ------------------------------------------------------------
    ui::theme::paintRaised (g, bounds, ui::theme::surface);

    // Oberkante in der Rollenfarbe: verbindet Karte und Visualiser.
    g.setColour (accent.withAlpha (stateHasSample ? 0.55f : 0.18f));
    g.fillRect (juce::Rectangle<float> (bounds.getX() + 1.0f, bounds.getY(),
                                        bounds.getWidth() - 2.0f, 1.5f));

    paintBand (g, bandArea);

    // --- Namenszeile: Sample-Name links, Dauer rechts ----------------------
    auto nameRowLocal = nameArea;

    g.setFont (ui::theme::microFont());
    g.setColour (ui::theme::inkFaint);
    g.drawText (detailText, nameRowLocal.removeFromRight (36),
                juce::Justification::centredRight, false);

    nameRowLocal.removeFromRight (4);

    g.setFont (ui::fonts::body (10.5f));

    if (stateHasSample)
    {
        g.setColour (ui::theme::inkDim);
        g.drawFittedText (sampleName, nameRowLocal, juce::Justification::centredLeft, 1);
    }
    else
    {
        g.setColour (ui::theme::inkFaint);
        g.drawText ("Sample laden", nameRowLocal, juce::Justification::centredLeft, false);
    }

    paintKnobs (g);

    // --- Fahnenzeile: dezente Trennlinie ---------------------------------
    ui::theme::drawRuleH (g, (float) flagsArea.getX(), (float) flagsArea.getRight(),
                          (float) flagsArea.getY() - 1.0f,
                          ui::theme::hairline.withAlpha (0.7f));

    // --- Leer-Zustand -----------------------------------------------------
    if (! stateHasSample)
    {
        // Dezenter Rahmen, damit ein freier Slot nicht wie ein Fehler wirkt.
        g.setColour (ui::theme::hairline.withAlpha (0.6f));
        g.drawRoundedRectangle (bounds.reduced (0.5f), ui::theme::radius, 1.0f);
    }
}

void SlotCard::resized()
{
    auto area = getLocalBounds().reduced (kPad, 6);

    bandArea = area.removeFromTop (kBandHeight);
    area.removeFromTop (kGap);

    // Rollenband: rechts der Seiten-Schalter.
    auto bandRow = bandArea;
    pageButton.setBounds (bandRow.removeFromRight (20).withSizeKeepingCentre (16, 16));

    // Namenszeile: rechts LOAD und Loeschen.
    auto nameRow = area.removeFromTop (kNameHeight);

    clearButton.setBounds (nameRow.removeFromRight (18));
    nameRow.removeFromRight (2);
    loadButton.setBounds (nameRow.removeFromRight (18));
    nameRow.removeFromRight (4);
    nameArea = nameRow;

    area.removeFromTop (kGap);

    flagsArea = area.removeFromBottom (kFlagsHeight);
    area.removeFromBottom (kGap);

    knobArea = area;

    // Fahnen gleichmaessig verteilen.
    auto flagRow = flagsArea;
    const auto flagCount = 4;
    const auto flagWidth = juce::jmin (30, juce::jmax (20, flagRow.getWidth() / flagCount - 2));

    const auto place = [&flagRow, flagWidth] (ui::IconButton& button)
    {
        button.setBounds (flagRow.removeFromLeft (flagWidth)
                              .withSizeKeepingCentre (flagWidth, flagWidth));
        flagRow.removeFromLeft (3);
    };

    place (lockFlag);
    place (muteFlag);
    place (soloFlag);
    place (keyFlag);

    // Regler: die sichtbare Seite bekommt die ganze Flaeche.
    std::vector<Knob*> visibleKnobs;

    for (auto& knob : knobs)
        if (knob.slider != nullptr && knob.slider->isVisible())
            visibleKnobs.push_back (&knob);

    if (visibleKnobs.empty() || knobArea.getWidth() <= 0)
        return;

    const auto count     = (int) visibleKnobs.size();
    const auto cellWidth = knobArea.getWidth() / juce::jmax (1, count);

    // Reglergroesse: bei drei Reglern groesser als bei vier.
    const auto maxKnob = count <= 3 ? 46 : 36;
    const auto diameter = juce::jmin (maxKnob, juce::jmax (24, knobArea.getHeight() - 26));

    for (int i = 0; i < count; ++i)
    {
        auto& knob = *visibleKnobs[(size_t) i];

        knob.area = juce::Rectangle<int> (knobArea.getX() + i * cellWidth, knobArea.getY(),
                                          cellWidth, knobArea.getHeight());

        auto sliderArea = knob.area;
        sliderArea.removeFromTop (11);      // Beschriftung
        sliderArea.removeFromBottom (14);   // Wert

        const auto size = juce::jmin (diameter, juce::jmin (sliderArea.getWidth(), sliderArea.getHeight()));

        knob.slider->setBounds (juce::Rectangle<int> (size, size)
                                    .withCentre (sliderArea.getCentre()));
    }
}

} // namespace bfka
