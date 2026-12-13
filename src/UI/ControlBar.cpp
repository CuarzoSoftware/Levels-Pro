#include <UI/QuickHelp.h>
#include <UI/ControlBar.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace CZ;

namespace LV
{

using namespace Theme;

static const SkRegion NoInput;

/* --------------------------------------------- LCD --------------------------------------------- */

static constexpr float LcdWidth { 270.f }, LcdHeight { 40.f };
static constexpr float PositionWidth { 150.f }, TempoWidth { 66.f };

LCD::LCD(Session &session, AKNode *parent) noexcept : Canvas(parent), m_session(session)
{
    layout().setWidth(LcdWidth);
    layout().setHeight(LcdHeight);
    layout().setFlexShrink(0.f);
    update();
}

void LCD::update() noexcept
{
    const Project &p { m_session.project };
    const double beatFrames { p.framesPerBeat() };
    const double beats { double(m_session.playhead()) / beatFrames + 1e-9 };
    const int64_t whole { int64_t(beats) };
    const double frac { beats - double(whole) };
    const int bar { int(whole / p.state().sigNum) + 1 }, beat { int(whole % p.state().sigNum) + 1 };

    // A division is a sixteenth note, of 240 ticks
    const double sixteenths { frac * 16.0 / p.state().sigDen };
    const int div { int(sixteenths) + 1 }, tick { int((sixteenths - std::floor(sixteenths)) * 240.0) + 1 };

    const bool position { bar != m_bar || beat != m_beat || div != m_div || tick != m_tick };
    const bool rest { p.tempo() != m_tempo || p.state().sigNum != m_sigNum || p.state().sigDen != m_sigDen ||
                      p.state().keyRoot != m_keyRoot || p.state().keyMinor != m_keyMinor };

    if (!position && !rest)
        return;

    m_bar = bar;
    m_beat = beat;
    m_div = div;
    m_tick = tick;
    m_tempo = p.tempo();
    m_sigNum = p.state().sigNum;
    m_sigDen = p.state().sigDen;
    m_keyRoot = p.state().keyRoot;
    m_keyMinor = p.state().keyMinor;

    if (position)
        m_digits.redraw();

    std::string t[4];
    texts(t);

    if (rest || t[0].size() != m_barDigits)
    {
        m_barDigits = t[0].size();
        redraw();
    }
}

static constexpr float Baseline { 23.f }, CaptionY { 34.f };

// Where the position's numbers end, how many digits they have at least, and their captions
struct PositionCell { const char *caption; int digits; float right; };
static constexpr PositionCell PositionCells[4] { { "BAR", 3, 44.f }, { "BEAT", 1, 68.f }, { "DIV", 1, 92.f }, { "TICK", 3, 138.f } };

void LCD::texts(std::string out[4]) const
{
    const int values[4] { m_bar, m_beat, m_div, m_tick };
    char buf[16];

    for (int i = 0; i < 4; i++)
    {
        snprintf(buf, sizeof(buf), "%0*d", PositionCells[i].digits, values[i]);
        out[i] = buf;
    }
}

// Digits in cells of the same width, so the numbers don't shake while they run
static void DrawDigits(SkCanvas &c, const std::string &text, float right, float baseline, const SkFont &font, bool dimLeadingZeros)
{
    const float cell { TextWidth("0", font) + 0.6f };
    bool leading { dimLeadingZeros };
    float x { right - cell * float(text.size()) };

    for (size_t i = 0; i < text.size(); i++, x += cell)
    {
        if (text[i] != '0' || i + 1 == text.size())
            leading = false;

        DrawText(c, std::string_view(&text[i], 1), x + cell * 0.5f, baseline, font, leading ? LcdDim : LcdText, Align::Center);
    }
}

static SkFont BigFont() { return Font(19.f, Weight::Light); }

LCD::Digits::Digits(LCD &lcd) noexcept : Canvas(&lcd), m_lcd(lcd)
{
    layout().setPositionType(YGPositionTypeAbsolute);
    layout().setPosition(YGEdgeLeft, 0.f);
    layout().setPosition(YGEdgeTop, 0.f);
    layout().setWidth(PositionWidth);
    layout().setHeight(CaptionY - 8.f);
    setInputRegion(&NoInput);
}

void LCD::Digits::draw(SkCanvas &c, const SkSize &)
{
    const SkFont big { BigFont() };
    std::string t[4];
    m_lcd.texts(t);

    for (int i = 0; i < 4; i++)
        DrawDigits(c, t[i], PositionCells[i].right, Baseline, big, PositionCells[i].digits > 1);
}

void LCD::draw(SkCanvas &c, const SkSize &s)
{
    FillRRect(c, SkRect::MakeWH(s.width(), s.height()), 6.f, LcdBackground);
    setOpaque(6.f);
    const SkFont big { BigFont() }, mid { Font(14.f, Weight::Regular) }, caption { Font(7.f, Weight::Medium) };
    char buf[16];

    // The position's captions (its digits: Digits, over this)
    std::string t[4];
    texts(t);

    for (int i = 0; i < 4; i++)
    {
        const float w { (TextWidth("0", big) + 0.6f) * float(std::max<size_t>(t[i].size(), 1)) };
        DrawText(c, PositionCells[i].caption, PositionCells[i].right - w * 0.5f, CaptionY, caption, LcdCaption, Align::Center);
    }

    FillRect(c, SkRect::MakeXYWH(PositionWidth, 5.f, 1.f, s.height() - 10.f), LcdDivider);
    snprintf(buf, sizeof(buf), "%.1f", m_tempo);
    DrawText(c, buf, PositionWidth + TempoWidth * 0.5f, Baseline - 1.f, mid, LcdText, Align::Center);
    DrawText(c, "TEMPO", PositionWidth + TempoWidth * 0.5f, CaptionY, caption, LcdCaption, Align::Center);

    const float sigX { PositionWidth + TempoWidth };
    FillRect(c, SkRect::MakeXYWH(sigX, 5.f, 1.f, s.height() - 10.f), LcdDivider);
    snprintf(buf, sizeof(buf), "%d/%d", m_sigNum, m_sigDen);
    DrawText(c, buf, sigX + (s.width() - sigX) * 0.5f, Baseline - 1.f, mid, LcdText, Align::Center);
    // Under it the key, like Logic's ("Cmaj")
    DrawText(c, Project::KeyName(m_keyRoot, m_keyMinor, true), sigX + (s.width() - sigX) * 0.5f, CaptionY + 1.f, Font(9.f, Weight::Medium), LcdCaption, Align::Center);
}

HelpText LCD::help() const noexcept
{
    switch (fieldAt(pointerPos().x()))
    {
    case Field::Tempo:
        return { "Tempo", "The project's tempo, in beats per minute. Drag up or down, or scroll, to change it (Shift: in tenths); double-click to go back to 120." };
    case Field::Signature:
        return { "Time Signature and Key", "Beats per bar, and the note that gets the beat: click to go through the common ones. Under it, the project's key (File › Project Settings, ⌥P)." };
    default:
        return { "Position", "Where the playhead is: bar, beat, division (sixteenths) and tick. Double-click to go back to the beginning." };
    }
}

LCD::Field LCD::fieldAt(float x) const noexcept
{
    return x < PositionWidth ? Field::Position : x < PositionWidth + TempoWidth ? Field::Tempo : Field::Signature;
}

void LCD::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_draggingTempo)
        {
            m_draggingTempo = false;
            grabPointer(false);
        }

        return;
    }

    const SkPoint p { pointerPos() };
    const bool twice { doubleClick() };

    switch (fieldAt(p.x()))
    {
    case Field::Tempo:
        if (twice)
        {
            m_session.project.setTempo(120.0);
            break;
        }

        m_draggingTempo = true;
        m_dragTempo = m_session.project.tempo();
        m_dragY = p.y();
        grabPointer(true);
        break;
    case Field::Signature:
    {
        static constexpr int Common[][2] { { 4, 4 }, { 3, 4 }, { 2, 4 }, { 5, 4 }, { 6, 8 }, { 7, 8 }, { 12, 8 } };
        size_t next { 0 };

        for (size_t i = 0; i < std::size(Common); i++)
            if (Common[i][0] == m_sigNum && Common[i][1] == m_sigDen)
                next = (i + 1) % std::size(Common);

        m_session.project.setSignature(Common[next][0], Common[next][1]);
        break;
    }
    case Field::Position:
        // Back to the beginning
        if (twice)
            m_session.locate(0);
        break;
    case Field::None:
        break;
    }
}

