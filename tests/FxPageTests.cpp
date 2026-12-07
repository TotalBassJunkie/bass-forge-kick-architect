#include <catch2/catch_test_macros.hpp>

#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>

#include <functional>
#include <memory>
#include <utility>

#include "core/KickState.h"
#include "plugin/PluginEditor.h"
#include "plugin/PluginProcessor.h"
#include "ui/FxPage.h"
#include "ui/IconButton.h"
#include "ui/ModuleCard.h"

using namespace bfka;

// Rauchtest der Oberflaeche: baut die echten Komponenten, laid sie aus und
// zeichnet sie in ein Bild. Faengt Layout-/Nullzeiger-Fehler, die ein reiner
// Logik-Test nicht sieht.
namespace
{
    struct JuceGuiScope
    {
        juce::ScopedJuceInitialiser_GUI init;
    };

    FxModuleState makeModule (const juce::String& type)
    {
        FxModuleState state;
        state.type    = type;
        state.enabled = true;
        state.mix     = 1.0f;
        state.outGain = 1.0f;
        return state;
    }

    /** Sucht rekursiv den ersten TextButton mit dem Text (z. B. "X" oder "CP"). */
    juce::TextButton* findButton (juce::Component& root, const juce::String& text)
    {
        if (auto* button = dynamic_cast<juce::TextButton*> (&root))
            if (button->getButtonText() == text)
                return button;

        for (auto* child : root.getChildren())
            if (auto* found = findButton (*child, text))
                return found;

        return nullptr;
    }

    int countCards (juce::Component& root)
    {
        int count = dynamic_cast<ModuleCard*> (&root) != nullptr ? 1 : 0;

        for (auto* child : root.getChildren())
            count += countCards (*child);

        return count;
    }

    /** Message-Queue leerpumpen (async-Callbacks laufen lassen). */
    void pumpMessages()
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
    }

    /** Zeichnet eine Komponente einmal komplett in ein Bild. */
    void renderOnce (juce::Component& component, int width, int height)
    {
        component.setSize (width, height);

        juce::Image image (juce::Image::ARGB, juce::jmax (1, width), juce::jmax (1, height), true);
        juce::Graphics g (image);

        component.paintEntireComponent (g, true);
    }
} // namespace

TEST_CASE ("FX-Seite: leere Kette zeichnet ohne Karten", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxPage page (proc);
    renderOnce (page, 1000, 620);

    REQUIRE (proc.getEngineModuleCount() == 0);
}

TEST_CASE ("FX-Seite: Karten aus dem Zustand, inkl. unbekanntem Typ", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("ott"));
    chain.modules.push_back (makeModule ("eq"));
    chain.modules.push_back (makeModule ("reverb"));
    chain.modules.push_back (makeModule ("voelligNeu"));
    proc.setFxChain (chain);

    FxPage page (proc);
    renderOnce (page, 1000, 620);

    page.selectSlot (3);
    page.selectSlot (-1);
    page.selectSlot (99);
    page.selectSlot (0);

    renderOnce (page, 1000, 620);

    REQUIRE (proc.getEngineModuleCount() == 4);
}

TEST_CASE ("FX-Seite: syncFromProcessor nach Zustandswechsel", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxPage page (proc);
    renderOnce (page, 1000, 620);

    // Zustand von aussen setzen (z. B. Preset-Laden) und neu einlesen.
    FxChain chain;
    chain.bypassAll = true;
    chain.modules.push_back (makeModule ("dynEq"));
    proc.setFxChain (chain);

    page.syncFromProcessor();
    renderOnce (page, 1000, 620);

    REQUIRE (proc.getFxChain().modules.size() == 1);
}

TEST_CASE ("Editor: KICK-Seite und FX-Seite werden gebaut und gezeichnet", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("multiband"));
    proc.setFxChain (chain);

    std::unique_ptr<juce::AudioProcessorEditor> editor (proc.createEditor());
    REQUIRE (editor != nullptr);

    renderOnce (*editor, 1180, 720);
    renderOnce (*editor, 900, 560);

    REQUIRE (proc.getEngineModuleCount() == 1);
}

TEST_CASE ("H12: Strukturaktion behaelt live geaenderte Reglerwerte", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("eq"));
    proc.setFxChain (chain);

    FxPage page (proc);
    renderOnce (page, 1000, 620);

    // Regler live aendern: geht nur in den Prozessor, nicht ins Seitenmodell.
    proc.setModuleParam (0, 0, 3.0f);
    const auto changed = proc.getModuleParam (0, 0);

    // Strukturaktion ueber die Karte (CP = Duplizieren), danach Message-Queue.
    auto* duplicate = findButton (page, "CP");
    REQUIRE (duplicate != nullptr);
    duplicate->onClick();
    pumpMessages();

    REQUIRE (proc.getFxChain().modules.size() == 2);
    CHECK (proc.getModuleParam (0, 0) == changed);
}

