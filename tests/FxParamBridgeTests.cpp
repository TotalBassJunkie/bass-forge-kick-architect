#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <juce_events/juce_events.h>

#include <memory>

#include "core/ParameterRegistry.h"
#include "core/PresetIO.h"
#include "fx/FxParamBridge.h"
#include "fx/modules/DistortionModule.h"
#include "fx/modules/MultibandModule.h"
#include "plugin/PluginProcessor.h"

using namespace bfka;
using Catch::Matchers::WithinAbs;

// K2 (Audit 2026-11-18): Host-Automation der fx<S>_p<M>-Parameter.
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

    FxChain chainWith (const juce::String& type)
    {
        FxChain chain;
        chain.modules.push_back (makeModule (type));
        return chain;
    }

    float proxyValue (PluginProcessor& proc, int slot, int proxy)
    {
        if (auto* p = proc.parameters().getRawParameterValue (
                FxParamBridge::parameterId (slot, proxy)))
            return p->load();

        return -1.0f;
    }
} // namespace

TEST_CASE ("Proxy-Werkwerte folgen dem Referenz-Leer-Muster", "[fx][plugin]")
{
    const auto& registry = ParameterRegistry::get();

    for (int slot = 0; slot < registry.numFxSlots(); ++slot)
    {
        for (int proxy = 0; proxy < FxParamBridge::kNumProxies; ++proxy)
        {
            const auto* desc = registry.find (FxParamBridge::parameterId (slot, proxy));
            REQUIRE (desc != nullptr);

            INFO ("fx" << slot << "_p" << proxy);
            REQUIRE_THAT (desc->normalisedDefault(),
                          WithinAbs (FxParamBridge::defaultNormalised (proxy), 1.0e-6f));
        }
    }

    // MIX 100 %, OUT GAIN 1.0 - die Reserve bleibt 0.
    REQUIRE_THAT (registry.find ("fx0_p0")->normalisedDefault(),  WithinAbs (0.0f, 1.0e-6f));
    REQUIRE_THAT (registry.find ("fx0_p11")->normalisedDefault(), WithinAbs (0.0f, 1.0e-6f));
    REQUIRE_THAT (registry.find ("fx0_p12")->normalisedDefault(), WithinAbs (1.0f, 1.0e-6f));
    REQUIRE_THAT (registry.find ("fx0_p13")->normalisedDefault(), WithinAbs (0.5f, 1.0e-6f));
}

TEST_CASE ("Host-Automation der Proxys erreicht das Modul", "[fx][plugin]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    proc.setFxChain (chainWith ("dist"));

    REQUIRE (proc.getModule (0) != nullptr);
    REQUIRE (proc.getModule (0)->params()[0].id == "drive");

    // p0 = drive / 100 (gemessen, Spec §4.3).
    auto* drive = proc.parameters().getParameter ("fx0_p0");
    REQUIRE (drive != nullptr);

    drive->setValueNotifyingHost (0.5f);
    REQUIRE_THAT (proc.getModuleParam (0, 0), WithinAbs (50.0f, 1.0e-3f));

    // p12 = MIX, p13 = OUT GAIN / 2.
    proc.parameters().getParameter ("fx0_p12")->setValueNotifyingHost (0.25f);
    proc.parameters().getParameter ("fx0_p13")->setValueNotifyingHost (0.75f);

    const auto state = proc.captureState();
    REQUIRE (state.fxChain().modules.size() == 1);
    REQUIRE_THAT (state.fxChain().modules[0].mix,     WithinAbs (0.25f, 1.0e-6f));
    REQUIRE_THAT (state.fxChain().modules[0].outGain, WithinAbs (1.5f, 1.0e-6f));

    // p1 = mode / 12.
    proc.parameters().getParameter ("fx0_p1")->setValueNotifyingHost (0.5f);
    REQUIRE_THAT (proc.getModuleParam (0, 1), WithinAbs (6.0f, 1.0e-3f));
}

