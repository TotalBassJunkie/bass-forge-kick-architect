#include "ui/KickPage.h"

#include <algorithm>
#include <cmath>
#include <functional>

#include "core/ExportNaming.h"
#include "core/ParameterRegistry.h"
#include "library/SampleLibrary.h"
#include "plugin/PluginProcessor.h"
#include "ui/UiPainting.h"
#include "ui/UiTheme.h"

namespace bfka
{

namespace
{
    constexpr int kTransportHeight = 40;
    constexpr int kStatusHeight    = 18;
    constexpr int kPageGap         = 10;
    constexpr int kColumns         = 6;
    constexpr int kCardGap         = 8;
    constexpr int kPad             = 14;
    constexpr int kVisualizerMin   = 140;

    /** Nach dieser Zeit verschwindet eine Statusmeldung wieder (ms). */
    constexpr double kStatusTimeoutMs = 6000.0;

    /** dB -> linear (wie im Assembler). */
    float dbToLinear (float db)
    {
        return db <= -100.0f ? 0.0f : std::pow (10.0f, db * 0.05f);
    }

    float paramValue (PluginProcessor& proc, const juce::String& id)
    {
        if (auto* value = proc.parameters().getRawParameterValue (id))
            return value->load();

        return 0.0f;
    }

    /** Normalisierter Parameter als Anzeigewert (0, wenn unbekannt). */
    float paramEngineering (PluginProcessor& proc, const juce::String& id, float fallback)
    {
        const auto* desc = ParameterRegistry::get().find (id);

        if (desc == nullptr)
            return fallback;

        return desc->toEngineering (paramValue (proc, id));
    }

    /** Setzt den Wert ohne Benachrichtigung; zeichnet den Balken nur, wenn sich der Wert aendert. */
    void setBarValue (ValueBar& bar, double value)
    {
        const auto before = bar.getValue();
        bar.setValue (value, juce::dontSendNotification);

        if (bar.getValue() != before)
            bar.repaint();
    }

    /** Timer mit Callback: haelt die Ablaufanzeige fluessig, ohne die Seite neu zu lesen. */
    class LambdaTimer final : public juce::Timer
    {
    public:
        std::function<void()> callback;