TEST_CASE ("H13/H14: Karten-Klick zerstoert die Karte erst nach dem Callback", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("eq"));
    chain.modules.push_back (makeModule ("ott"));
    proc.setFxChain (chain);

    {
        FxPage page (proc);
        renderOnce (page, 1000, 620);
        REQUIRE (countCards (page) == 2);

        // X entfernt Modul 0; die Karte lebt waehrend des Klicks weiter.
        auto* remove = findButton (page, "X");
        REQUIRE (remove != nullptr);
        remove->onClick();

        REQUIRE (proc.getFxChain().modules.size() == 1);
        CHECK (countCards (page) == 2);   // noch nicht neu gebaut (H13)

        pumpMessages();
        CHECK (countCards (page) == 1);

        // Klick und sofortiger Abbau der Seite: der wartende Rebuild darf
        // nicht auf die zerstoerte Seite zugreifen (SafePointer).
        auto* removeAgain = findButton (page, "X");
        REQUIRE (removeAgain != nullptr);
        removeAgain->onClick();
    }

    pumpMessages();

    REQUIRE (proc.getFxChain().modules.empty());
}

TEST_CASE ("H14: offenes Add-Menue, Seite zerstoeren, Queue pumpen", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    {
        FxPage page (proc);
        renderOnce (page, 1000, 620);

        // `+ ADD MODULE` oeffnet das Auswahlmenue asynchron.
        std::function<ui::IconButton* (juce::Component&)> findIcon = [&] (juce::Component& c) -> ui::IconButton*
        {
            if (auto* b = dynamic_cast<ui::IconButton*> (&c))
                return b;

            for (auto* child : c.getChildren())
                if (auto* found = findIcon (*child))
                    return found;

            return nullptr;
        };

        if (auto* add = findIcon (page))
            add->onClick();
    }

    // Menue schliessen: das Ergebnis-Lambda laeuft auf der zerstoerten Seite
    // nicht mehr (SafePointer).
    juce::PopupMenu::dismissAllActiveMenus();
    pumpMessages();

    REQUIRE (proc.getFxChain().modules.empty());
}

// M17: eine unsichtbare Seite aktualisiert ihre Karten nicht.
TEST_CASE ("FX-Seite: Timer ohne Sichtbarkeit -> refresh-Zaehler 0 (M17)", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("eq"));
    proc.setFxChain (chain);

    FxPage page (proc);
    renderOnce (page, 1000, 620);

    REQUIRE_FALSE (page.isShowing());

    for (int i = 0; i < 5; ++i)
        page.runTimerTick();

    REQUIRE (page.refreshTickCount() == 0);

    // Zur Gegenprobe: erzwungene Ticks laufen durch.
    page.runTimerTick (true);
    REQUIRE (page.refreshTickCount() == 1);
}

// M19: LOOP loest nach 1,5 s einen Kick aus.
TEST_CASE ("FX-Seite: loopEnabled + Timer-Tick -> Trigger-Zaehler steigt (M19)", "[ui][editor]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxPage page (proc);
    renderOnce (page, 1000, 620);

    // Ohne Loop passiert nie etwas.
    page.runTimerTick (true);
    REQUIRE (page.loopTriggerCount() == 0);

    page.setLoopEnabled (true);
    REQUIRE (page.isLoopEnabled());

    // Direkt nach dem Einschalten ist die 1,5-s-Frist noch nicht um.
    page.runTimerTick (true);
    REQUIRE (page.loopTriggerCount() == 0);

    juce::Thread::sleep (1600);
    page.runTimerTick (true);
    REQUIRE (page.loopTriggerCount() == 1);

    // Schon wieder innerhalb der Frist: kein zweiter Kick.
    page.runTimerTick (true);
    REQUIRE (page.loopTriggerCount() == 1);

    page.setLoopEnabled (false);
    juce::Thread::sleep (1600);
    page.runTimerTick (true);
    REQUIRE (page.loopTriggerCount() == 1);
}

// Audit N23: Strukturaktion = ein Undo-Schritt; Statusmeldung laeuft ab
TEST_CASE ("N23: FX-Strukturaktion ist ein Undo-Schritt, Status laeuft ab", "[ui][editor][audit]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);

    FxChain chain;
    chain.modules.push_back (makeModule ("eq"));
    proc.setFxChain (chain);

    FxPage page (proc);
    renderOnce (page, 1000, 620);

    REQUIRE_FALSE (proc.canUndo());

    // Duplizieren (CP) aendert die Struktur: genau ein Undo-Schritt.
    auto* duplicate = findButton (page, "CP");
    REQUIRE (duplicate != nullptr);
    duplicate->onClick();
    pumpMessages();

    REQUIRE (proc.getFxChain().modules.size() == 2);
    REQUIRE (proc.canUndo());

    REQUIRE (proc.undo());
    REQUIRE (proc.getFxChain().modules.size() == 1);
    REQUIRE_FALSE (proc.canUndo());

    // Status: ein Klick auf LOCK setzt eine Meldung, die nach dem Timeout
    // vom Timer entfernt wird.
    auto* lock = findButton (page, "LOCK");

    if (lock == nullptr)
        lock = findButton (page, "LOCKED");

    REQUIRE (lock != nullptr);
    lock->onClick();
    REQUIRE (page.statusMessage().isNotEmpty());

    page.runTimerTick (true);
    REQUIRE (page.statusMessage().isNotEmpty());

    page.backdateStatusForTesting (FxPage::kStatusTimeoutMs + 100.0);
    page.runTimerTick (true);
    REQUIRE (page.statusMessage().isEmpty());
}