void LCD::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (!m_draggingTempo)
    {
        setCursor(fieldAt(pointerPos().x()) == Field::Tempo ? CZCursorShape::ResizeRow : CZCursorShape::Default);
        return;
    }

    // A beat per minute every 3 points (a tenth with Shift)
    const float y { pointerPos().y() };
    m_dragTempo += double(m_dragY - y) / 3.0 * (Shift() ? 0.1 : 1.0);
    m_dragTempo = std::clamp(m_dragTempo, 20.0, 400.0);
    m_dragY = y;
    m_session.project.setTempo(Shift() ? std::round(m_dragTempo * 10.0) / 10.0 : std::round(m_dragTempo));
}

void LCD::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    Canvas::pointerScrollEvent(e);

    if (fieldAt(pointerPos().x()) != Field::Tempo || !e.hasY || e.axes.y() == 0.f)
        return;

    const double step { Shift() ? 0.1 : 1.0 };
    m_session.project.setTempo(std::round((m_session.project.tempo() + (e.axes.y() < 0.f ? step : -step)) * 10.0) / 10.0);
}

/* ------------------------------------------ ControlBar ----------------------------------------- */

ControlBar::ControlBar(Session &session, AKNode *parent) noexcept :
    AKSolidColor(Theme::ControlBar, parent),
    m_session(session),
    m_panelsPlate(Plate, CZBorderRadius::Make(Int32(PlateRadius)), &m_leftBox),
    m_viewPlate(Plate, CZBorderRadius::Make(Int32(PlateRadius)), &m_leftBox),
    m_transportPlate(Plate, CZBorderRadius::Make(Int32(PlateRadius)), &m_center),
    m_modesPlate(Plate, CZBorderRadius::Make(Int32(PlateRadius)), &m_center),
    m_rightPlate(Plate, CZBorderRadius::Make(Int32(PlateRadius)), &m_rightBox)
{
    // The window is dragged by it (like a title bar)
    userCaps.add(UCWindowMove);
    layout().setFlexDirection(YGFlexDirectionRow);
    layout().setAlignItems(YGAlignCenter);
    layout().setHeight(ControlBarHeight);
    layout().setFlexShrink(0.f);
    layout().setPadding(YGEdgeHorizontal, 12.f);
    layout().setPadding(YGEdgeBottom, 1.f);

    for (AKContainer *box : { &m_leftBox, &m_rightBox })
    {
        box->layout().setFlex(1.f);
        box->layout().setFlexBasis(0.f);
        box->layout().setAlignItems(YGAlignCenter);
        box->userCaps.add(UCWindowMove);
    }

    m_rightBox.layout().setJustifyContent(YGJustifyFlexEnd);
    m_center.layout().setAlignItems(YGAlignCenter);
    m_center.layout().setGap(YGGutterColumn, 14.f);
    m_center.layout().setFlexShrink(0.f);

    m_leftBox.layout().setGap(YGGutterColumn, 10.f);

    m_rightBox.layout().setGap(YGGutterColumn, 12.f);

    for (AKRoundSolidColor *plate : { &m_panelsPlate, &m_viewPlate, &m_transportPlate, &m_modesPlate, &m_rightPlate })
    {
        plate->layout().setFlexDirection(YGFlexDirectionRow);
        plate->layout().setAlignItems(YGAlignCenter);
        plate->layout().setHeight(PlateHeight);
        plate->layout().setPadding(YGEdgeHorizontal, 2.f);
        plate->layout().setFlexShrink(0.f);
    }

    for (Button *b : { &m_library, &m_inspector, &m_quickHelp, &m_toolbar, &m_mixer, &m_editors, &m_rewind, &m_forward, &m_stop, &m_play, &m_record,
                       &m_cycle, &m_countIn, &m_metronome, &m_notePad })
    {
        b->layout().setWidth(b == &m_mixer || b == &m_editors || b == &m_library || b == &m_inspector || b == &m_quickHelp || b == &m_toolbar ||
                             b == &m_countIn || b == &m_metronome || b == &m_notePad ? 34.f : 36.f);
        b->layout().setHeight(PlateHeight - 4.f);
        b->setRadius(5.f);
        b->setColors(SK_ColorTRANSPARENT, PlateActive);
        b->setGlyphColors(Glyph, Text);
    }

    m_play.setColors(SK_ColorTRANSPARENT, PlayGreen);
    m_record.setColors(SK_ColorTRANSPARENT, RecordOn);
    m_record.setGlyphColors(RecordRed, 0xFFFF7A70);
    m_countIn.setColors(SK_ColorTRANSPARENT, PlateActive);
    m_metronome.setColors(SK_ColorTRANSPARENT, PlateActive);
    m_countIn.setGlyphColors(Glyph, 0xFF8FC1FF);
    m_metronome.setGlyphColors(Glyph, 0xFF8FC1FF);
    m_cycle.setColors(SK_ColorTRANSPARENT, CycleYellow);

    m_master.layout().setWidth(146.f);
    m_master.layout().setHeight(20.f);
    m_master.layout().setFlexShrink(1.f);

    m_line.setInputRegion(&NoInput);
    m_line.layout().setPositionType(YGPositionTypeAbsolute);
    m_line.layout().setPosition(YGEdgeLeft, 0.f);
    m_line.layout().setPosition(YGEdgeBottom, 0.f);
    m_line.layout().setWidthPercent(100.f);
    m_line.layout().setHeight(1.f);

    Project &project { m_session.project };
    m_mixer.onClick.subscribe(this, [this]{ m_session.ask("toggle-mixer"); });
    m_editors.onClick.subscribe(this, [this]{ m_session.ask("toggle-editor"); });
    m_library.onClick.subscribe(this, [this]{ m_session.ask("toggle-library"); });
    m_inspector.onClick.subscribe(this, [this]{ m_session.ask("toggle-inspector"); });
    m_quickHelp.onClick.subscribe(this, [this]{ m_session.ask("toggle-quick-help"); });
    m_toolbar.onClick.subscribe(this, [this]{ m_session.ask("toggle-toolbar"); });
    m_notePad.onClick.subscribe(this, [this]{ m_session.ask("toggle-note-pad"); });
    QuickHelp::Set(&m_notePad, "Note Pad", "Shows or hides the Note Pad, at the right of the window: notes about the project and about each track. (⌃⌥P)");
    QuickHelp::SetTip(&m_notePad, "Note Pad", "⌃⌥P");

    /* Quick Help */
    QuickHelp::Set(&m_library, "Library", "Shows or hides the Library, where the sounds for the selected track are chosen. (Y)");
    QuickHelp::Set(&m_inspector, "Inspector", "Shows or hides the Inspector: the channel strips of the selected track and of the output. (I)");
    QuickHelp::Set(&m_quickHelp, "Quick Help", "Shows or hides Quick Help, which tells what the item under the pointer does. (?)");
    QuickHelp::Set(&m_toolbar, "Toolbar", "Shows or hides the toolbar, with buttons for frequent commands. (⌃⌥T)");
    QuickHelp::Set(&m_mixer, "Mixer", "Shows or hides the Mixer below the Tracks area. (X)");
    QuickHelp::Set(&m_editors, "Editors", "Shows or hides the Piano Roll below the Tracks area, with the notes of the selected MIDI regions. (E)");
    QuickHelp::Set(&m_rewind, "Rewind", "Moves the playhead back one bar. (,)");
    QuickHelp::Set(&m_forward, "Forward", "Moves the playhead forward one bar. (.)");
    QuickHelp::Set(&m_stop, "Stop", "Stops playback. Click again to go back to the beginning, or to the start of the cycle.");
    QuickHelp::Set(&m_play, "Play", "Starts playback from the playhead. (Space)");
    QuickHelp::Set(&m_record, "Record", "Records the record enabled tracks (or the selected audio track) from the playhead, after the count-in if it's on. Stop ends the recording. (R)");
    QuickHelp::Set(&m_countIn, "Count-in", "Turns the count-in on or off: recording starts after bars of the click (Record › Count-in sets how many). (⇧K)");
    QuickHelp::Set(&m_metronome, "Metronome", "Turns the click on or off, while playing and recording. (K)");
    QuickHelp::Set(&m_cycle, "Cycle", "Turns the cycle on or off: playback repeats the range marked in the ruler in yellow. (C)");

    // Tooltips (Logic's help tags): the buttons with a key
    QuickHelp::SetTip(&m_library, "Library", "Y");
    QuickHelp::SetTip(&m_inspector, "Inspector", "I");
    QuickHelp::SetTip(&m_quickHelp, "Quick Help", "?");
    QuickHelp::SetTip(&m_toolbar, "Toolbar", "⌃⌥T");
    QuickHelp::SetTip(&m_mixer, "Mixer", "X");
    QuickHelp::SetTip(&m_editors, "Editors", "E");
    QuickHelp::SetTip(&m_rewind, "Rewind", ",");
    QuickHelp::SetTip(&m_forward, "Forward", ".");
    QuickHelp::SetTip(&m_stop, "Stop", "Space");
    QuickHelp::SetTip(&m_play, "Play", "Space");
    QuickHelp::SetTip(&m_record, "Record", "R");
    QuickHelp::SetTip(&m_countIn, "Count-in", "⇧K");
    QuickHelp::SetTip(&m_metronome, "Metronome", "K");
    QuickHelp::SetTip(&m_cycle, "Cycle", "C");
    QuickHelp::SetDynamic(&m_lcd, [this]{ return m_lcd.help(); });
    QuickHelp::Set(&m_master, "Master Volume", "The output's volume, with its level inside the slider. Drag to change it; double-click to go back to 0 dB.");
    m_play.onClick.subscribe(this, [this]{ m_session.togglePlay(); });
    m_stop.onClick.subscribe(this, [this]{ m_session.stopOrReturn(); });
    m_record.onClick.subscribe(this, [this]{ m_session.ask("record"); });
    m_countIn.onClick.subscribe(this, [this]{ m_session.toggleCountIn(); });
    m_metronome.onClick.subscribe(this, [this]{ m_session.toggleMetronome(); });
    m_rewind.onClick.subscribe(this, [this, &project]{
        // To the bar line before the playhead
        const double bar { project.framesPerBar() };
        m_session.locate(int64_t(std::llround((std::ceil(double(m_session.playhead()) / bar - 1e-6) - 1.0) * bar)));
    });
    m_forward.onClick.subscribe(this, [this, &project]{
        const double bar { project.framesPerBar() };
        m_session.locate(int64_t(std::llround((std::floor(double(m_session.playhead()) / bar + 1e-6) + 1.0) * bar)));
    });
    m_cycle.onClick.subscribe(this, [this, &project]{
        const auto &st { project.state() };

        // Nothing set yet: the first four bars
        if (st.cycleEnd <= st.cycleStart)
            project.setCycle(true, 0, int64_t(std::llround(project.framesPerBar() * 4.0)));
        else
            project.setCycle(!st.cycle, st.cycleStart, st.cycleEnd);
    });

    m_master.onChanged.subscribe(this, [&project](float pos){ project.setMasterGain(FaderToDb(pos)); });
    m_master.onReset.subscribe(this, [&project]{ project.setMasterGain(0.f); });

    project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Cycle | Project::MixerCh | Project::Tempo))
            sync();
    });
    m_session.onTransportChanged.subscribe(this, [this]{ sync(); });
    m_session.onTick.subscribe(this, [this]{
        m_lcd.update();
        syncRecord();
        const Level &l { m_session.level(m_session.project.masterParams) };
        m_master.setLevels(l.db[0], l.db[1]);
    });

    sync();
}

void ControlBar::setPanelsShown(bool library, bool inspector, bool quickHelp, bool toolbar) noexcept
{
    m_library.setOn(library);
    m_inspector.setOn(inspector);
    m_quickHelp.setOn(quickHelp);
    m_toolbar.setOn(toolbar);
}

void ControlBar::syncRecord() noexcept
{
    // Blinks while counting in, lit while recording
    m_record.setOn(m_session.recording() && (!m_session.countingIn() || (CZTime::Ms() / 250) % 2 == 0));
}

void ControlBar::sync() noexcept
{
    m_play.setOn(m_session.playing());
    syncRecord();
    m_countIn.setOn(m_session.settings.countIn);
    m_metronome.setOn(m_session.settings.metronome);
    m_cycle.setOn(m_session.project.state().cycle);
    m_master.setValue(DbToFader(m_session.project.state().masterGainDb));
    m_lcd.update();
}

}
