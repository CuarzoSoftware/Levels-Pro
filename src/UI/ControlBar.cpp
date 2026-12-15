#include <CZ/Marco/Roles/MHelpTag.h>
#include <UI/QuickHelp.h>
#include <UI/ControlBar.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkPath.h>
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
    // Where the playhead is in bars and beats, and the tempo, signature and key there (the global tracks')
    const Project &p { m_session.project };
    const int64_t at { m_session.playhead() };
    const TimeMap::Position pos { p.timeMap().positionAt(p.tickAt(double(at)) + 1e-6) };
    const int bar { int(pos.bar) }, beat { pos.beat };

    // A division is a sixteenth note, of 240 ticks
    const double sixteenths { pos.ticks / double(Ppq / 4) };
    const int div { int(sixteenths) + 1 }, tick { int((sixteenths - std::floor(sixteenths)) * 240.0) + 1 };
    const double tempo { std::round(p.tempoAt(at) * 10000.0) / 10000.0 };
    int keyRoot;
    bool keyMinor;
    p.keyAt(pos.bar - 1, keyRoot, keyMinor);

    const bool position { bar != m_bar || beat != m_beat || div != m_div || tick != m_tick };
    const bool rest { tempo != m_tempo || pos.num != m_sigNum || pos.den != m_sigDen ||
                      keyRoot != m_keyRoot || keyMinor != m_keyMinor || p.tempoMode() != m_tempoMode };

    if (!position && !rest)
        return;

    m_bar = bar;
    m_beat = beat;
    m_div = div;
    m_tick = tick;
    m_tempo = tempo;
    m_sigNum = pos.num;
    m_sigDen = pos.den;
    m_keyRoot = keyRoot;
    m_keyMinor = keyMinor;
    m_tempoMode = p.tempoMode();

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

    // Under it Smart Tempo's project tempo mode (Logic's), a pop-up
    const char *mode { m_tempoMode == TempoMode::Keep ? "KEEP" : m_tempoMode == TempoMode::Adapt ? "ADAPT" : "AUTO" };
    const float modeX { PositionWidth + TempoWidth * 0.5f - 3.f }, modeW { TextWidth(mode, caption) };
    DrawText(c, mode, modeX, CaptionY, caption, m_tempoMode == TempoMode::Keep ? LcdCaption : LcdText, Align::Center);
    SkPathBuilder arrow;
    arrow.moveTo(modeX + modeW * 0.5f + 3.f, CaptionY - 4.f);
    arrow.lineTo(modeX + modeW * 0.5f + 8.f, CaptionY - 4.f);
    arrow.lineTo(modeX + modeW * 0.5f + 5.5f, CaptionY - 1.f);
    arrow.close();
    SkPaint ap;
    ap.setAntiAlias(true);
    ap.setColor(LcdCaption);
    c.drawPath(arrow.detach(), ap);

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
    case Field::TempoMode:
        return { "Project Tempo Mode", "Smart Tempo: what importing audio does to the tempo. KEEP: the project keeps its tempo. ADAPT: it takes the audio's tempo "
                                       "(its first downbeat on a bar). AUTO: ADAPT while the project has nothing else in it, else KEEP." };
    case Field::Signature:
        return { "Time Signature and Key", "Beats per bar, and the note that gets the beat: click to go through the common ones. Under it, the project's key (File › Project Settings, ⌥P)." };
    default:
        return { "Position", "Where the playhead is: bar, beat, division (sixteenths) and tick. Double-click to go back to the beginning." };
    }
}