        void timerCallback() override
        {
            if (callback)
                callback();
        }
    };
} // namespace

// ---------------------------------------------------------------------------
// ValueBar
// ---------------------------------------------------------------------------
ValueBar::ValueBar()
{
    setSliderStyle (juce::Slider::LinearBar);
    setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
}

void ValueBar::setCaption (const juce::String& captionTextIn)
{
    captionText = captionTextIn;
    repaint();
}

void ValueBar::paint (juce::Graphics& g)
{
    auto area = getLocalBounds();

    if (area.isEmpty())
        return;

    // Beschriftung oben
    g.setFont (ui::theme::microFont());
    g.setColour (ui::theme::inkFaint);
    g.drawText (captionText, area.removeFromTop (11), juce::Justification::centredLeft, false);

    auto valueRow = area.removeFromBottom (juce::jmax (12, area.getHeight()));

    // Fortschrittsbalken am unteren Rand
    const auto range = getRange();
    const auto span  = juce::jmax (1.0e-9, range.getLength());
    const auto norm  = (float) juce::jlimit (0.0, 1.0, (getValue() - range.getStart()) / span);

    auto track = juce::Rectangle<float> ((float) valueRow.getX(),
                                         (float) valueRow.getY() + 1.0f,
                                         (float) valueRow.getWidth(), 2.0f);

    g.setColour (ui::theme::hairline);
    g.fillRect (track);

    g.setColour (isMouseButtonDown() ? ui::theme::accentText : ui::theme::accent);
    g.fillRect (track.withWidth (track.getWidth() * norm));

    // Wert rechtsbuendig, im Display-Schnitt
    g.setFont (ui::theme::numberFont (15.0f));
    g.setColour (ui::theme::ink);
    g.drawText (getTextFromValue (getValue ()),
                valueRow.withTrimmedBottom (5), juce::Justification::centredLeft, false);
}

// ---------------------------------------------------------------------------
// KickVisualizer
// ---------------------------------------------------------------------------
KickVisualizer::KickVisualizer (PluginProcessor& processor)
    : proc (processor)
{
    setSize (900, 260);
    refresh();
}

void KickVisualizer::requestRepaint()
{
    ++repaintRequests;
    repaint();
}

void KickVisualizer::refresh()
{
    refreshImpl (true);
}

void KickVisualizer::refreshIfChanged()
{
    refreshImpl (false);
}

void KickVisualizer::refreshImpl (bool force)
{
    ++refreshCounter;

    auto changed = force;

    // Version zuerst lesen: aendert sich der Zustand zwischen Lesen und Capture,
    // ist der Snapshot neuer als die Version und der naechste Tick liest einmal zu viel.
    const auto version = proc.getStateVersion();

    if (! haveSnapshot || version != snapshotVersion)
    {
        snapshot        = proc.captureState();
        snapshotVersion = version;
        haveSnapshot    = true;
        changed         = true;
    }

    const auto newKickLength = juce::jmax (0.05, proc.getKickLengthSeconds());
    const auto newBeatLength = juce::jmax (0.02, proc.getBeatLengthSeconds());

    if (newKickLength != kickLength || newBeatLength != beatLength)
        changed = true;

    kickLength = newKickLength;
    beatLength = newBeatLength;

    // Die Nadel bewegt sich, solange sie laeuft; ihr Ende zeichnet einmal nach.
    const auto animating = isAnimating();

    if (animating || animating != wasAnimating)
        changed = true;

    wasAnimating = animating;

    if (changed)
        requestRepaint();
}

void KickVisualizer::refresh (const KickState& knownState, std::uint32_t knownVersion)
{
    ++refreshCounter;

    snapshot        = knownState;
    snapshotVersion = knownVersion;
    haveSnapshot    = true;

    kickLength   = juce::jmax (0.05, proc.getKickLengthSeconds());
    beatLength   = juce::jmax (0.02, proc.getBeatLengthSeconds());
    wasAnimating = isAnimating();

    requestRepaint();
}

void KickVisualizer::setViewMode (ViewMode newMode)
{
    if (mode == newMode)
        return;

    mode = newMode;
    requestRepaint();
}

void KickVisualizer::flashFromNow()
{
    flashStartMs = juce::Time::getMillisecondCounterHiRes();
    wasAnimating = true;
    requestRepaint();
}

float KickVisualizer::playheadPosition() const
{
    if (flashStartMs <= 0.0)
        return -1.0f;

    const auto elapsed = (juce::Time::getMillisecondCounterHiRes() - flashStartMs) * 0.001;

    if (elapsed < 0.0 || elapsed > kickLength)
        return -1.0f;

    return (float) (elapsed / kickLength);
}

bool KickVisualizer::isAnimating() const
{
    return playheadPosition() >= 0.0f;
}

void KickVisualizer::buildSumCurve ()
{
    sumCurve.fill (0.0f);

    constexpr auto kBuckets = kSumBuckets;

    if (! (kickLength > 0.0))
        return;

    // Solo-Logik wie im Renderer: ein belegter Solo-Slot schaltet die anderen ab.
    auto anySolo = false;

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
    {
        const auto prefix = "l" + juce::String (slot) + "_";

        if (proc.getSlotEnvelope (slot).valid && paramValue (proc, prefix + "solo") >= 0.5f)
        {
            anySolo = true;
            break;
        }
    }

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
    {
        const auto& envelope = proc.getSlotEnvelope (slot);

        if (! envelope.valid || ! (envelope.lengthSeconds > 0.0))
            continue;

        const auto prefix = "l" + juce::String (slot) + "_";

        if (paramValue (proc, prefix + "mute") >= 0.5f)
            continue;

        if (anySolo && paramValue (proc, prefix + "solo") < 0.5f)
            continue;

        const auto gain = dbToLinear (paramEngineering (proc, prefix + "vol", 0.0f));
        const auto positionSeconds = (paramEngineering (proc, prefix + "pos", 50.0f) - 50.0f) * 0.01f;

        const auto trimStart = paramEngineering (proc, prefix + "trimstart", 0.0f) * 0.01f
                               * (float) envelope.lengthSeconds;

        auto trimEnd = paramEngineering (proc, prefix + "trimend", 100.0f) * 0.01f
                       * (float) envelope.lengthSeconds;

        if (! (trimEnd > trimStart))
            trimEnd = (float) envelope.lengthSeconds;

        const auto window = juce::jmax (1.0e-4f, trimEnd - trimStart);
        const auto fadeIn  = paramEngineering (proc, prefix + "fadein", 0.0f) * 0.01f * window;
        const auto fadeOut = paramEngineering (proc, prefix + "fadeout", 0.0f) * 0.01f * window;

        for (int b = 0; b < (int) KickAssembler::SampleEnvelope::kBuckets; ++b)
        {
            const auto sampleTime = (float) (b + 0.5) / (float) KickAssembler::SampleEnvelope::kBuckets
                                    * (float) envelope.lengthSeconds;

            if (sampleTime < trimStart || sampleTime > trimEnd)
                continue;

            const auto local = sampleTime - trimStart;

            auto value = juce::jmax (std::abs (envelope.minimum[(size_t) b]),
                                     std::abs (envelope.maximum[(size_t) b]));

            if (fadeIn > 0.0f && local < fadeIn)
                value *= local / fadeIn;

            if (fadeOut > 0.0f && local > window - fadeOut)
                value *= juce::jmax (0.0f, (window - local) / fadeOut);

            const auto kickTime = positionSeconds + local;

            if (kickTime < 0.0f || (double) kickTime > kickLength)
                continue;

            const auto index = (size_t) juce::jlimit (
                0, kBuckets - 1, (int) ((double) kickTime / kickLength * (double) kBuckets));

            sumCurve[index] += value * gain;
        }
    }
}

void KickVisualizer::paintHeader (juce::Graphics& g, juce::Rectangle<int> area) const
{
    auto left = area;

    // Sicht-Chip links
    const auto chipText = mode == ViewMode::parts ? juce::String ("PARTS + SUM")
                                                  : juce::String ("SUM");
    const auto chipFont = ui::theme::trackedFont (8.5f, 0.14f);
    const auto chipWidth = juce::GlyphArrangement::getStringWidth (chipFont, chipText) + 18.0f;

    ui::paint::drawChip (g, juce::Rectangle<float> (chipWidth, 16.0f)
                            .withCentre ({ left.getX() + chipWidth * 0.5f,
                                           (float) left.getCentreY() }),
                     chipText, false, ui::theme::accent);

    // Rechts: Laenge und Tempo
    g.setFont (ui::theme::microFont());
    g.setColour (ui::theme::inkFaint);
    g.drawText (juce::String (kickLength * 1000.0, 0) + " MS     "
                    + juce::String (60.0 / beatLength, 1) + " BPM",
                area, juce::Justification::centredRight, false);
}

void KickVisualizer::paintGrid (juce::Graphics& g, juce::Rectangle<int> area) const
{
    // Sechzehntel-Raster; jeder Beat kraeftiger.
    const auto sixteenth = juce::jmax (0.01, beatLength * 0.25);
    const auto count     = (int) std::ceil (kickLength / sixteenth);

    for (int i = 0; i <= count; ++i)
    {
        const auto seconds = (double) i * sixteenth;

        if (seconds > kickLength)
            break;

        const auto x = (float) area.getX()
                       + (float) (seconds / kickLength) * (float) area.getWidth();

        const auto isBeat  = (i % 4) == 0;
        const auto isHalf  = (i % 2) == 0;

        g.setColour (isBeat ? ui::theme::hairline.brighter (0.55f)
                            : (isHalf ? ui::theme::hairline
                                      : ui::theme::hairline.withAlpha (0.45f)));
        g.drawVerticalLine ((int) x, (float) area.getY(), (float) area.getBottom());
    }

    // Horizontale Mittellinie
    g.setColour (ui::theme::hairline.withAlpha (0.8f));
    g.fillRect (juce::Rectangle<float> ((float) area.getX(), (float) area.getCentreY(),
                                        (float) area.getWidth(), 1.0f));
}

void KickVisualizer::paintEmpty (juce::Graphics& g, juce::Rectangle<int> area) const
{
    // Marken-Wasserzeichen: das Logo erklaert den leeren Zustand, ohne zu schreien.
    const auto blockWidth = 300;
    auto block = juce::Rectangle<int> (blockWidth, area.getHeight())
                     .withCentre (area.getCentre());

    auto logo = juce::Rectangle<float> (40.0f, 40.0f)
                    .withCentre ({ (float) block.getX() + 20.0f, (float) block.getCentreY() });

    g.setOpacity (0.16f);
    ui::paint::drawLogo (g, logo, ui::paint::LogoKind::accent);
    g.setOpacity (1.0f);

    auto text = block.withTrimmedLeft (48);

    g.setFont (ui::theme::strongAt (12.5f));
    g.setColour (ui::theme::inkDim);
    g.drawText ("Noch kein Kick gebaut", text.removeFromTop (18),
                juce::Justification::centredLeft, false);

    g.setFont (ui::theme::bodyAt (11.0f));
    g.setColour (ui::theme::inkFaint);
    g.drawText ("DEMO KICK laden oder in einer Karte ein Sample oeffnen.", text.removeFromTop (16),
                juce::Justification::centredLeft, false);
}

void KickVisualizer::paintParts (juce::Graphics& g, juce::Rectangle<int> area,
                                 juce::Rectangle<int> gutter) const
{
    // Nur belegte Slots bekommen eine Zeile.
    std::vector<int> filled;

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
        if (proc.getSlotEnvelope (slot).valid)
            filled.push_back (slot);

    if (filled.empty())
        return;

    const auto count      = (int) filled.size();
    const auto laneHeight = juce::jmax (8, area.getHeight() / count);

    // Die Amplitude wird pro Lane gedeckelt. Ohne Deckel beruehren sich die
    // Huellen benachbarter Parts und die Anzeige wird zu Rauschen.
    const auto halfH   = juce::jlimit (3.0f, 20.0f, (float) laneHeight * 0.40f);
    const auto width   = juce::jmax (1, area.getWidth());
    const auto buckets = (int) KickAssembler::SampleEnvelope::kBuckets;

    for (int i = 0; i < count; ++i)
    {
        const auto slot = filled[(size_t) i];

        const auto lane = juce::Rectangle<int> (area.getX(), area.getY() + i * laneHeight,
                                                width, laneHeight);

        const auto& envelope = proc.getSlotEnvelope (slot);

        if (! envelope.valid || ! (envelope.lengthSeconds > 0.0))
            continue;

        const auto prefix = "l" + juce::String (slot) + "_";
        const auto length = envelope.lengthSeconds;

        // Wie im Renderer: Position verschiebt den Part auf der Kick-Zeitachse,
        // Trims schneiden das Sample.
        const auto positionSeconds = (paramEngineering (proc, prefix + "pos", 50.0f) - 50.0f) * 0.01f;
        const auto trimStart = paramEngineering (proc, prefix + "trimstart", 0.0f) * 0.01f * (float) length;

        auto trimEnd = paramEngineering (proc, prefix + "trimend", 100.0f) * 0.01f * (float) length;

        if (! (trimEnd > trimStart))
            trimEnd = (float) length;

        const auto colour = ui::paint::roleColour (snapshot.getRole (slot));
        const auto midY   = (float) lane.getCentreY();
        const auto peak   = juce::jmax (0.0001f, (float) envelope.peak);

        // Grundlinie der Lane: ordnet die Huellen ohne zusaetzliche Farbe.
        g.setColour (ui::theme::hairline.withAlpha (0.55f));
        g.fillRect (juce::Rectangle<float> ((float) lane.getX(), midY, (float) width, 1.0f));

        // Eine geschlossene Silhouette je Lane: oben die Maxima nach rechts,
        // unten die Minima zurueck. Senkrechte Einzelbalken je Bucket ergaben
        // Treppen; als Flaeche liest die Huelle wie eine Wellenform.
        juce::Path silhouette;
        auto started = false;
        juce::Array<juce::Point<float>> topPoints, bottomPoints;

        for (int px = 0; px < width; ++px)
        {
            const auto norm     = width > 1 ? (float) px / (float) (width - 1) : 0.0f;
            const auto kickTime = (float) ((double) norm * kickLength);
            const auto local    = kickTime - positionSeconds;

            if (local < 0.0f)
                continue;

            // Ueber das Fenster mitteln, damit die Huelle nicht zittert.
            float maxValue = 0.0f;
            float minValue = 0.0f;
            auto  found = false;

            for (int step = 0; step < 2; ++step)
            {
                const auto sampleTime = trimStart + local
                                        + (float) step * (float) length / (float) buckets * 0.5f;

                if (sampleTime < trimStart || sampleTime > trimEnd || sampleTime > length)
                    continue;

                const auto b = (int) ((double) sampleTime / (double) length * (double) buckets);

                if (b < 0 || b >= buckets)
                    continue;

                maxValue = juce::jmax (maxValue, envelope.maximum[(size_t) b] / peak);
                minValue = juce::jmin (minValue, envelope.minimum[(size_t) b] / peak);
                found = true;
            }

            if (! found)
                continue;

            const auto x = (float) (lane.getX() + px);
            const auto yTop = midY - juce::jlimit (-1.0f, 1.0f, maxValue) * halfH;
            const auto yBot = midY - juce::jlimit (-1.0f, 1.0f, minValue) * halfH;

            if (! started)
            {
                silhouette.startNewSubPath (x, yTop);
                started = true;
            }
            else
            {
                silhouette.lineTo (x, yTop);
            }

            topPoints.add ({ x, yTop });
            bottomPoints.add ({ x, yBot });
        }

        if (started && ! topPoints.isEmpty())
        {
            // Rueckweg ueber die Minima schliesst die Flaeche.
            for (int back = bottomPoints.size() - 1; back >= 0; --back)
                silhouette.lineTo (bottomPoints.getReference (back));

            silhouette.closeSubPath();

            g.setColour (colour.withAlpha (0.30f));
            g.fillPath (silhouette);

            g.setColour (colour.withAlpha (0.92f));
            g.strokePath (silhouette, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved,
                                                             juce::PathStrokeType::rounded));
        }

        // Slot-Nummer im linken Rand: schnelle Zuordnung zur Karte darunter.
        if (i < 12 && ! gutter.isEmpty())
        {
            const auto badge = juce::Rectangle<int> (gutter.getX(), lane.getY(),
                                                     gutter.getWidth(), laneHeight);

            g.setFont (ui::theme::trackedFont (7.5f, 0.08f));
            g.setColour (colour.withAlpha (0.9f));
            g.drawText (juce::String (slot + 1), badge,
                        juce::Justification::centredRight, false);
        }
    }
}

