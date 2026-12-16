#include <UI/PluginWindows.h>
#include <Model/Presets.h>
#include <CZ/Marco/Nodes/MMenuAction.h>
#include <CZ/AK/AKTheme.h>
#include <CZ/AK/CZKayVersion.h>
#include <audiobox/kay-ui.h>
#include <CZ/Core/CZTime.h>
#include <CZ/Core/Events/CZPointerButtonEvent.h>
#include <CZ/Core/Events/CZPointerMoveEvent.h>
#include <CZ/Core/Events/CZPointerScrollEvent.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/AK/Nodes/AKCoreTextEditor.h>
#include <CZ/AK/AKScene.h>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cmath>

using namespace CZ;
using namespace LV::Theme;

namespace LV
{

static constexpr SkColor WindowBackground { 0xFF3C3C3C }, RowHover { 0xFF4C4C4C }, SliderGroove { 0xFF272727 }, SliderFill { 0xFF3F8AE0 };

static float ScrollDelta(const CZPointerScrollEvent &e) noexcept
{
    const float speed { e.source == CZPointerScrollEvent::Wheel || e.source == CZPointerScrollEvent::WheelLegacy ? 4.f : 1.5f };
    return e.hasY ? e.axes.y() * speed : 0.f;
}

static std::string Lower(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));

    return s;
}

/* ------------------------------------------ NameDialog ----------------------------------------- */

NameDialog::NameDialog() noexcept : ToolWindow("Save", 360, 170)
{
    setMinSize(SkISize::Make(300, 170));
    m_box.layout().setFlex(1.f);
    m_box.layout().setPadding(YGEdgeAll, 14.f);
    m_box.layout().setGap(YGGutterRow, 8.f);
    m_prompt.setFontSize(12.f);
    m_prompt.setTextColor(Text);
    m_name.layout().setHeight(24.f);
    m_name.onSubmit.subscribe(this, [this](const std::string &){ save(); });
    m_name.onCancel.subscribe(this, [this]{ setMapped(false); });
    m_error.setFontSize(11.f);
    m_error.setTextColor(0xFFE0605A);
    m_error.setVisible(false);
    m_buttons.layout().setGap(YGGutterColumn, 8.f);
    m_buttons.layout().setMargin(YGEdgeTop, 4.f);
    m_spacer.layout().setFlex(1.f);

    for (Button *b : { &m_cancel, &m_save })
    {
        b->layout().setWidth(72.f);
        b->layout().setHeight(22.f);
        b->setFont(12.f, Weight::Regular);
        b->setColors(PaneBarButton, Accent);
    }

    m_save.setOn(true);
    m_cancel.onClick.subscribe(this, [this]{ setMapped(false); });
    m_save.onClick.subscribe(this, [this]{ save(); });
}

void NameDialog::open(const std::string &title, const std::string &prompt, const std::string &name,
                      std::function<std::string(const std::string &name)> onSave) noexcept
{
    m_onSave = std::move(onSave);
    setWindowTitle(title);
    m_prompt.setText(prompt);
    m_error.setVisible(false);
    m_name.setText(name);
    m_name.editor.selectAll();
    present();
    m_name.focus();
}

void NameDialog::save() noexcept
{
    std::string name { m_name.text() };

    while (!name.empty() && std::isspace((unsigned char)name.back()))
        name.pop_back();

    while (!name.empty() && (std::isspace((unsigned char)name.front()) || name.front() == '#')) // "#default" is the default's
        name.erase(name.begin());

    if (name.empty())
    {
        m_error.setText("Type a name");
        m_error.setVisible(true);
        return;
    }

    const auto onSave { m_onSave };
    const std::string error { onSave ? onSave(name) : std::string() };

    if (!error.empty())
    {
        m_error.setText(error);
        m_error.setVisible(true);
        return;
    }

    m_name.editor.setKeyboardFocus(false);
    setMapped(false);
}

/* ------------------------------------------ ToolWindow ----------------------------------------- */

