#include "fx/FxParamBridge.h"

#include <array>
#include <cmath>
#include <initializer_list>

namespace bfka
{

namespace
{
    using MappingTable = std::array<FxProxyMapping, FxParamBridge::kNumProxies>;

    /**
     * Baut eine Tabelle aus einer Attributliste; die restlichen Plaetze bleiben
     * unbelegt (Attribut nullptr). MIX/OUTGAIN stehen nicht in der Tabelle,
     * sondern werden von der Ketten-Engine selbst gefuehrt.
     */
    constexpr MappingTable makeTable (std::initializer_list<FxProxyMapping> entries) noexcept
    {
        MappingTable table {};

        size_t i = 0;

        for (const auto& entry : entries)
        {
            if (i >= table.size())
                break;

            table[i++] = entry;
        }

        return table;
    }

    // Die Bereiche folgen docs/specs/fx-param-bridge.md Abschnitt 8/9. Wo die
    // Referenz keinen belastbaren Bereich liefert, steht der Deskriptorbereich
    // des Moduls (dort als "offen" dokumentiert).
    constexpr MappingTable kFilters = makeTable ({
        { "type",     0.0f,     5.0f, false },
        { "slope",    0.0f,     4.0f, false },
        { "cutoff",  20.0f, 20000.0f, true  },
        { "reso",     0.0f,   100.0f, false },
        { "drive",    0.0f,   100.0f, false },
        { "polarity", 0.0f,     1.0f, false }
    });

    constexpr MappingTable kEqualizer = makeTable ({
        { "lowgain",  -18.0f,    18.0f, false },
        { "lowfreq",   16.0f,   200.0f, true  },
        { "midgain",  -18.0f,    18.0f, false },
        { "midfreq",   20.0f,  5000.0f, true  },
        { "midq",       0.1f,    10.0f, true  },
        { "highgain", -18.0f,    18.0f, false },
        { "highfreq", 800.0f, 20000.0f, true  },
        { "middyn",     0.0f,   100.0f, false }
    });

    constexpr MappingTable kMidSideEq = makeTable ({
        { "midlow",   -18.0f,  18.0f, false },
        { "midhigh",  -18.0f,  18.0f, false },
        { "sidelow",  -18.0f,  18.0f, false },
        { "sidehigh", -18.0f,  18.0f, false },
        { "width",      0.0f, 200.0f, false },
        { "middyn",     0.0f, 100.0f, false },
        { "sidedyn",    0.0f, 100.0f, false },
        { "msolo",      0.0f,   1.0f, false },
        { "ssolo",      0.0f,   1.0f, false },
        { "mmute",      0.0f,   1.0f, false },
        { "smute",      0.0f,   1.0f, false }
    });

    // dist: p0 = drive/100 und p1 = mode/12 sind gemessen (Spec §4.3/§8).
    constexpr MappingTable kDistortion = makeTable ({
        { "drive",  0.0f, 100.0f, false },
        { "mode",   0.0f,  12.0f, false },
        { "folds",  0.0f,  10.0f, false },
        { "agc",    0.0f,   1.0f, false },
        { "eqmode", 0.0f,   2.0f, false },
        { "flip",   0.0f,   1.0f, false }
    });

    // shaper-Sonderfall (Spec §6): amount liegt auf p1, sPost/sLine/shape sind
    // nicht gebrueckt.
    constexpr MappingTable kKickShaper = makeTable ({
        { "sPre",   0.0f,   3.5f, false },
        { "amount", 0.0f, 100.0f, false }
    });

    constexpr MappingTable kTransientShaper = makeTable ({
        { "amount", 0.0f, 100.0f, false },
        { "attack", 0.0f, 100.0f, false },
        { "duck",   0.0f, 100.0f, false },
        { "speed", 16.0f, 200.0f, false }
    });

    constexpr MappingTable kConvolver = makeTable ({
        { "wet",     0.0f, 100.0f, false },
        { "stereo",  0.0f, 100.0f, false },
        { "tone",    0.0f, 100.0f, false },
        { "speed", -12.0f,  12.0f, false }
    });

    constexpr MappingTable kFinalizer = makeTable ({
        { "boost",    0.0f,  12.0f, false },
        { "freq",    20.0f, 200.0f, true  },
        { "clip",     0.0f, 100.0f, false },
        { "upward",   0.0f, 100.0f, false },
        { "monoF",   60.0f, 500.0f, true  },
        { "shelfOn",  0.0f,   1.0f, false },
        { "monoOn",   0.0f,   1.0f, false },
        { "clipOn",   0.0f,   1.0f, false }
    });