void KickVisualizer::paintSumBand (juce::Graphics& g, juce::Rectangle<int> area,
                                   juce::Rectangle<int> gutter)
{
    buildSumCurve ();

    auto peak = 0.0f;

    for (const auto value : sumCurve)
        peak = juce::jmax (peak, value);

    if (peak <= 0.0f || area.isEmpty())
        return;

    const auto midY  = (float) area.getCentreY();
    const auto halfH = juce::jmax (3.0f, (float) area.getHeight() * 0.44f);
    const auto width = (float) area.getWidth() / (float) kSumBuckets;

    // Gefuellte Flaeche plus deutliche Oberkante: die Summe soll als Kurve
    // lesen, die Parts darunter als Linien.
    juce::Path curve;
    juce::Path silhouette;

    silhouette.startNewSubPath ((float) area.getX(), midY);

    for (int i = 0; i < kSumBuckets; ++i)
    {
        const auto value = juce::jlimit (0.0f, 1.0f, sumCurve[(size_t) i] / peak);
        const auto x = (float) area.getX() + (float) i * width;
        const auto y = midY - value * halfH;

        if (i == 0)
            curve.startNewSubPath (x, y);
        else
            curve.lineTo (x, y);

        silhouette.lineTo (x, y);
    }

    silhouette.lineTo ((float) area.getRight(), midY);
    silhouette.closeSubPath();

    g.setColour (ui::theme::accent.withAlpha (0.16f));
    g.fillPath (silhouette);

    g.setColour (ui::theme::accentText.withAlpha (0.85f));
    g.strokePath (curve, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded));

    g.setColour (ui::theme::accent.withAlpha (0.30f));
    g.fillRect (juce::Rectangle<float> ((float) area.getX(), midY, (float) area.getWidth(), 1.0f));

    // Label im Rand
    if (! gutter.isEmpty())
    {
        g.setFont (ui::theme::trackedFont (7.0f, 0.14f));
        g.setColour (ui::theme::accentText.withAlpha (0.75f));
        g.drawText ("SUM", gutter, juce::Justification::centredRight, false);
    }
}