LCD::Field LCD::fieldAt(float x) const noexcept
{
    if (x >= PositionWidth && x < PositionWidth + TempoWidth && pointerPos().y() >= CaptionY - 9.f)
        return Field::TempoMode;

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
            m_session.project.setTempoAt(m_session.project.framesToTicks(m_session.playhead()), 120.0, false);
            break;
        }

        m_draggingTempo = true;
        m_dragTempo = m_tempo;
        m_dragY = p.y();
        grabPointer(true);
        break;
    case Field::TempoMode:
    {
        if (!m_session.showMenu)
            break;

        Project &p { m_session.project };
        std::vector<MenuItem> items;

        for (const auto &[name, mode] : { std::pair { "Keep Project Tempo", TempoMode::Keep }, std::pair { "Adapt Project Tempo", TempoMode::Adapt },
                                          std::pair { "Automatic", TempoMode::Auto } })
        {
            MenuItem item { name, [&p, mode]{ p.setTempoMode(mode); } };
            item.checked = p.tempoMode() == mode;
            items.push_back(std::move(item));
        }

        const SkIRect w { worldRect() };
        m_session.menuBelow = SkIRect::MakeXYWH(w.x() + int(PositionWidth), w.y(), int(TempoWidth), w.height());
        m_session.showMenu(items, &e);
        break;
    }
    case Field::Signature:
    {
        static constexpr int Common[][2] { { 4, 4 }, { 3, 4 }, { 2, 4 }, { 5, 4 }, { 6, 8 }, { 7, 8 }, { 12, 8 } };
        size_t next { 0 };

        for (size_t i = 0; i < std::size(Common); i++)
            if (Common[i][0] == m_sigNum && Common[i][1] == m_sigDen)
                next = (i + 1) % std::size(Common);

        // The signature in effect at the playhead (its change, or the project's)
        Project &p { m_session.project };
        const int64_t bar { p.barAtFrame(m_session.playhead()) };
        int64_t from { 0 };

        for (const SignatureChange &c : p.state().signatureChanges)
            if (c.bar <= bar)
                from = c.bar;

        if (from == 0)
            p.setSignature(Common[next][0], Common[next][1]);
        else
            p.setSignatureChange(from, Common[next][0], Common[next][1]);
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
    m_session.project.setTempoAt(m_session.project.framesToTicks(m_session.playhead()), Shift() ? std::round(m_dragTempo * 10.0) / 10.0 : std::round(m_dragTempo), false);
}

void LCD::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    Canvas::pointerScrollEvent(e);

    if (fieldAt(pointerPos().x()) != Field::Tempo || !e.hasY || e.axes.y() == 0.f)
        return;

    const double step { Shift() ? 0.1 : 1.0 };
    m_session.project.setTempoAt(m_session.project.framesToTicks(m_session.playhead()), std::round((m_tempo + (e.axes.y() < 0.f ? step : -step)) * 10.0) / 10.0, false);
}

/* ------------------------------------------ Varispeed ------------------------------------------ */

VarispeedControl::VarispeedControl(Session &session, AKNode *parent) noexcept : Canvas(parent), m_session(session)
{
    layout().setWidth(76.f);
    layout().setHeight(PlateHeight);
    layout().setFlexShrink(0.f);
    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & Project::Flex)
            redraw();
    });
    QuickHelp::SetDynamic(this, [this]() -> HelpText {
        return { "Varispeed", "Plays the whole project faster or slower, from −50 % to +100 %. Click to turn it on or off; drag up or down to set "
                              "the speed (Shift: finer); double-click: back to 0. Right-click for its mode: Speed Only keeps the pitch, Varispeed "
                              "changes it with the speed, like a tape." };
    });
}

void VarispeedControl::draw(SkCanvas &c, const SkSize &s)
{
    const Varispeed &v { m_session.project.varispeed() };
    constexpr SkColor Orange { 0xFFF0A040 };
    DrawPlate(c, SkRect::MakeWH(s.width(), s.height()), Plate, PlateRadius);
    const SkFont small { Font(7.5f, Weight::Semibold) }, value { Font(11.5f, Weight::Medium) };
    const char *mode { v.mode == Varispeed::Mode::SpeedOnly ? "SPEED ONLY" : v.mode == Varispeed::Mode::Tape ? "VARISPEED" : "VS + MIDI" };
    DrawText(c, mode, s.width() * 0.5f, 10.f, small, v.on ? Orange : 0xFF9A9A9A, Align::Center);
    char text[32];
    snprintf(text, sizeof(text), "%+.1f %%", double(v.percent));
    DrawText(c, v.percent == 0.f ? "0.0 %" : text, s.width() * 0.5f, s.height() - 7.f, value, v.on ? Orange : Glyph, Align::Center);
}

void VarispeedControl::showMenu(const CZInputEvent *event)
{
    if (!m_session.showMenu)
        return;

    Project &p { m_session.project };
    const Varispeed v { p.varispeed() };
    std::vector<MenuItem> items;
    items.push_back({ v.on ? "Turn Varispeed Off" : "Turn Varispeed On", [&p]{ Varispeed x { p.varispeed() }; x.on = !x.on; p.setVarispeed(x); } });
    items.push_back({});

    for (const auto &[name, mode] : { std::pair { "Speed Only", Varispeed::Mode::SpeedOnly }, std::pair { "Varispeed (Speed and Pitch)", Varispeed::Mode::Tape },
                                      std::pair { "Varispeed and MIDI", Varispeed::Mode::TapeMidi } })
    {
        MenuItem item { name, [&p, mode]{ Varispeed x { p.varispeed() }; x.mode = mode; p.setVarispeed(x); } };
        item.checked = v.mode == mode;
        items.push_back(std::move(item));
    }

    const SkIRect w { worldRect() };
    m_session.menuBelow = w;
    m_session.showMenu(items, event);
}

