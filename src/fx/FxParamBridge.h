#pragma once

// B-140 (Audit K2): Bruecke zwischen den Host-Proxy-Parametern fx<S>_p<M> und
// den Modulattributen. Die Zuordnung steht in docs/specs/fx-param-bridge.md:
// p[i] ist das i-te modulspezifische Attribut, p12 ist MIX, p13 ist OUTGAIN/2.
// `shaper` weicht ab: dort liegt `amount` auf p1, nicht auf p4.

#include <juce_core/juce_core.h>

#include "fx/FxModule.h"

namespace bfka
{

/** Ein belegter Proxy-Eintrag: Modulattribut und sein Anzeige-Bereich. */
struct FxProxyMapping
{
    const char* attribute = nullptr; ///< XML-Kennung, z. B. "drive"
    float minValue = 0.0f;           ///< Anzeige-Einheit bei p = 0
    float maxValue = 1.0f;           ///< Anzeige-Einheit bei p = 1
    bool  logarithmic = false;       ///< Frequenzen mit log. Skala
};

/**
 * Feste, typabhaengige Zuordnung der 14 Proxy-Parameter eines Kettenplatzes.
 *
 * Die Tabelle folgt der gemessenen Referenz (`docs/specs/fx-param-bridge.md`
 * Abschnitt 8/9). Bereiche ohne belastbare Messung verwenden den Bereich des
 * Moduldeskriptors; sie sind in der Spec als offen markiert.
 */
class FxParamBridge final
{
public:
    /** Anzahl der Proxy-Parameter je Kettenplatz (`fx<S>_p0` ... `fx<S>_p13`). */
    static constexpr int kNumProxies = 14;

    /** p12 ist immer MIX (0...1). */
    static constexpr int kMixIndex = 12;

    /** p13 ist immer OUTGAIN/2 (0...2). */
    static constexpr int kOutGainIndex = 13;

    /** Kennung des Host-Parameters, z. B. "fx2_p1". */
    static juce::String parameterId (int slot, int proxyIndex);

    /**
     * Zuordnung eines Proxy-Index fuer einen Modultyp.
     * `nullptr` fuer MIX/OUTGAIN sowie unbenutzte Reserve-Plaetze.
     */
    static const FxProxyMapping* mapping (FxType type, int proxyIndex) noexcept;

    /** Normalisiert (0...1) -> Anzeige-Einheiten. */
    static float toEngineering (const FxProxyMapping& mapping, float normalised) noexcept;

    /** Anzeige-Einheiten -> normalisiert (0...1). */
    static float toNormalised (const FxProxyMapping& mapping, float engineering) noexcept;

    /**
     * Werkwert eines Proxys nach dem Referenz-Leer-Muster:
     * p0...p11 = 0, p12 = 1 (MIX), p13 = 0.5 (OUTGAIN 1.0).
     */
    static float defaultNormalised (int proxyIndex) noexcept;
};

} // namespace bfka