void KickVisualizer::paintSumLine (juce::Graphics& g, juce::Rectangle<int> area, float alpha,
                                  float thickness)
{
    buildSumCurve ();

    auto peak = 0.0f;

    for (const auto value : sumCurve)
        peak = juce::jmax (peak, value);

    if (peak <= 0.0f)
        return;

    const auto midY  = (float) area.getCentreY();
    const auto halfH = (float) area.getHeight() * 0.46f;
    const auto width = (float) area.getWidth() / (float) kSumBuckets;

    juce::Path curve;

    for (int i = 0; i < kSumBuckets; ++i)
    {
        const auto value = juce::jlimit (0.0f, 1.0f, sumCurve[(size_t) i] / peak);
        const auto x = (float) area.getX() + (float) i * width;
        const auto y = midY - value * halfH;

        if (i == 0)
            curve.startNewSubPath (x, y);
        else
            curve.lineTo (x, y);
    }

    g.setColour (ui::theme::accent.withAlpha (alpha));
    g.strokePath (curve, juce::PathStrokeType (thickness, juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded));
}

void KickVisualizer::paintSum (juce::Graphics& g, juce::Rectangle<int> area)
{
    buildSumCurve ();

    auto peak = 0.0f;

    for (const auto value : sumCurve)
        peak = juce::jmax (peak, value);

    if (peak <= 0.0f)
        return;

    const auto midY  = (float) area.getCentreY();
    const auto halfH = (float) area.getHeight() * 0.46f;
    const auto width = (float) area.getWidth() / (float) kSumBuckets;

    for (int i = 0; i < kSumBuckets; ++i)
    {
        const auto value = juce::jlimit (0.0f, 1.0f, sumCurve[(size_t) i] / peak);
        const auto x = (float) area.getX() + (float) i * width;
        const auto h = juce::jmax (1.0f, value * halfH);

        g.setColour (ui::theme::accent.withAlpha (0.80f));
        g.fillRect (juce::Rectangle<float> (x, midY - h, juce::jmax (1.0f, width), h * 2.0f));
    }
}

void KickVisualizer::paintScale (juce::Graphics& g, juce::Rectangle<int> area) const
{
    g.setFont (ui::theme::trackedFont (7.0f, 0.10f));
    g.setColour (ui::theme::inkFaint.withAlpha (0.8f));

    static const char* const labels[] { "0", "-6", "-12", "-24" };

    for (int i = 0; i < 4; ++i)
    {
        const auto y = (float) area.getY() + (float) area.getHeight() * (float) i / 3.0f;
        const auto row = juce::Rectangle<float> ((float) area.getX(), y - 4.0f,
                                                 (float) area.getWidth(), 8.0f);

        g.drawText (labels[i], row.toNearestInt(), juce::Justification::centredRight, false);

        g.setColour (ui::theme::hairline.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> ((float) area.getX(), y, (float) area.getWidth(), 1.0f));
        g.setColour (ui::theme::inkFaint.withAlpha (0.8f));
    }
}

void KickVisualizer::paintPlayhead (juce::Graphics& g, juce::Rectangle<int> area) const
{
    const auto position = playheadPosition();

    if (position < 0.0f)
        return;

    const auto x = (float) area.getX() + position * (float) area.getWidth();

    // Weicher Streifen hinter der Nadel, dann die Nadel selbst.
    g.setGradientFill (juce::ColourGradient (ui::theme::accent.withAlpha (0.16f), x - 26.0f, 0.0f,
                                             juce::Colours::transparentBlack, x, 0.0f, false));
    g.fillRect (juce::Rectangle<float> (x - 26.0f, (float) area.getY(), 26.0f,
                                        (float) area.getHeight()));

    g.setColour (ui::theme::accentText.withAlpha (0.9f));
    g.fillRect (juce::Rectangle<float> (x, (float) area.getY(), 1.5f, (float) area.getHeight()));
}

