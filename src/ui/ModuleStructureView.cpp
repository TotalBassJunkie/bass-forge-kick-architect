#include "ui/ModuleStructureView.h"

#include "fx/modules/ConvolverModule.h"
#include "fx/modules/DynamicEqModule.h"
#include "fx/modules/MultibandModule.h"
#include "plugin/PluginProcessor.h"
#include "ui/UiTheme.h"
#include "ui/editors/ConvolverView.h"
#include "ui/editors/DynamicEqView.h"
#include "ui/editors/FinalizerView.h"
#include "ui/editors/KickShaperView.h"
#include "ui/editors/MidSideEqView.h"
#include "ui/editors/MultibandView.h"

namespace bfka
{

// ---------------------------------------------------------------------------
// Basisklasse
// ---------------------------------------------------------------------------
ModuleStructureView::ModuleStructureView (PluginProcessor& processor, int slotIndex)
    : proc (processor),
      moduleSlot (slotIndex)
{
    setOpaque (false);

    // N37: jede Ansicht ist fuer Screenreader eine benannte Gruppe.
    setFocusContainerType (FocusContainerType::focusContainer);
    setTitle ("Module editor");

    wheelTimer.onTimeout = [this] { closeWheelEdit(); };
}

ModuleStructureView::~ModuleStructureView()
{
    // Wird die Ansicht mitten in einer Geste abgebaut (Kettenumbau), darf die
    // Struktur nicht im Modul verloren gehen.
    flushStructureWriteBack();
    endUndoGesture();
}

std::unique_ptr<juce::AccessibilityHandler> ModuleStructureView::createAccessibilityHandler()
{
    return ui::makeGroupHandler (*this);
}

ui::AccessibleValueArea& ModuleStructureView::addParamAccessor (const juce::String& title,
                                                                const juce::String& paramId,
                                                                const juce::String& unit,
                                                                bool logScale,
                                                                std::function<double (double)> clampValue)
{
    ui::AccessibleValueArea::Spec spec;
    spec.title    = title;
    spec.unit     = unit;
    spec.logScale = logScale;

    if (const auto* module = proc.getModule (moduleSlot))
    {
        const auto index = findParamIndex (paramId);

        if (index >= 0)
        {
            const auto& desc = module->params()[(size_t) index];
            spec.minValue = (double) desc.minValue;
            spec.maxValue = (double) desc.maxValue;
        }
    }

    spec.get = [this, paramId] { return (double) getParamValue (paramId); };
    spec.set = [this, paramId, clampValue] (double value)
    {
        if (clampValue != nullptr)
            value = clampValue (value);

        setParamValue (paramId, (float) value);
        refresh();
        repaint();
    };

    auto accessor = std::make_unique<ui::AccessibleValueArea> (std::move (spec));
    auto& ref = *accessor;

    addAndMakeVisible (ref);
    ref.setBounds (getLocalBounds());
    accessors.push_back (std::move (accessor));

    return ref;
}

void ModuleStructureView::syncNodeAccessors (int nodeCount, const NodeSpecMaker& makeSpecs)
{
    nodeCount = juce::jmax (0, nodeCount);

    if (nodeCount == nodeAccessorNodes)
        return;

    nodeAccessors.clear();
    nodeAccessorNodes = nodeCount;

    for (int node = 0; node < nodeCount; ++node)
    {
        auto specs = makeSpecs (node);

        for (size_t slot = 0; slot < specs.size(); ++slot)
        {
            auto area = std::make_unique<ui::AccessibleValueArea> (std::move (specs[slot]));
            area->setFillsParent (false);
            addAndMakeVisible (*area);
            nodeAccessors.push_back ({ node, (int) slot, std::move (area) });
        }
    }
}

void ModuleStructureView::placeNodeAccessors (
    const std::function<juce::Rectangle<int> (int node, int slot)>& boundsFor)
{
    for (auto& proxy : nodeAccessors)
        proxy.area->setBounds (boundsFor (proxy.node, proxy.slot));
}

void ModuleStructureView::beginUndoGesture (const juce::String& name)
{
    if (undoGestureOpen)
        return;

    proc.beginStateEdit (name);
    undoGestureOpen = true;
}

void ModuleStructureView::closeWheelEdit()
{
    if (wheelEditOpen)
        endUndoGesture();
}

void ModuleStructureView::touchWheelEdit (const juce::String& undoName, int key)
{
    if (wheelEditOpen && key != wheelKey)
        endUndoGesture();   // anderes Ziel: eigener Schritt

    if (! undoGestureOpen)
    {
        beginUndoGesture (undoName);
        wheelEditOpen = true;
    }

    wheelKey = key;

    if (wheelEditOpen)
        wheelTimer.startTimer (wheelCoalesceMs);
}

void ModuleStructureView::endUndoGesture()
{
    wheelTimer.stopTimer();
    wheelEditOpen = false;

    // Die Kette kommt einmal je Geste in den Zustand (vor dem Undo-Abschluss).
    if (paramEditsPending)
    {
        paramEditsPending = false;
        proc.commitFxChainEdits();
    }

    // Struktur-Aenderungen (z. B. Rad-Schub an Knoten) vor dem Undo-Abschluss in die Kette.
    if (undoGestureOpen)
        flushStructureWriteBack();

    if (! undoGestureOpen)
        return;

    undoGestureOpen = false;
    proc.endStateEdit();
}

void ModuleStructureView::flushStructureWriteBack()
{
    if (! structureDirty)
        return;

    structureDirty = false;
    proc.writeBackModuleStates();
}

void ModuleStructureView::paint (juce::Graphics& g)
{
    auto area = getLocalBounds();

    ui::theme::paintPanel (g, area.toFloat(), ui::theme::panelDeep, 6.0f);

    paintContent (g, area.reduced (1));
}

void ModuleStructureView::paintTitle (juce::Graphics& g, juce::Rectangle<int> area,
                                      const juce::String& text)
{
    g.setFont (ui::theme::sectionFont());
    g.setColour (ui::theme::textDim);
    g.drawText (text, area.reduced (6, 3), juce::Justification::topLeft, false);
}

int ModuleStructureView::findParamIndex (const juce::String& id) const
{
    const auto* module = proc.getModule (moduleSlot);

    if (module == nullptr)
        return -1;

    const auto& descriptors = module->params();

    for (size_t i = 0; i < descriptors.size(); ++i)
        if (descriptors[i].id == id)
            return (int) i;

    return -1;
}

float ModuleStructureView::getParamValue (const juce::String& id) const
{
    const auto index = findParamIndex (id);

    return index >= 0 ? proc.getModuleParam (moduleSlot, index) : 0.0f;
}

void ModuleStructureView::setParamValue (const juce::String& id, float value)
{
    const auto index = findParamIndex (id);

    if (index >= 0)
        proc.setModuleParam (moduleSlot, index, value);
}

void ModuleStructureView::setParamValueLive (const juce::String& id, float value,
                                             const juce::String& undoName)
{
    const auto index = findParamIndex (id);

    if (index < 0)
        return;

    // Erst der Undo-Punkt (Zustand VOR der ersten Aenderung), dann schreiben.
    beginUndoGesture (undoName);
    proc.setModuleParamLive (moduleSlot, index, value);
    paramEditsPending = true;
}

// ---------------------------------------------------------------------------
// Fabrik
// ---------------------------------------------------------------------------
std::unique_ptr<ModuleStructureView> createStructureView (PluginProcessor& processor, int slotIndex)
{
    const auto* module = processor.getModule (slotIndex);

    if (module == nullptr)
        return {};

    switch (module->type())
    {
        case FxType::multiband:
            return std::make_unique<MultibandView> (processor, slotIndex);

        case FxType::convolver:
            return std::make_unique<ConvolverView> (processor, slotIndex);

        case FxType::dynamicEq:
            return std::make_unique<DynamicEqView> (processor, slotIndex);

        case FxType::midSideEq:
            return std::make_unique<MidSideEqView> (processor, slotIndex);

        case FxType::kickShaper:
            return std::make_unique<KickShaperView> (processor, slotIndex);

        case FxType::finalizer:
            return std::make_unique<FinalizerView> (processor, slotIndex);

        default:
            break;
    }

    return {};
}

} // namespace bfka