    // ott: x1/x2 sind Crossover-Frequenzen; die logarithmischen Bereiche
    // reproduzieren die Referenzpunkte (120 Hz -> 0.4714, 2500 Hz -> 0.5067).
    constexpr MappingTable kMultiband = makeTable ({
        { "depth",    0.0f,   100.0f, false },
        { "time",     0.0f,   120.0f, false },
        { "x1",      39.0f,   423.0f, true  },
        { "x2",     500.0f, 12000.0f, true  },
        { "gl",     -12.0f,    12.0f, false },
        { "gm",     -12.0f,    12.0f, false },
        { "gh",     -12.0f,    12.0f, false },
        { "linear",   0.0f,     1.0f, false }
    });

    // dynEq ist ein Phase-2-Modul ohne Referenz-Bridge; die ersten zwoelf
    // globalen Attribute sind automatisierbar (Spec §12).
    constexpr MappingTable kDynamicEq = makeTable ({
        { "outGain",    -24.0f,    24.0f, false },
        { "dryMix",       0.0f,   100.0f, false },
        { "hpActive",     0.0f,     1.0f, false },
        { "hpFreq",      10.0f, 20000.0f, true  },
        { "hpType",       0.0f,     3.0f, false },
        { "lpActive",     0.0f,     1.0f, false },
        { "lpFreq",     100.0f, 40000.0f, true  },
        { "lpType",       0.0f,     3.0f, false },
        { "wideGain",   -12.0f,    12.0f, false },
        { "wideDyn",      0.0f,     2.0f, false },
        { "wideThresh", -60.0f,     0.0f, false },
        { "wideRatio",    1.0f,    20.0f, false }
    });

    const MappingTable& tableFor (FxType type) noexcept
    {
        switch (type)
        {
            case FxType::filters:         return kFilters;
            case FxType::equalizer:       return kEqualizer;
            case FxType::midSideEq:       return kMidSideEq;
            case FxType::distortion:      return kDistortion;
            case FxType::kickShaper:      return kKickShaper;
            case FxType::transientShaper: return kTransientShaper;
            case FxType::convolver:       return kConvolver;
            case FxType::finalizer:       return kFinalizer;
            case FxType::multiband:       return kMultiband;
            case FxType::dynamicEq:       return kDynamicEq;
        }

        return kFilters;
    }
} // namespace

juce::String FxParamBridge::parameterId (int slot, int proxyIndex)
{
    return "fx" + juce::String (slot) + "_p" + juce::String (proxyIndex);
}

const FxProxyMapping* FxParamBridge::mapping (FxType type, int proxyIndex) noexcept
{
    if (proxyIndex < 0 || proxyIndex >= kNumProxies)
        return nullptr;

    if (proxyIndex == kMixIndex || proxyIndex == kOutGainIndex)
        return nullptr;

    const auto& entry = tableFor (type)[(size_t) proxyIndex];

    return entry.attribute != nullptr ? &entry : nullptr;
}

float FxParamBridge::toEngineering (const FxProxyMapping& mapping, float normalised) noexcept
{
    const auto p = juce::jlimit (0.0f, 1.0f, normalised);

    if (! mapping.logarithmic || mapping.minValue <= 0.0f || mapping.maxValue <= mapping.minValue)
        return mapping.minValue + p * (mapping.maxValue - mapping.minValue);

    const auto ratio = std::log (mapping.maxValue / mapping.minValue);
    return mapping.minValue * std::exp (p * ratio);
}

float FxParamBridge::toNormalised (const FxProxyMapping& mapping, float engineering) noexcept
{
    if (mapping.logarithmic && mapping.minValue > 0.0f && mapping.maxValue > mapping.minValue)
    {
        const auto value = juce::jmax (mapping.minValue, engineering);
        return juce::jlimit (0.0f, 1.0f,
                             (float) (std::log (value / mapping.minValue)
                                      / std::log (mapping.maxValue / mapping.minValue)));
    }

    const auto span = mapping.maxValue - mapping.minValue;

    if (! (span > 0.0f))
        return 0.0f;

    return juce::jlimit (0.0f, 1.0f, (engineering - mapping.minValue) / span);
}

float FxParamBridge::defaultNormalised (int proxyIndex) noexcept
{
    if (proxyIndex == kMixIndex)
        return 1.0f;      // MIX 100 %

    if (proxyIndex == kOutGainIndex)
        return 0.5f;      // OUT GAIN 1.0 (x = 2 * p)

    return 0.0f;          // Reserve p0...p11
}

} // namespace bfka