void KickVisualizer::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    ui::theme::paintPanel (g, bounds, ui::theme::surface);

    auto area = getLocalBounds().reduced (10, 8);

    paintHeader (g, area.removeFromTop (18));
    area.removeFromTop (4);

    // Zeitraster unten, Pegelskala rechts.
    auto ruler = area.removeFromBottom (14);
    auto scale = area.removeFromRight (26);
    area.removeFromRight (4);

    auto plot = area;

    ui::theme::paintWell (g, plot.toFloat());

    // Linker Rand fuer die Lane-Beschriftung, damit die Huellen nicht unter
    // Text und Badges laufen.
    auto gutter = plot.removeFromLeft (18);
    plot.removeFromLeft (2);

    paintGrid (g, plot);
    paintScale (g, scale);

    // Inhalt
    const auto hasContent = std::any_of (sumCurve.begin(), sumCurve.end(),
                                         [] (float v) { return v > 0.0f; })
                            || proc.getNumFilledSlots() > 0;

    if (! hasContent)
    {
        paintEmpty (g, plot);
    }
    else if (mode == ViewMode::parts)
    {
        // Oben die Summe als Kurve, darunter eine Lane je Part. Das trennt
        // "was klingt insgesamt" von "wer traegt was bei" - vorher lagen beide
        // uebereinander und die Anzeige las sich als Rauschen.
        const auto bandHeight = juce::jlimit (34, 96, (int) ((float) plot.getHeight() * 0.30f));

        auto bandRect   = plot.withHeight (bandHeight);
        auto bandGutter = gutter.withHeight (bandHeight);

        paintSumBand (g, bandRect, bandGutter);

        ui::theme::drawRuleH (g, (float) plot.getX(), (float) plot.getRight(),
                              (float) bandRect.getBottom() + 3.0f,
                              ui::theme::hairline.withAlpha (0.7f));

        auto lanes      = plot.withTrimmedTop (bandHeight + 8);
        auto laneGutter = gutter.withTrimmedTop (bandHeight + 8);

        paintParts (g, lanes, laneGutter);
    }
    else
    {
        paintSum (g, plot);
    }

    paintPlayhead (g, plot);

    // Ruler: Start, Beat-Marken, Ende.
    g.setFont (ui::theme::trackedFont (7.0f, 0.10f));
    g.setColour (ui::theme::inkFaint);

    auto rulerInner = ruler;
    g.drawText ("0", rulerInner.removeFromLeft (12), juce::Justification::centredLeft, false);
    g.drawText (juce::String (kickLength * 1000.0, 0) + " MS", rulerInner,
                juce::Justification::centredRight, false);

    const auto sixteenth = juce::jmax (0.01, beatLength * 0.25);
    const auto count     = (int) std::ceil (kickLength / sixteenth);

    for (int i = 1; i <= count; ++i)
    {
        const auto seconds = (double) i * sixteenth;

        if (seconds >= kickLength)
            break;

        // Nur ganze Beats beschriften, sonst wird die Zeile unlesbar.
        if ((i % 4) != 0)
            continue;

        const auto x = (float) ruler.getX()
                       + (float) (seconds / kickLength) * (float) ruler.getWidth();
        const auto label = juce::String (i / 4) + "/4";

        g.drawText (label, juce::Rectangle<float> (x - 14.0f, (float) ruler.getY(), 28.0f,
                                                   (float) ruler.getHeight())
                               .toNearestInt(),
                    juce::Justification::centred, false);
    }
}