TEST_CASE ("shaper-Sonderfall: amount liegt auf p1", "[fx][plugin]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    proc.setFxChain (chainWith ("shaper"));

    auto* module = proc.getModule (0);
    REQUIRE (module != nullptr);

    const auto& params = module->params();
    REQUIRE (params[0].id == "sPre");
    REQUIRE (params[4].id == "amount");

    proc.parameters().getParameter ("fx0_p1")->setValueNotifyingHost (0.5f);
    REQUIRE_THAT (proc.getModuleParam (0, 4), WithinAbs (50.0f, 1.0e-3f));

    // sPre auf p0 (Bereich 0...3,5).
    proc.parameters().getParameter ("fx0_p0")->setValueNotifyingHost (0.5f);
    REQUIRE_THAT (proc.getModuleParam (0, 0), WithinAbs (1.75f, 1.0e-3f));

    // p4 ist beim shaper nicht gebrueckt: amount bleibt bei 50.
    proc.parameters().getParameter ("fx0_p4")->setValueNotifyingHost (0.0f);
    REQUIRE_THAT (proc.getModuleParam (0, 4), WithinAbs (50.0f, 1.0e-3f));
}

TEST_CASE ("Regleraenderungen schreiben den Host-Proxy zurueck", "[fx][plugin]")
{
    JuceGuiScope gui;

    PluginProcessor proc;
    proc.prepareToPlay (48000.0, 128);
    proc.setFxChain (chainWith ("dist"));

    proc.setModuleParam (0, 0, 80.0f);

    REQUIRE_THAT (proxyValue (proc, 0, 0), WithinAbs (0.8f, 1.0e-4f));

    proc.setModuleMix (0, 0.3f);
    proc.setModuleOutGain (0, 1.4f);

    REQUIRE_THAT (proxyValue (proc, 0, FxParamBridge::kMixIndex),
                  WithinAbs (0.3f, 1.0e-4f));
    REQUIRE_THAT (proxyValue (proc, 0, FxParamBridge::kOutGainIndex),
                  WithinAbs (0.7f, 1.0e-4f));
}

TEST_CASE ("Proxy-Automation uebersteht Speichern und Laden", "[fx][plugin]")
{
    JuceGuiScope gui;

    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getChildFile ("bfka-fx-proxy-bridge.bfkapreset");

    struct Cleanup
    {
        juce::File file;
        ~Cleanup() { file.deleteFile(); }
    } cleanup { file };

    {
        PluginProcessor source;
        source.prepareToPlay (48000.0, 128);
        source.setFxChain (chainWith ("dist"));

        source.parameters().getParameter ("fx0_p0")->setValueNotifyingHost (0.42f);
        source.parameters().getParameter ("fx0_p12")->setValueNotifyingHost (0.3f);
        source.parameters().getParameter ("fx0_p13")->setValueNotifyingHost (0.7f);

        PresetInfo info;
        info.name = "Proxy Bridge";

        juce::String error;
        REQUIRE (source.savePreset (file, info, error));
    }

    PluginProcessor target;
    target.prepareToPlay (48000.0, 128);

    juce::String error;
    REQUIRE (target.loadPreset (file, error));

    REQUIRE (target.getModule (0) != nullptr);
    REQUIRE_THAT (target.getModuleParam (0, 0), WithinAbs (42.0f, 1.0e-3f));

    const auto state = target.captureState();
    REQUIRE_THAT (state.fxChain().modules[0].mix,     WithinAbs (0.3f, 1.0e-4f));
    REQUIRE_THAT (state.fxChain().modules[0].outGain, WithinAbs (1.4f, 1.0e-4f));
}

TEST_CASE ("Referenzbereiche werden beim Import nicht geklemmt", "[fx]")
{
    // H21: dist.mode kennt 12 Modi, ott.time reicht bis 116,7.
    DistortionModule distortion;
    REQUIRE_THAT (distortion.params()[1].maxValue, WithinAbs (12.0f, 1.0e-6f));
    distortion.setParam (1, 12.0f);
    REQUIRE_THAT (distortion.getParam (1), WithinAbs (12.0f, 1.0e-6f));

    MultibandModule multiband;
    REQUIRE_THAT (multiband.params()[1].maxValue, WithinAbs (120.0f, 1.0e-6f));
    multiband.setParam (1, 116.7f);
    REQUIRE_THAT (multiband.getParam (1), WithinAbs (116.7f, 1.0e-4f));
}