ToolWindow::ToolWindow(const std::string &title, int width, int height) noexcept
{
    // While one of the app's windows is in use, the engine keeps its small buffer
    onStatesChanged.subscribe(this, [this](const auto&){ Session::SetWindowActive(this, mapped() && states().has(CZWinActivated)); });
    onMappedChanged.subscribe(this, [this]{ Session::SetWindowActive(this, mapped() && states().has(CZWinActivated)); });

    setColor(WindowBackground);
    layout().setFlexDirection(YGFlexDirectionColumn);
    layout().setWidth(float(width));
    layout().setHeight(float(height));
    setMinSize(SkISize::Make(320, 160));

    titleBar.userCaps.add(UCWindowMove);
    titleBar.layout().setFlexDirection(YGFlexDirectionRow);
    titleBar.layout().setHeight(TitleBarHeight);
    titleBar.layout().setFlexShrink(0.f);
    titleBar.layout().setAlignItems(YGAlignCenter);
    titleBar.layout().setPadding(YGEdgeHorizontal, 10.f);
    titleBar.layout().setGap(YGGutterColumn, 8.f);
    windowButtons.layout().setFlexShrink(0.f);
    titleBox.layout().setFlex(1.f);
    titleBox.layout().setMinWidth(0.f);
    titleBox.layout().setJustifyContent(YGJustifyCenter);
    titleText.setFontSize(13.f);
    titleText.setTextColor(0xFFDCDCDC);
    titleText.setTruncates(true);
    titleText.layout().setFlexShrink(1.f);
    titleRight.layout().setFlexShrink(0.f);
    titleRight.layout().setWidth(3 * AKTheme::WindowButtonSize.width() + 2 * AKTheme::WindowButtonGap);

    // The title and the spaces around it take no input: a drag anywhere on the bar moves the window
    titleBox.setPassive();
    titleText.setPassive();
    titleRight.setPassive();
    titleLine.layout().setHeight(1.f);
    titleLine.layout().setFlexShrink(0.f);
    body.layout().setFlex(1.f);
    body.layout().setMinHeight(0.f);
    setWindowTitle(title);
}

ToolWindow::~ToolWindow() noexcept
{
    Session::SetWindowActive(this, false);
}

void ToolWindow::present() noexcept
{
    if (mapped())
        activate();
    else
        setMapped(true);
}

bool ToolWindow::typing() noexcept
{
    return dynamic_cast<AKCoreTextEditor*>(scene().keyboardFocus()) != nullptr;
}

void ToolWindow::setWindowTitle(const std::string &title) noexcept
{
    titleText.setText(title);
    setTitle(title);
}

/* ------------------------------------------ PickerList ----------------------------------------- */

PickerList::PickerList(AKNode *parent) noexcept : AKCanvas(parent)
{
    layout().setFlex(1.f);
    layout().setMinHeight(0.f);
}

void PickerList::setRows(std::vector<const PluginInfo*> rows, const std::string &emptyText) noexcept
{
    m_rows = std::move(rows);
    m_emptyText = emptyText;
    m_scroll = 0.f;
    m_hover = -1;
    redraw();
}

int PickerList::rowAt(float y) const noexcept
{
    const int row { int(std::floor((y + m_scroll) / RowHeight)) };
    return row >= 0 && row < int(m_rows.size()) ? row : -1;
}

void PickerList::draw(SkCanvas &c, const SkSize &s)
{
    const SkFont font { Font(12.5f) }, small { Font(11.f) };

    if (m_rows.empty())
    {
        DrawText(c, m_emptyText, s.width() * 0.5f, 40.f, font, TextTertiary, Align::Center);
        return;
    }

    // The scroll is kept in range here: the size is only known now
    m_scroll = std::clamp(m_scroll, 0.f, std::max(0.f, float(m_rows.size()) * RowHeight - s.height()));

    for (int i = std::max(0, int(m_scroll / RowHeight)); i < int(m_rows.size()); i++)
    {
        const float y { float(i) * RowHeight - m_scroll };

        if (y > s.height())
            break;

        if (i == m_hover)
            FillRRect(c, SkRect::MakeXYWH(6.f, y + 1.f, s.width() - 12.f, RowHeight - 2.f), 5.f, RowHover);

        const PluginInfo &p { *m_rows[size_t(i)] };
        const float vendorWidth { std::min(TextWidth(p.vendor, small), s.width() * 0.4f) };
        DrawText(c, Elide(p.name, font, s.width() - vendorWidth - 44.f), 16.f, CenterBaseline(font, y, RowHeight), font, Text);
        DrawText(c, Elide(p.vendor, small, s.width() * 0.4f), s.width() - 16.f, CenterBaseline(small, y, RowHeight), small, TextTertiary, Align::Right);
    }
}

void PickerList::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT || e.pressed)
        return;

    // On release, so the window that closes doesn't leave a press without its release
    if (const int row { rowAt(pointerPos().y()) }; row >= 0 && onPick)
        onPick(*m_rows[size_t(row)]);
}

void PickerList::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);

    if (const int row { rowAt(pointerPos().y()) }; row != m_hover)
    {
        m_hover = row;
        redraw();
    }
}