// ---------------------------------------------------------------------------
// KickPage
// ---------------------------------------------------------------------------
KickPage::KickPage (PluginProcessor& processor)
    : proc (processor)
{
    setSize (1150, 680);

    // --- Transport --------------------------------------------------------
    playButton.setActiveColour (ui::theme::accent);
    playButton.setTooltip ("Kick einmal ausloesen");
    playButton.onClick = [this] { triggerKick(); };
    addAndMakeVisible (playButton);

    loopButton.setTooltip ("Kick alle 1,5 s wiederholen");
    loopButton.onClick = [this] { toggleLoop(); };
    addAndMakeVisible (loopButton);

    demoButton.setTooltip ("Punch, Rumble und Click aus der Library laden");
    demoButton.onClick = [this]
    {
        proc.beginStateEdit ("Demo-Kick laden");
        const auto ok = proc.startDemoKick();
        proc.endStateEdit();
        syncFromProcessor();
        setStatus (proc.getLastLoadReport(), ! ok);
        pulseVisualizer();
    };
    addAndMakeVisible (demoButton);

    dragButton.setTooltip ("Kick offline rendern und als WAV in Exports ablegen");
    dragButton.onClick = [this]
    {
        juce::String path, error;

        if (exportKick (path, error))
            setStatus ("Export: " + path);
        else
            setStatus ("Export fehlgeschlagen: " + error, true);
    };
    addAndMakeVisible (dragButton);

    viewButton.setTooltip ("Zwischen Parts- und Summen-Ansicht umschalten");
    viewButton.onClick = [this]
    {
        const auto next = vis->viewMode() == KickVisualizer::ViewMode::parts
                              ? KickVisualizer::ViewMode::sum
                              : KickVisualizer::ViewMode::parts;

        vis->setViewMode (next);
        viewButton.setLabel (next == KickVisualizer::ViewMode::parts ? "PARTS" : "SUM");
    };
    addAndMakeVisible (viewButton);

    // --- KEY-Chip (B-122) -------------------------------------------------
    keyHolder = std::make_unique<KeyStateHolder>();
    keyChip   = std::make_unique<KeyChip> (*keyHolder);

    // M20: Der Chip ist an die Engine angebunden (KEY TRACK, N2). Der Holder ist
    // nur die Anzeige-Spiegelung des Kick-Zustands; `syncFromProcessor()` fuellt
    // ihn aus dem ohnehin gelesenen Zustand (kein zweites `captureState()`).
    keyChip->onModeChanged = [this] (KeyChipMode mode)
    {
        // Beim Wechsel auf FIX ohne gewaehlten Grundton: erkannten Grundton uebernehmen.
        if (mode == KeyChipMode::fixed && keyHolder->fixedRoot() < 0 && keyHolder->detectedRoot() >= 0)
            proc.setKeyFixedRoot (keyHolder->detectedRoot());

        proc.setKeyMode (mode);
        refreshKeyChip (proc.getKeyState());
    };
    keyChip->onRootChosen = [this] (int rootNote)
    {
        proc.setKeyFixedRoot (rootNote);
        proc.setKeyMode (KeyChipMode::fixed);
        refreshKeyChip (proc.getKeyState());
    };
    keyChip->setTooltip ("KEY TRACK: Klick wechselt AUTO (erkannter Grundton der KEY-Slots), "
                         "FIX (fester Grundton) und X (aus). Rechtsklick waehlt den festen Grundton C..B.");
    addAndMakeVisible (*keyChip);

    // --- Style-Sidebar (B-82) ---------------------------------------------
    sidebar = std::make_unique<StyleSidebar>();
    sidebar->onStyleSelected = [this] (const juce::String& styleId)
    {
        setStatus (styleId.isEmpty() ? juce::String ("FREE BUILD")
                                     : ("Style: " + styleId));
    };
    sidebar->onRandomizeRequested = [this]
    {
        // Der UI-Teil von B-82 ist gebaut, die Roll-Regeln sind aber noch nicht
        // an die Library gebunden (siehe HANDOFF.md, offene Punkte). Der Knopf
        // loest deshalb nur den Kick aus und zaehlt mit.
        ++rollCounter;
        sidebar->setRollCount (rollCounter);
        triggerKick();
        setStatus ("ROLL: Style-Regeln noch nicht an die Library gebunden");
    };
    sidebar->onChaosToggled = [this] (ChaosFlags)
    {
        setStatus ("CHAOS: Bereiche vorgemerkt (Engine folgt)");
    };
    addAndMakeVisible (*sidebar);

    // --- BPM und MASTER ---------------------------------------------------
    bpmBar.setCaption ("BPM");
    bpmBar.setRange (20.0, 960.0, 1.0);
    bpmBar.textFromValueFunction = [] (double v) { return juce::String (v, 0); };
    bpmBar.setDoubleClickReturnValue (true, 150.0);
    bpmBar.setValue (proc.getBpm(), juce::dontSendNotification);
    bpmBar.onValueChange = [this]
    {
        // M18: das Tempo sofort setzen, den Visualiser erst im naechsten Tick lesen.
        proc.setBpm (bpmBar.getValue());
        visualizerDirty = true;
        requestAreaRepaint (transportArea);
    };
    addAndMakeVisible (bpmBar);

    masterBar.setCaption ("MASTER");
    masterBar.setRange (0.0, 1.0, 0.0);
    masterBar.textFromValueFunction = [] (double v)
    {
        return juce::String (juce::Decibels::gainToDecibels (v), 1);
    };
    masterBar.setDoubleClickReturnValue (true, 0.83);
    masterBar.setValue (paramValue (proc, "master_vol"), juce::dontSendNotification);
    masterBar.onValueChange = [this]
    {
        if (auto* parameter = proc.parameters().getParameter ("master_vol"))
            parameter->setValueNotifyingHost ((float) juce::jlimit (0.0, 1.0, masterBar.getValue()));
    };
    addAndMakeVisible (masterBar);

    // --- Visualiser -------------------------------------------------------
    vis = std::make_unique<KickVisualizer> (proc);
    addAndMakeVisible (*vis);

    // --- Slot-Karten ------------------------------------------------------
    addAndMakeVisible (viewport);
    viewport.setViewedComponent (&cardHolder, false);
    viewport.setScrollBarsShown (true, false);

    playheadTimer = std::make_unique<LambdaTimer>();
    static_cast<LambdaTimer*> (playheadTimer.get())->callback = [this]
    {
        if (vis == nullptr)
            return;

        if (vis->isAnimating())
        {
            vis->requestRepaint();
        }
        else
        {
            playheadTimer->stopTimer();
            vis->requestRepaint();
        }
    };

    buildCards();

    startTimerHz (refreshRateHz);
    syncFromProcessor();

    // `setSize()` oben lief, bevor es die Kinder gab - ohne diesen Aufruf bleibt
    // die Seite bis zum ersten Groessenaender unausgelegt (Tests, die die
    // Seite direkt rendern, saehen eine leere Flaeche).
    resized();
}

KickPage::~KickPage()
{
    // H14: offenen Dialog schliessen, solange die Seite noch vollstaendig lebt.
    chooser.reset();

    if (playheadTimer != nullptr)
        playheadTimer->stopTimer();
}

bool KickPage::exportKick (juce::String& writtenPath, juce::String& error)
{
    const auto directory = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                               .getChildFile ("BassForge")
                               .getChildFile ("KickArchitect")
                               .getChildFile ("Exports");

    const auto state = proc.captureState();
    const auto base  = ExportNaming::defaultBaseName (state.getPresetName(), "kick");
    const auto file  = ExportNaming::uniqueFile (directory, base, "wav");

    if (! proc.exportKickToFile (file, error))
        return false;

    writtenPath = file.getFullPathName();
    return true;
}

void KickPage::pulseVisualizer()
{
    if (vis == nullptr)
        return;

    vis->flashFromNow();

    if (playheadTimer != nullptr)
        playheadTimer->startTimerHz (60);
}

void KickPage::triggerKick()
{
    proc.triggerKick();
    pulseVisualizer();
}

void KickPage::buildCards()
{
    cards.clear();

    for (int slot = 0; slot < KickState::kNumSlots; ++slot)
    {
        // Der Listener ist eine private Basis; die Umwandlung ist hier erlaubt,
        // in der Vorlagen-Instanziierung von make_unique aber nicht.
        auto card = std::make_unique<SlotCard> (proc, slot,
                                                static_cast<SlotCard::Listener&> (*this));
        cardHolder.addAndMakeVisible (*card);
        cards.push_back (std::move (card));
    }
}