void VarispeedControl::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    Canvas::pointerButtonEvent(e);
    Project &p { m_session.project };

    if (e.button == BTN_RIGHT && e.pressed)
    {
        showMenu(&e);
        return;
    }

    if (e.button != BTN_LEFT)
        return;

    if (e.pressed)
    {
        // The mode's label: its menu
        if (pointerPos().y() < 13.f)
        {
            showMenu(&e);
            return;
        }

        m_pressed = true;
        m_dragged = false;
        m_pressY = pointerPos().y();
        m_from = p.varispeed().percent;
        grabPointer(true);
        return;
    }

    if (!m_pressed)
        return;

    m_pressed = false;
    grabPointer(false);
    Varispeed v { p.varispeed() };

    if (m_dragged)
        return;

    if (doubleClick())
        v.percent = 0.f;
    else
        v.on = !v.on;

    p.setVarispeed(v);
}

void VarispeedControl::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    Canvas::pointerMoveEvent(e);

    if (!m_pressed)
        return;

    const float dy { m_pressY - pointerPos().y() };

    if (!m_dragged && std::abs(dy) < 3.f)
        return;

    m_dragged = true;
    Varispeed v { m_session.project.varispeed() };
    v.on = true;
    v.percent = std::round((m_from + dy * (Shift() ? 0.05f : 0.5f)) * 10.f) / 10.f;
    m_session.project.setVarispeed(v);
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
                       &m_cycle, &m_tuner, &m_countIn, &m_metronome, &m_notePad })
    {
        b->layout().setWidth(b == &m_countIn || b == &m_metronome ? 34.f + Button::CaretWidth :
                             b == &m_mixer || b == &m_editors || b == &m_library || b == &m_inspector || b == &m_quickHelp || b == &m_toolbar ||
                             b == &m_tuner || b == &m_notePad ? 34.f : 36.f);
        b->layout().setHeight(PlateHeight - 4.f);
        b->setRadius(5.f);
        b->setColors(SK_ColorTRANSPARENT, PlateActive);
        b->setGlyphColors(Glyph, Text);
    }

    m_play.setColors(SK_ColorTRANSPARENT, PlayGreen);
    m_record.setColors(SK_ColorTRANSPARENT, RecordOn);
    m_record.setGlyphColors(RecordRed, 0xFFFF7A70);
    // Logic's: violet while on, the glyph white; a ⌄ at the right opens their settings
    m_countIn.setColors(SK_ColorTRANSPARENT, ModeViolet);
    m_metronome.setColors(SK_ColorTRANSPARENT, ModeViolet);
    m_countIn.setGlyphColors(Glyph, SK_ColorWHITE);
    m_metronome.setGlyphColors(Glyph, SK_ColorWHITE);
    m_countIn.setMenu([this](const CZPointerButtonEvent &e){ showCountInMenu(e); });
    m_metronome.setMenu([this](const CZPointerButtonEvent &e){ showMetronomeMenu(e); });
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
    CZ::MHelpTag::Set(&m_notePad, "Note Pad", "⌃⌥P");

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
    QuickHelp::Set(&m_tuner, "Tuner", "Shows or hides the Tuner, which listens to the selected audio track's input: tune a guitar or a bass plugged into it.");
    QuickHelp::Set(&m_countIn, "Count-in", "Turns the count-in on or off: recording starts after bars of the click. Its ⌄ (or a right-click): how many bars. (⇧K)");
    QuickHelp::Set(&m_metronome, "Metronome", "Turns the click on or off. Its ⌄ (or a right-click): Simple Mode, or when it clicks (while recording, only during "
                   "the count-in, while playing), and Metronome Settings. (K)");
    QuickHelp::Set(&m_cycle, "Cycle", "Turns the cycle on or off: playback repeats the range marked in the ruler in yellow. (C)");

    // Tooltips (Logic's help tags): the buttons with a key
    CZ::MHelpTag::Set(&m_library, "Library", "Y");
    CZ::MHelpTag::Set(&m_inspector, "Inspector", "I");
    CZ::MHelpTag::Set(&m_quickHelp, "Quick Help", "?");
    CZ::MHelpTag::Set(&m_toolbar, "Toolbar", "⌃⌥T");
    CZ::MHelpTag::Set(&m_mixer, "Mixer", "X");
    CZ::MHelpTag::Set(&m_editors, "Editors", "E");
    CZ::MHelpTag::Set(&m_rewind, "Rewind", ",");
    CZ::MHelpTag::Set(&m_forward, "Forward", ".");
    CZ::MHelpTag::Set(&m_stop, "Stop", "Space");
    CZ::MHelpTag::Set(&m_play, "Play", "Space");
    CZ::MHelpTag::Set(&m_record, "Record", "R");
    CZ::MHelpTag::Set(&m_tuner, "Tuner", "");
    CZ::MHelpTag::Set(&m_countIn, "Count-in", "⇧K");
    CZ::MHelpTag::Set(&m_metronome, "Metronome", "K");
    CZ::MHelpTag::Set(&m_cycle, "Cycle", "C");
    QuickHelp::SetDynamic(&m_lcd, [this]{ return m_lcd.help(); });
    QuickHelp::Set(&m_master, "Master Volume", "The output's volume, with its level inside the slider. Drag to change it; double-click to go back to 0 dB.");
    m_play.onClick.subscribe(this, [this]{ m_session.togglePlay(); });
    m_stop.onClick.subscribe(this, [this]{ m_session.stopOrReturn(); });
    m_record.onClick.subscribe(this, [this]{ m_session.ask("record"); });
    m_tuner.onClick.subscribe(this, [this]{ m_session.ask("toggle-tuner"); });
    m_session.onTunerChanged.subscribe(this, [this]{ m_tuner.setOn(m_session.tunerShown()); });
    m_countIn.onClick.subscribe(this, [this]{ m_session.toggleCountIn(); });
    m_metronome.onClick.subscribe(this, [this]{ m_session.toggleMetronome(); });
    m_rewind.onClick.subscribe(this, [this, &project]{
        // To the bar line before the playhead
        int64_t bar { project.barAtFrame(m_session.playhead()) };

        if (project.barFrame(bar) >= m_session.playhead())
            bar--;

        m_session.locate(std::max<int64_t>(0, project.barFrame(bar)));
    });
    m_forward.onClick.subscribe(this, [this, &project]{
        m_session.locate(project.barFrame(project.barAtFrame(m_session.playhead()) + 1));
    });
    m_cycle.onClick.subscribe(this, [this, &project]{
        const auto &st { project.state() };

        // Nothing set yet: the first four bars
        if (st.cycleEnd <= st.cycleStart)
            project.setCycle(true, 0, project.barFrame(4));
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

void ControlBar::showCountInMenu(const CZPointerButtonEvent &e) noexcept
{
    if (!m_session.showMenu)
        return;

    const Settings &st { m_session.settings };
    std::vector<MenuItem> items;
    MenuItem none { "None", [this]{ if (m_session.settings.countIn) m_session.toggleCountIn(); } };
    none.checked = !st.countIn;
    items.push_back(std::move(none));

    for (int bars = 1; bars <= 6; bars++)
    {
        MenuItem item { std::to_string(bars) + (bars == 1 ? " Bar" : " Bars"), [this, bars]{ m_session.setCountInBars(bars); } };
        item.checked = st.countIn && st.countInBars == bars;
        items.push_back(std::move(item));
    }

    items.push_back({});
    items.push_back({ "Recording Settings…", [this]{ m_session.ask("recording-settings"); } });
    m_session.menuBelow = m_countIn.worldRect();
    m_session.showMenu(items, &e);
}

void ControlBar::showMetronomeMenu(const CZPointerButtonEvent &e) noexcept
{
    if (!m_session.showMenu)
        return;

    const Settings &st { m_session.settings };
    const auto toggle { [this](bool Settings::*field){
        return [this, field]{ m_session.settings.*field = !(m_session.settings.*field); m_session.applyMetronome(); };
    } };

    std::vector<MenuItem> items;
    MenuItem simple { "Simple Mode", toggle(&Settings::clickSimple) };
    simple.checked = st.clickSimple;
    items.push_back(std::move(simple));

    // Simple Mode: the others don't apply (Logic dims them)
    MenuItem recording { "Click While Recording", toggle(&Settings::clickWhileRecording), !st.clickSimple, st.clickWhileRecording };
    MenuItem countIn { "Only During Count-in", toggle(&Settings::clickOnlyCountIn), !st.clickSimple && st.clickWhileRecording, st.clickOnlyCountIn };
    MenuItem playing { "Click While Playing", toggle(&Settings::clickWhilePlaying), !st.clickSimple, st.clickWhilePlaying };
    items.push_back(std::move(recording));
    items.push_back(std::move(countIn));
    items.push_back(std::move(playing));
    items.push_back({});
    items.push_back({ "Metronome Settings…", [this]{ m_session.ask("metronome-settings"); } });
    m_session.menuBelow = m_metronome.worldRect();
    m_session.showMenu(items, &e);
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
    m_tuner.setOn(m_session.tunerShown());
    m_countIn.setOn(m_session.settings.countIn);
    m_metronome.setOn(m_session.settings.metronome);
    m_cycle.setOn(m_session.project.state().cycle);
    m_master.setValue(DbToFader(m_session.project.state().masterGainDb));
    m_lcd.update();
}

}