void PickerList::pointerLeaveEvent(const CZPointerLeaveEvent &e)
{
    AKCanvas::pointerLeaveEvent(e);

    if (m_hover != -1)
    {
        m_hover = -1;
        redraw();
    }
}

void PickerList::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    AKCanvas::pointerScrollEvent(e);
    m_scroll = std::max(0.f, m_scroll + ScrollDelta(e));
    m_hover = rowAt(pointerPos().y());
    redraw();
}

/* ----------------------------------------- PluginPicker ---------------------------------------- */

PluginPicker::PluginPicker() noexcept : ToolWindow("Audio FX", 440, 520)
{
    m_searchBox.layout().setPadding(YGEdgeAll, 10.f);
    m_searchBox.layout().setFlexShrink(0.f);
    m_search.layout().setFlex(1.f);
    m_search.onTextChanged.subscribe(this, [this](const std::string &){ filter(); });
    m_search.onCancel.subscribe(this, [this]{ setMapped(false); });
    m_search.onSubmit.subscribe(this, [this](const std::string &){
        if (const PluginInfo *first { m_list.first() }; first && m_list.onPick)
            m_list.onPick(*first);
    });

    m_list.onPick = [this](const PluginInfo &info){
        // A copy: the list may change while the plug-in loads
        const PluginInfo picked { info };
        const auto onPick { m_onPick };
        setMapped(false);

        if (onPick)
            onPick(picked);
    };
}

void PluginPicker::setPlugins(const std::vector<PluginInfo> *plugins, bool scanning) noexcept
{
    m_plugins = plugins;
    m_scanning = scanning;
    filter();
}

void PluginPicker::open(std::function<void(const PluginInfo&)> onPick) noexcept
{
    m_onPick = std::move(onPick);
    m_search.setText("");
    filter();
    present();
    m_search.focus();
}

void PluginPicker::filter() noexcept
{
    std::vector<const PluginInfo*> rows;
    const std::string query { Lower(m_search.text()) };

    if (m_plugins)
        for (const PluginInfo &p : *m_plugins)
            if (p.effect() && (query.empty() || Lower(p.name).find(query) != std::string::npos || Lower(p.vendor).find(query) != std::string::npos))
                rows.emplace_back(&p);

    m_list.setRows(std::move(rows), m_scanning ? "Looking for plug-ins…" : query.empty() ? "No CLAP audio effects are installed" : "No plug-in matches");
}

/* ------------------------------------------ ParamList ------------------------------------------ */

ParamList::ParamList(std::shared_ptr<ParamSource> plugin, AKNode *parent) noexcept : AKCanvas(parent), m_plugin(std::move(plugin))
{
    layout().setFlex(1.f);
    layout().setMinHeight(0.f);
    rebuild();
}

void ParamList::rebuild() noexcept
{
    m_rows.clear();
    m_dragging = -1;
    float y { 6.f };
    std::string module;

    if (m_plugin)
        for (size_t i = 0; i < m_plugin->params().size(); i++)
        {
            const PluginParam &p { m_plugin->params()[i] };

            if (p.hidden)
                continue;

            // A title whenever the group changes
            if (p.module != module)
            {
                module = p.module;

                if (!module.empty())
                {
                    Row header;
                    header.header = true;
                    header.title = module;
                    std::replace(header.title.begin(), header.title.end(), '/', ' ');
                    header.y = y;
                    m_rows.emplace_back(std::move(header));
                    y += HeaderHeight;
                }
            }

            Row row;
            row.param = i;
            row.y = y;
            row.value = m_plugin->paramValue(i);
            m_rows.emplace_back(std::move(row));
            y += RowHeight;
        }

    m_contentHeight = y + 6.f;
    redraw();
}

void ParamList::refresh() noexcept
{
    if (!m_plugin)
        return;

    const uint64_t now { CZTime::Ms() };
    const float height { size().height() };
    bool changed { false };

    for (Row &row : m_rows)
    {
        // Only what's in view, and not what was just moved here (it reaches the plug-in a block later)
        if (row.header || row.y - m_scroll > height || row.y + RowHeight - m_scroll < 0.f || now - row.editedMs < 250)
            continue;

        if (const double value { m_plugin->paramValue(row.param) }; value != row.value)
        {
            row.value = value;
            changed = true;
        }
    }

    if (changed)
        redraw();
}

SkRect ParamList::sliderRect(const Row &row, float width) const noexcept
{
    const float left { std::min(180.f, width * 0.36f) }, right { width - std::min(110.f, width * 0.26f) };
    return SkRect::MakeLTRB(left, row.y - m_scroll, std::max(right, left + 20.f), row.y - m_scroll + RowHeight);
}