SlotCard* KickPage::getSlotCard (int slot) const
{
    if (! juce::isPositiveAndBelow (slot, (int) cards.size()))
        return nullptr;

    return cards[(size_t) slot].get();
}

void KickPage::setStatus (const juce::String& text, bool isError)
{
    statusText    = text;
    statusIsError = isError;
    statusSetMs   = juce::Time::getMillisecondCounterHiRes ();
    requestAreaRepaint (statusArea);
}

void KickPage::setLoopEnabled (bool shouldLoop)
{
    loopEnabled   = shouldLoop;
    lastTriggerMs = juce::Time::getMillisecondCounterHiRes();
    updateToolbarLook();

    if (loopEnabled)
        pulseVisualizer();
}

void KickPage::setRefreshRateHz (int hz)
{
    refreshRateHz = juce::jlimit (1, 60, hz);
    startTimerHz (refreshRateHz);
}

void KickPage::toggleLoop()
{
    setLoopEnabled (! loopEnabled);
}

void KickPage::updateToolbarLook()
{
    loopButton.setToggleState (loopEnabled, juce::dontSendNotification);
}

void KickPage::refreshKeyChip (const KeyStateHolder& fresh)
{
    if (keyHolder == nullptr)
        return;

    const auto changed = keyHolder->chipText() != fresh.chipText()
                      || keyHolder->mode() != fresh.mode();

    *keyHolder = fresh;

    if (changed && keyChip != nullptr)
        keyChip->repaint();
}

void KickPage::requestFullRepaint()
{
    ++fullRepaintRequests;
    repaint();
}

void KickPage::requestAreaRepaint (juce::Rectangle<int> area)
{
    ++areaRepaintRequests;
    repaint (area);
}

KickPage::StatusSummary KickPage::currentSummary() const
{
    return { juce::String (proc.getNumFilledSlots()) + " / 12 SLOTS BELEGT",
             "KICK " + juce::String (proc.getKickLengthSeconds() * 1000.0, 0) + " MS"
                 + "     LATENZ " + juce::String (proc.getLatencySamples()) + " SMP" };
}

void KickPage::syncFromProcessor()
{
    syncImpl (true);
}

bool KickPage::syncIfChanged()
{
    return syncImpl (false);
}

bool KickPage::syncImpl (bool force)
{
    // Version zuerst: ein Schreiber zwischen Version und Capture erhoeht sie erneut,
    // der naechste Tick liest dann einmal zu viel (nie zu wenig).
    const auto version = proc.getStateVersion();
    const auto mustRead = force || ! hasSynced || version != syncedVersion;

    if (mustRead)
    {
        const auto state = proc.captureState();

        // KEY-Chip aus demselben Zustand: deckt Editor-Oeffnen, Sample laden/leeren,
        // KEY-TRACK-Schalter, Preset-Laden und Undo/Redo ab, ohne weiteres captureState().
        refreshKeyChip (KeyStateHolder::fromState (state));

        for (auto& card : cards)
            if (card != nullptr)
                card->refresh (state);

        // Der Visualiser nutzt den gelesenen Zustand mit (kein zweites captureState()).
        if (vis != nullptr)
            vis->refresh (state, version);

        syncedVersion = version;
        hasSynced     = true;

        shownHostBpm = proc.hostBpm();
        setBarValue (bpmBar, proc.getBpm());
    }
    else
    {
        // Nichts geaendert: der Visualiser liest nur Laengen und zeichnet nur bei
        // sichtbarer Aenderung oder laufender Ablaufanzeige (kein captureState()).
        if (vis != nullptr)
            vis->refreshIfChanged();

        // FOLLOW DAW: das Host-Tempo aendert den Zustand nicht, nur das wirksame BPM.
        const auto hostBpm = proc.hostBpm();

        if (hostBpm != shownHostBpm)
        {
            shownHostBpm = hostBpm;
            setBarValue (bpmBar, proc.getBpm());
        }
    }

    visualizerDirty = false;

    // Billig und ohne Zustand: MASTER (APVTS-Rohwert) und Werkzeugleiste. Die
    // Balken und Schalter zeichnen sich bei geaendertem Wert selbst neu.
    setBarValue (masterBar, paramValue (proc, "master_vol"));
    updateToolbarLook();

    // Die Seite selbst zeigt nur Hintergrund und Statuszeile. Ganz neu zeichnen
    // nur, wenn der Zustand gelesen wurde (neue Version oder erzwungen); sonst
    // hoechstens die Statuszeile, und nur wenn sich ihr Text geaendert hat.
    const auto summary = currentSummary();
    const auto summaryChanged = summary.left != shownSummary.left || summary.right != shownSummary.right;
    shownSummary = summary;

    if (mustRead)
        requestFullRepaint();
    else if (summaryChanged && statusText.isEmpty())
        requestAreaRepaint (statusArea);

    return mustRead;
}

void KickPage::timerCallback()
{
    if (! isShowing())
        return;

    // Meldungen verschwinden wieder, damit die Zusammenfassung sichtbar wird.
    if (statusText.isNotEmpty()
        && juce::Time::getMillisecondCounterHiRes () - statusSetMs > kStatusTimeoutMs)
    {
        statusText.clear ();
        statusIsError = false;
        requestAreaRepaint (statusArea);
    }

    syncIfChanged();

    if (loopEnabled)
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();

        if (now - lastTriggerMs > 1500.0)
        {
            lastTriggerMs = now;
            triggerKick();
        }
    }
}

// ---------------------------------------------------------------------------
// SlotCard::Listener
// ---------------------------------------------------------------------------
void KickPage::slotCardLoadRequested (int slot)
{
    chooseSampleForSlot (slot);
}

void KickPage::slotCardClearRequested (int slot)
{
    proc.clearSlotSample (slot);
    setStatus ("Slot " + juce::String (slot + 1) + " geleert.");
    syncFromProcessor();
}