int ParamList::rowAt(float y) const noexcept
{
    for (size_t i = 0; i < m_rows.size(); i++)
        if (!m_rows[i].header && y + m_scroll >= m_rows[i].y && y + m_scroll < m_rows[i].y + RowHeight)
            return int(i);

    return -1;
}

void ParamList::draw(SkCanvas &c, const SkSize &s)
{
    m_scroll = std::clamp(m_scroll, 0.f, std::max(0.f, m_contentHeight - s.height()));
    const SkFont font { Font(12.f) }, title { Font(11.f, Weight::Semibold) };

    if (m_rows.empty())
    {
        DrawText(c, "This plug-in has no parameters", s.width() * 0.5f, 40.f, font, TextTertiary, Align::Center);
        return;
    }

    for (const Row &row : m_rows)
    {
        const float y { row.y - m_scroll };

        if (y > s.height())
            break;

        if (y + RowHeight < 0.f)
            continue;

        if (row.header)
        {
            DrawText(c, Elide(row.title, title, s.width() - 28.f), 14.f, CenterBaseline(title, y + 4.f, HeaderHeight - 4.f), title, TextSecondary);
            continue;
        }

        const PluginParam &p { m_plugin->params()[row.param] };
        const SkRect slider { sliderRect(row, s.width()) };
        const float cy { slider.centerY() };
        const double range { p.max - p.min };
        const float t { range > 0.0 ? float(std::clamp((row.value - p.min) / range, 0.0, 1.0)) : 0.f };
        const float x { slider.left() + 7.f + (slider.width() - 14.f) * t };

        DrawText(c, Elide(p.name, font, slider.left() - 26.f), 14.f, CenterBaseline(font, y, RowHeight), font, p.readOnly ? TextTertiary : Text);
        FillRRect(c, SkRect::MakeLTRB(slider.left(), cy - 2.f, slider.right(), cy + 2.f), 2.f, SliderGroove);
        FillRRect(c, SkRect::MakeLTRB(slider.left(), cy - 2.f, x, cy + 2.f), 2.f, p.readOnly ? 0xFF5A6B80 : SliderFill);

        // Read-only values (meters, mostly) have no handle to grab
        if (!p.readOnly)
        {
            SkPaint knob;
            knob.setAntiAlias(true);
            knob.setColor(0x60000000);
            c.drawCircle(x, cy + 0.5f, 7.f, knob);
            knob.setColor(0xFFD9D9D9);
            c.drawCircle(x, cy, 6.f, knob);
        }

        DrawText(c, Elide(m_plugin->paramText(row.param, row.value), font, s.width() - slider.right() - 22.f), s.width() - 14.f,
                 CenterBaseline(font, y, RowHeight), font, TextSecondary, Align::Right);
    }
}

void ParamList::setFromPointer(Row &row) noexcept
{
    const PluginParam &p { m_plugin->params()[row.param] };
    const SkRect slider { sliderRect(row, size().width()) };
    const double t { std::clamp(double(pointerPos().x() - slider.left() - 7.f) / std::max(1.0, double(slider.width() - 14.f)), 0.0, 1.0) };
    double value { p.min + (p.max - p.min) * t };

    if (p.stepped)
        value = std::round(value);

    if (value == row.value)
        return;

    row.value = value;
    row.editedMs = CZTime::Ms();
    m_plugin->setParam(row.param, value);

    if (onEdit)
        onEdit(Edit::Value, p, value);

    redraw();
}

void ParamList::pointerButtonEvent(const CZPointerButtonEvent &e)
{
    AKCanvas::pointerButtonEvent(e);

    if (e.button != BTN_LEFT)
        return;

    if (!e.pressed)
    {
        if (m_dragging >= 0 && m_dragging < int(m_rows.size()) && onEdit)
            onEdit(Edit::End, m_plugin->params()[m_rows[size_t(m_dragging)].param], m_rows[size_t(m_dragging)].value);

        m_dragging = -1;
        grabPointer(false);
        return;
    }

    const SkPoint pos { pointerPos() };
    const int index { rowAt(pos.y()) };

    if (index < 0)
        return;

    Row &row { m_rows[size_t(index)] };
    const PluginParam &p { m_plugin->params()[row.param] };
    const SkRect slider { sliderRect(row, size().width()) };

    if (p.readOnly || pos.x() < slider.left() - 8.f || pos.x() > slider.right() + 8.f)
        return;

    // A double click (or Alt) goes back to the default, a click on an on/off switches it
    if (doubleClick() || Alt() || (p.stepped && p.max - p.min == 1.0))
    {
        const double value { p.stepped && p.max - p.min == 1.0 && !Alt() ? (row.value > p.min ? p.min : p.max) : p.def };
        row.value = value;
        row.editedMs = CZTime::Ms();
        m_plugin->setParam(row.param, value);

        if (onEdit)
            onEdit(Edit::Value, p, value);

        redraw();
        return;
    }

    m_dragging = index;
    grabPointer(true);

    if (onEdit)
        onEdit(Edit::Begin, p, row.value);

    setFromPointer(row);
}

void ParamList::pointerMoveEvent(const CZPointerMoveEvent &e)
{
    AKCanvas::pointerMoveEvent(e);

    if (m_dragging >= 0 && m_dragging < int(m_rows.size()))
        setFromPointer(m_rows[size_t(m_dragging)]);
}

void ParamList::pointerScrollEvent(const CZPointerScrollEvent &e)
{
    AKCanvas::pointerScrollEvent(e);

    if (m_dragging >= 0)
        return;

    m_scroll = std::max(0.f, m_scroll + ScrollDelta(e));
    redraw();
}

/* ----------------------------------------- PluginWindow ---------------------------------------- */

static std::shared_ptr<ParamSource> InstanceOf(Session &session, uint64_t trackId, uint64_t slotId) noexcept
{
    if (slotId == 0)
    {
        const Track *t { session.project.track(trackId) };
        return t && t->instrumentTrack() ? t->instrument.instance : nullptr;
    }

    const PluginSlot *slot { session.project.plugin(trackId, slotId) };
    return slot ? slot->instance : nullptr;
}

PluginWindow::PluginWindow(Session &session, uint64_t trackId, uint64_t slotId) noexcept :
    ToolWindow("", 500, 400),
    m_session(session),
    m_trackId(trackId),
    m_slotId(slotId),
    m_plugin(InstanceOf(session, trackId, slotId)),
    m_list(m_plugin, &body)
{
    m_bar.layout().setFlexDirection(YGFlexDirectionRow);
    m_bar.layout().setAlignItems(YGAlignCenter);
    m_bar.layout().setHeight(34.f);
    m_bar.layout().setFlexShrink(0.f);
    m_bar.layout().setPadding(YGEdgeHorizontal, 10.f);
    m_bypass.layout().setWidth(64.f);
    m_bypass.layout().setHeight(20.f);
    m_bypass.setFont(11.5f, Weight::Regular);
    m_bypass.setColors(PaneBarButton, SoloOn);
    m_barSpacer.layout().setFlex(1.f);

    // Logic's Settings: ‹ › step through the saved ones, the popup has the rest
    for (Button *b : { &m_prev, &m_next })
    {
        b->layout().setWidth(20.f);
        b->layout().setHeight(20.f);
        b->setFont(14.f, Weight::Regular);
        b->setColors(PaneBarButton, Accent);
    }

    m_prev.layout().setMargin(YGEdgeLeft, 10.f);
    m_prev.setJoin(true, false);
    m_next.setJoin(false, true);
    m_prev.onClick.subscribe(this, [this]{ stepSetting(-1); });
    m_next.onClick.subscribe(this, [this]{ stepSetting(1); });
    m_setting.layout().setWidth(160.f);
    m_setting.layout().setMinWidth(70.f);
    m_setting.layout().setFlexShrink(1.f);
    m_setting.layout().setHeight(20.f);
    m_setting.layout().setMargin(YGEdgeLeft, 6.f);
    m_setting.setFont(11.5f, Weight::Regular);
    m_setting.setColors(PaneBarButton, Accent);
    m_setting.setMenu([this](const CZPointerButtonEvent &){ showSettingsMenu(); });
    m_setting.onClick.subscribe(this, [this]{ showSettingsMenu(); });
    m_anchor.layout().setPositionType(YGPositionTypeAbsolute);
    m_timer.setCallback([this](CZTimer*){
        if (auto fn { std::move(m_pending) })
        {
            m_pending = {};
            fn();
        }
    });

    m_count.setFontSize(11.f);
    m_count.setTextColor(TextTertiary);
    m_barLine.layout().setHeight(1.f);
    m_barLine.layout().setFlexShrink(0.f);

    // Its parameters moved here: automation records them
    m_list.onEdit = [this](ParamList::Edit edit, const PluginParam &p, double value){
        const AutoTarget target { AutoTarget::Kind::Plugin, m_slotId, p.id };

        if (edit != ParamList::Edit::Value)
            m_session.touchControl(m_trackId, target, edit == ParamList::Edit::Begin);
        else if (m_session.project.controlMoved)
            m_session.project.controlMoved(m_trackId, target, p.max > p.min ? float(std::clamp((value - p.min) / (p.max - p.min), 0.0, 1.0)) : 0.f);
    };

    m_bypass.onClick.subscribe(this, [this]{
        if (const PluginSlot *slot { m_session.project.plugin(m_trackId, m_slotId) })
            m_session.project.setPluginBypass(m_trackId, m_slotId, !slot->bypass);
    });

    m_session.project.onChanged.subscribe(this, [this](uint32_t changes){
        if (changes & (Project::Plugins | Project::Structure))
            sync();
    });

    // A few times a second: the plug-in may move its own parameters, or change the list of them
    m_session.onTick.subscribe(this, [this]{
        // The keyboard is the window's whenever nothing in it has it (a plug-in without an
        // interface of its own, or after its interface let it go): the app's keys still work
        if (mapped() && !scene().keyboardFocus())
            setKeyboardFocus(true);

        if (!m_plugin || !mapped() || ++m_ticks % 5)
            return;

        if (m_generation != m_plugin->paramsGeneration())
        {
            m_generation = m_plugin->paramsGeneration();
            m_list.rebuild();
        }
        else
            m_list.refresh();
    });

    if (m_plugin)
        m_generation = m_plugin->paramsGeneration();

    // Like Logic's View menu: the plug-in's own interface, or its parameters drawn by Levels Pro
    m_controls.layout().setWidth(72.f);
    m_controls.layout().setHeight(20.f);
    m_controls.layout().setMargin(YGEdgeLeft, 10.f);
    m_controls.setFont(11.5f, Weight::Regular);
    m_controls.setColors(PaneBarButton, Accent);
    m_controls.onClick.subscribe(this, [this]{ showEditor(!m_editor.visible()); });
    m_editor.layout().setFlex(1.f);
    m_editor.layout().setMinHeight(0.f);

    // As tall as its parameters, up to a point: past it they scroll
    layout().setHeight(std::clamp(TitleBarHeight + 36.f + m_list.contentHeight(), 220.f, 660.f));
    setKeyboardFocusable(true);
    showEditor(createEditor());
    sync();

    if (!scene().keyboardFocus()) // The plug-in's interface may have taken it
        setKeyboardFocus(true);
}