void KickPage::slotCardChanged (int slot)
{
    juce::ignoreUnused (slot);

    // M18: nur vormerken. Ein Regler-Zug schickt viele Ereignisse; jedes davon
    // las den ganzen Zustand (`captureState()`). Der Timer arbeitet das Flag ab.
    visualizerDirty = true;
}

void KickPage::flushPendingUpdates()
{
    if (! visualizerDirty)
        return;

    visualizerDirty = false;

    if (vis != nullptr)
        vis->refresh();
}

void KickPage::chooseSampleForSlot (int slot)
{
    if (! juce::isPositiveAndBelow (slot, KickState::kNumSlots))
        return;

    pendingLoadSlot = slot;

    auto startDirectory = defaultContentRoot();

    if (! startDirectory.isDirectory())
        startDirectory = juce::File::getSpecialLocation (juce::File::userMusicDirectory);

    chooser = std::make_unique<juce::FileChooser> ("Sample fuer Slot " + juce::String (slot + 1),
                                                  startDirectory,
                                                  "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [weak = juce::Component::SafePointer<KickPage> (this)] (const juce::FileChooser& fc)
                          {
                              if (weak == nullptr)
                                  return;

                              auto& self = *weak;
                              const auto file = fc.getResult();
                              const auto slotIndex = self.pendingLoadSlot;
                              self.pendingLoadSlot = -1;

                              if (file == juce::File() || slotIndex < 0)
                                  return;

                              juce::String error;

                              if (self.proc.setSlotSample (slotIndex, file, error))
                              {
                                  self.setStatus ("Slot " + juce::String (slotIndex + 1)
                                                  + ": " + file.getFileName());
                                  self.syncFromProcessor();
                              }
                              else
                              {
                                  self.setStatus (error, true);
                              }
                          });
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------
void KickPage::layoutTransport()
{
    auto transport = transportArea;

    playButton.setBounds (transport.removeFromLeft (86));
    transport.removeFromLeft (6);
    loopButton.setBounds (transport.removeFromLeft (82));
    transport.removeFromLeft (6);
    demoButton.setBounds (transport.removeFromLeft (106));
    transport.removeFromLeft (14);

    // Rechts: Sicht und Export, danach die Wertfelder.
    dragButton.setBounds (transport.removeFromRight (94));
    transport.removeFromRight (6);
    viewButton.setBounds (transport.removeFromRight (94));

    transport.removeFromRight (14);

    masterBar.setBounds (transport.removeFromRight (104));
    transport.removeFromRight (14);
    bpmBar.setBounds (transport.removeFromRight (72));

    transport.removeFromRight (14);

    if (keyChip != nullptr)
        keyChip->setBounds (transport.removeFromRight (96).withSizeKeepingCentre (96, 26));
}

void KickPage::resized()
{
    auto area = getLocalBounds().reduced (kPad, 10);

    transportArea = area.removeFromTop (kTransportHeight);
    area.removeFromTop (kPageGap);

    statusArea = area.removeFromBottom (kStatusHeight);
    area.removeFromBottom (2);

    layoutTransport();

    if (vis != nullptr)
    {
        // Links die Style-Leiste, rechts Visualiser ueber dem Kartenraster.
        if (sidebar != nullptr)
        {
            sidebarArea = area.removeFromLeft (sidebar->preferredWidth());
            area.removeFromLeft (kPageGap);
            sidebar->setBounds (sidebarArea);
            sidebar->setVisible (true);
        }

        const auto rows       = (KickState::kNumSlots + kColumns - 1) / kColumns;
        const auto gridHeight = rows * SlotCard::kPreferredHeight + (rows + 1) * kCardGap;

        const auto available = area.getHeight();
        const auto visHeight = juce::jmax (kVisualizerMin, available - gridHeight - kPageGap);

        if (available - gridHeight - kPageGap >= kVisualizerMin)
        {
            visualizerArea = area.removeFromTop (visHeight);
            area.removeFromTop (kPageGap);
        }
        else
        {
            // Wenig Platz: der Visualiser behaelt seine Mindesthoehe, das Raster scrollt.
            visualizerArea = area.removeFromTop (juce::jmin (kVisualizerMin, available / 3));
            area.removeFromTop (kPageGap);
        }

        vis->setBounds (visualizerArea);

        gridArea = area;
        viewport.setBounds (gridArea);
        layoutCards();
    }
}

void KickPage::layoutCards()
{
    const auto available = viewport.getWidth() - 12;   // Platz fuer die Scrollbar

    if (available <= 0)
        return;

    const auto cardWidth = juce::jmax (120, (available - (kColumns - 1) * kCardGap) / kColumns);
    const auto rows      = (KickState::kNumSlots + kColumns - 1) / kColumns;
    const auto cardHeight = SlotCard::kPreferredHeight;

    cardHolder.setSize (available, rows * (cardHeight + kCardGap) + kCardGap);

    for (int i = 0; i < (int) cards.size(); ++i)
    {
        const auto row = i / kColumns;
        const auto col = i % kColumns;

        cards[(size_t) i]->setBounds (col * (cardWidth + kCardGap),
                                      kCardGap + row * (cardHeight + kCardGap),
                                      cardWidth, cardHeight);
    }
}

void KickPage::paint (juce::Graphics& g)
{
    g.fillAll (ui::theme::background);

    // Statuszeile: Meldung, sonst die Zusammenfassung des Zustands.
    auto status = statusArea;

    if (statusText.isEmpty())
    {
        const auto summary = currentSummary();

        g.setFont (ui::theme::microFont());
        g.setColour (ui::theme::inkFaint);
        g.drawText (summary.left, status, juce::Justification::centredLeft, false);
        g.drawText (summary.right, status, juce::Justification::centredRight, false);
        return;
    }

    // Meldung mit farbigem Punkt davor: Fehler rot, sonst Akzent.
    auto marker = status.removeFromLeft (16);

    ui::paint::drawDot (g, { (float) marker.getX() + 3.0f, (float) marker.getCentreY() }, 5.0f,
                    statusIsError ? ui::theme::error : ui::theme::accent);

    g.setFont (ui::theme::strongAt (10.5f));
    g.setColour (statusIsError ? ui::theme::error : ui::theme::inkDim);
    g.drawText (statusText, status, juce::Justification::centredLeft, true);
}

} // namespace bfka