PluginWindow::~PluginWindow() noexcept
{
    destroyEditor();
}

bool PluginWindow::createEditor() noexcept
{
    // An effect's slot holds the plug-in itself; an instrument's, the instrument playing it
    auto plugin { std::dynamic_pointer_cast<PluginInstance>(m_plugin) };

    if (!plugin)
        if (const auto instrument { std::dynamic_pointer_cast<Instrument>(m_plugin) })
            plugin = instrument->plugin();

    m_controls.setVisible(false);

    if (!plugin)
        return false;

    const auto *ui { static_cast<const clap_plugin_kay_ui_t*>(plugin->extension(CLAP_EXT_KAY_UI)) };

    // Built with another Kay, its nodes wouldn't be ours: its parameters are shown instead
    if (!ui || !ui->create || !ui->destroy || !clap_kay_ui_compatible(CZ_KAY_VERSION, ui->kay_version))
        return false;

    plugin->onResizeRequest = [this](uint32_t width, uint32_t height) {
        if (!m_kayUi || !m_editor.visible())
            return false;

        fitEditor(width, height, m_kayUi->can_resize && m_kayUi->can_resize(m_editorPlugin->clap()));
        return true;
    };

    m_editorPlugin = plugin;
    m_kayUi = ui;

    if (!ui->create(plugin->clap(), &m_editor))
    {
        plugin->onResizeRequest = nullptr;
        m_editorPlugin.reset();
        m_kayUi = nullptr;
        return false;
    }

    m_controls.setVisible(true);
    return true;
}

void PluginWindow::destroyEditor() noexcept
{
    if (!m_editorPlugin)
        return;

    m_kayUi->destroy(m_editorPlugin->clap());
    m_editorPlugin->onResizeRequest = nullptr;
    m_editorPlugin.reset();
    m_kayUi = nullptr;
    m_controls.setVisible(false);
}

void PluginWindow::showEditor(bool show) noexcept
{
    show = show && m_kayUi;
    m_editor.setVisible(show);
    m_list.setVisible(!show);
    m_controls.setOn(!show);

    if (!show)
    {
        // The parameters' own size, any size
        setMinSize(SkISize::Make(320, 160));
        setMaxSize(SkISize::Make(0, 0));
        layout().setWidth(500.f);
        layout().setHeight(std::clamp(TitleBarHeight + 36.f + m_list.contentHeight(), 220.f, 660.f));
        return;
    }

    uint32_t width { 400 }, height { 300 };

    if (m_kayUi->get_size)
        m_kayUi->get_size(m_editorPlugin->clap(), &width, &height);

    fitEditor(width, height, m_kayUi->can_resize && m_kayUi->can_resize(m_editorPlugin->clap()));
}

void PluginWindow::fitEditor(uint32_t width, uint32_t height, bool resizable) noexcept
{
    // The plug-in's area, with the title bar and Levels Pro's bar (and their lines) above it
    const int w { std::max(int(std::min(width, 4096u)), 320) };
    const int h { int(std::min(height, 4096u)) + int(TitleBarHeight) + 36 };
    layout().setWidth(float(w));
    layout().setHeight(float(h));
    setMinSize(resizable ? SkISize::Make(320, 160) : SkISize::Make(w, h));
    setMaxSize(resizable ? SkISize::Make(0, 0) : SkISize::Make(w, h));
}

void PluginWindow::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    ToolWindow::keyboardKeyEvent(e);

    if (!onOtherKey)
        return;

    AKNode *focus { scene().keyboardFocus() };

    // Typing in a text field (the plug-in's, say): the keys are its own
    if (dynamic_cast<AKCoreTextEditor*>(focus))
        return;

    // The plug-in's interface keeps the keys it edits with while it has the keyboard (Delete
    // removes an EQ's band, not the selected region)
    if (focus && (focus == &m_editor || focus->isSubchildOf(&m_editor)))
    {
        switch (e.code)
        {
        case KEY_BACKSPACE: case KEY_DELETE: case KEY_ESC: case KEY_TAB:
        case KEY_UP: case KEY_DOWN: case KEY_LEFT: case KEY_RIGHT:
            return;
        default:
            break;
        }
    }

    onOtherKey(e);
}

void PluginWindow::sync() noexcept
{
    const Track *track { m_session.project.track(m_trackId) };

    if (m_slotId == 0)
    {
        // An instrument: its patch may have been changed (a new instance)
        if (!track || !track->instrumentTrack())
            return;

        if (auto now { InstanceOf(m_session, m_trackId, 0) }; now != m_plugin)
        {
            const bool controlsChosen { m_kayUi && !m_editor.visible() }; // [Controls] was on: it stays
            destroyEditor();
            m_plugin = now;
            m_generation = m_plugin ? m_plugin->paramsGeneration() : 0;
            m_list.setSource(m_plugin);
            showEditor(createEditor() && !controlsChosen);
        }

        const InstrumentSlot &slot { track->instrument };
        setWindowTitle((slot.patch.empty() ? slot.name : slot.name + ": " + slot.patch) + " - " + track->name);
        m_bypass.setVisible(false);
    }
    else
    {
        const PluginSlot *slot { m_session.project.plugin(m_trackId, m_slotId) };

        if (!slot)
            return;

        setWindowTitle(slot->name + " - " + (m_trackId == 0 ? "Stereo Out" : track ? track->name : ""));
        m_bypass.setOn(slot->bypass);
    }

    size_t shown { 0 };

    if (m_plugin)
        for (const auto &p : m_plugin->params())
            shown += !p.hidden;

    m_count.setText(std::to_string(shown) + (shown == 1 ? " parameter" : " parameters"));
    syncSetting();
}

/* ------------------------------------------- Settings ------------------------------------------ */

// Copy Setting / Paste Setting: between windows of the same plug-in
static struct { std::string id; std::vector<uint8_t> state; } SettingClipboard;

void PluginWindow::later(std::function<void()> fn) noexcept
{
    m_pending = std::move(fn);
    m_timer.start(0);
}

void PluginWindow::syncSetting() noexcept
{
    const std::string id { m_session.project.settingsIdOf(m_trackId, m_slotId) };

    // Another plug-in (or instrument) in the slot: its settings start over
    if (id != m_settingsId)
    {
        m_settingsId = id;
        m_settingName = "Default";
        m_settingPath.clear();
    }

    const bool has { !id.empty() };
    m_prev.setVisible(has);
    m_next.setVisible(has);
    m_setting.setVisible(has);
    m_setting.setLabel(m_settingName);
}

void PluginWindow::loadSetting(const std::string &name, const std::filesystem::path &path) noexcept
{
    std::vector<uint8_t> state;
    std::string error;

    if (!Presets::ReadPluginSetting(path, state, error) || !m_session.project.loadPluginState(m_trackId, m_slotId, state))
        return;

    m_settingName = name;
    m_settingPath = path.filename() == "#default.json" ? std::filesystem::path() : path;
    m_list.refresh();
    syncSetting();
}

void PluginWindow::stepSetting(int delta) noexcept
{
    const auto list { Presets::PluginSettings(m_settingsId) };

    if (list.empty())
        return;

    int index { -1 };

    for (size_t i = 0; i < list.size(); i++)
        if (list[i].path == m_settingPath)
            index = int(i);

    if (index < 0)
        index = delta > 0 ? 0 : int(list.size()) - 1;
    else
        index = (index + delta + int(list.size())) % int(list.size());

    loadSetting(list[size_t(index)].name, list[size_t(index)].path);
}

void PluginWindow::saveSettingAs() noexcept
{
    if (!m_nameDialog)
    {
        m_nameDialog = std::make_unique<NameDialog>();
        m_nameDialog->setParentToplevel(this);
    }

    const std::string id { m_settingsId };
    m_nameDialog->open("Save Setting As", "Name of the setting:", m_settingPath.empty() ? std::string() : m_settingName,
                       [this, id](const std::string &name) -> std::string {
        if (id != m_settingsId)
            return "The plug-in was changed";

        std::string error;
        std::filesystem::path saved;

        if (!Presets::SavePluginSetting(id, name, m_session.project.pluginState(m_trackId, m_slotId), error, &saved))
            return error.empty() ? "Couldn't save the setting" : error;

        m_settingName = name;
        m_settingPath = saved;
        syncSetting();
        return {};
    });
}

void PluginWindow::showSettingsMenu() noexcept
{
    if (m_settingsId.empty())
        return;

    // Below the popup, in the window's coordinates
    const SkIRect button { m_setting.worldRect() };
    const SkIRect rect { SkIRect::MakeXYWH(button.x() - worldRect().x(), button.y() - worldRect().y(), button.width(), button.height()) };

    if (!m_menuGuard.open(rect))
        return;

    const auto list { Presets::PluginSettings(m_settingsId) };
    const std::string id { m_settingsId };
    const bool user { !m_settingPath.empty() };
    std::error_code ec;
    const bool hasDefault { std::filesystem::exists(Presets::DefaultPluginSetting(id), ec) };

    m_menu.clear();

    const auto add = [this](const std::string &title, std::function<void()> run, bool enabled = true, bool checked = false) {
        m_menu.addAction(title, [this, run]{ later(run); }, enabled).setChecked(checked);
    };

    add("Next Setting", [this]{ stepSetting(1); }, !list.empty());
    add("Previous Setting", [this]{ stepSetting(-1); }, !list.empty());
    m_menu.addDivider();
    add("Copy Setting", [this, id]{ SettingClipboard = { id, m_session.project.pluginState(m_trackId, m_slotId) }; });
    add("Paste Setting", [this]{
        if (SettingClipboard.id == m_settingsId && m_session.project.loadPluginState(m_trackId, m_slotId, SettingClipboard.state))
        {
            m_list.refresh();
            syncSetting();
        }
    }, SettingClipboard.id == id && !SettingClipboard.state.empty());
    m_menu.addDivider();
    add("Save Setting", [this, id]{
        std::string error;

        if (m_settingPath.empty() || id != m_settingsId)
            saveSettingAs();
        else
            Presets::SavePluginSetting(id, m_settingName, m_session.project.pluginState(m_trackId, m_slotId), error);
    }, user);
    add("Save Setting As\u2026", [this]{ saveSettingAs(); });
    add("Delete Setting", [this]{
        std::string error;

        if (!m_settingPath.empty() && Presets::Delete(m_settingPath, error))
        {
            m_settingName = "Default";
            m_settingPath.clear();
            syncSetting();
        }
    }, user);
    m_menu.addDivider();
    add("Save Setting as Default", [this, id]{
        std::string error;
        Presets::SavePluginSetting(id, "#default", m_session.project.pluginState(m_trackId, m_slotId), error);
    }, !id.starts_with("levels.")); // Built-in instruments start from the patch chosen
    add("Recall Default Setting", [this, id]{ loadSetting("Default", Presets::DefaultPluginSetting(id)); }, hasDefault);

    if (!list.empty())
    {
        m_menu.addDivider();

        for (const auto &item : list)
        {
            const std::string name { item.name };
            const std::filesystem::path path { item.path };
            add(name, [this, name, path]{ loadSetting(name, path); }, true, path == m_settingPath);
        }
    }

    // On the next turn of the loop, after the press
    later([this, rect]{
        m_menu.popup(m_anchor);
        m_menu.setAnchorRect(rect);
    });
}

}
