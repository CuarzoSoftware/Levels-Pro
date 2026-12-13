#include <UI/Widgets/Controls.h>
#include <UI/Tools.h>
#include <CZ/Marco/Roles/MHelpTag.h>
#include <UI/Theme.h>
#include <UI/Widgets/Canvas.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Marco/MScreen.h>
#include <CZ/Ream/RCore.h>
#include <CZ/Ream/RDevice.h>
#include <CZ/Ream/RImage.h>
#include <CZ/Core/Events/CZKeyboardKeyEvent.h>
#include <CZ/skia/core/SkBitmap.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkRRect.h>
#include <linux/input-event-codes.h>
#include <drm_fourcc.h>
#include <array>
#include <map>

using namespace LV;
using namespace CZ;
using namespace LV::Theme;

static const ToolInfo Infos[ToolCount] {
    { "Pointer Tool", "T", KEY_T, false, "Selects, moves, copies (Option), resizes (lower corners) and loops (upper right corner) regions." },
    { "Pencil Tool", "P", KEY_P, false, "Click a software instrument track's lane to add an empty MIDI region. Works as the Pointer on regions." },
    { "Eraser Tool", "E", KEY_E, false, "Click a region to delete it, and all the selected regions if it's one of them." },
    { "Text Tool", "⇧T", KEY_T, true, "Click a region to rename it." },
    { "Scissors Tool", "I", KEY_I, false, "Click a region to split it there (all the selected ones, if it's one of them). Option: into equal parts." },
    { "Join Tool", "J", KEY_J, false, "Click a selected region to join the selected regions of each track into one." },
    { "Solo Tool", "S", KEY_S, false, "Press and hold a region to hear it alone, from where it's pressed." },
    { "Mute Tool", "M", KEY_M, false, "Click a region to mute or unmute it (and the selected ones, if it's one of them)." },
    { "Zoom Tool", "Y", KEY_Y, false, "Drag over what to zoom in to. Click to zoom back out." },
    { "Fade Tool", "A", KEY_A, false, "Drag over the start or end of an audio region to fade it, or across two regions to crossfade them. Drag a fade to bend it, Option-click it to remove it." },
    { "Gain Tool", "G", KEY_G, false, "Drag an audio region up or down to change its gain. Option-click returns it to 0 dB." },
    { "Automation Select Tool", "U", KEY_U, false, "Drag over automation to select its points; click a line to select it." },
    { "Automation Curve Tool", "W", KEY_W, false, "Drag an automation line to bend it. Option-click it to make it stepped, or back." },
    { "Marquee Tool", "R", KEY_R, false, "Drag across tracks to select a range of time. Delete removes it, the Pointer splits the regions at its edges." },
    { "Flex Tool", "X", KEY_X, false, "Drag an audio region's waveform to stretch it with a flex marker, without showing Flex first (Flex goes on for its track). "
                                     "Upper half: a marker on the transient there; lower half: markers on it and the transients around it." },
    { "Slip Tool", "", 0, false, "Drag a region to move what it plays inside it, without moving the region." },
    { "Rotate Tool", "", 0, false, "Drag a MIDI region to move its notes inside it: what goes past one end comes back at the other." },
};

const ToolInfo &LV::Info(Tool tool) noexcept
{
    return Infos[std::clamp(int(tool), 0, ToolCount - 1)];
}

Tool LV::ToolForKey(uint32_t code, bool shift) noexcept
{
    for (int i = 0; i < ToolCount; i++)
        if (Infos[i].code == code && Infos[i].shift == shift)
            return Tool(i);

    return Tool::Count;
}

/* -------------------------------------------- Icons -------------------------------------------- */

namespace
{

// Draws a glyph twice: a dark outline, then white over it
struct Pen
{
    SkCanvas &c;
    bool outline;

    SkPaint paint(SkPaint::Style style, float width) const
    {
        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(outline ? 0xE6000000 : SK_ColorWHITE);
        p.setStyle(outline ? SkPaint::kStrokeAndFill_Style : style);
        p.setStrokeWidth(outline ? width + 2.2f : width);
        p.setStrokeCap(SkPaint::kRound_Cap);
        p.setStrokeJoin(SkPaint::kRound_Join);
        return p;
    }

    void fill(const SkPath &path) const { c.drawPath(path, paint(SkPaint::kFill_Style, 0.f)); }
    void stroke(const SkPath &path, float width) const
    {
        SkPaint p { paint(SkPaint::kStroke_Style, width) };
        p.setStyle(SkPaint::kStroke_Style);
        c.drawPath(path, p);
    }
    void line(float x0, float y0, float x1, float y1, float width) const
    {
        SkPaint p { paint(SkPaint::kStroke_Style, width) };
        p.setStyle(SkPaint::kStroke_Style);
        c.drawLine(x0, y0, x1, y1, p);
    }
    void circle(float x, float y, float r, float width) const
    {
        SkPaint p { paint(SkPaint::kStroke_Style, width) };
        p.setStyle(SkPaint::kStroke_Style);
        c.drawCircle(x, y, r, p);
    }
    void dot(float x, float y, float r) const { c.drawCircle(x, y, r, paint(SkPaint::kFill_Style, 0.f)); }
    // A dark detail drawn over the white
    void detail(float x0, float y0, float x1, float y1, float width) const
    {
        if (outline)
            return;

        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(0xFF2A2A2A);
        p.setStrokeWidth(width);
        p.setStrokeCap(SkPaint::kRound_Cap);
        c.drawLine(x0, y0, x1, y1, p);
    }
    void letter(const char *text, float x, float y, float size) const
    {
        SkFont font { Font(size, Weight::Bold) };

        if (outline)
        {
            SkPaint p;
            p.setAntiAlias(true);
            p.setColor(0xE6000000);
            p.setStyle(SkPaint::kStrokeAndFill_Style);
            p.setStrokeWidth(2.4f);
            p.setStrokeJoin(SkPaint::kRound_Join);
            c.drawSimpleText(text, strlen(text), SkTextEncoding::kUTF8, x - TextWidth(text, font) / 2.f, y, font, p);
        }
        else
            DrawText(c, text, x, y, font, SK_ColorWHITE, Align::Center);
    }
};

SkPath Poly(std::initializer_list<SkPoint> points, bool close = true)
{
    SkPathBuilder b;
    bool first { true };

    for (const SkPoint &p : points)
    {
        if (first)
            b.moveTo(p);
        else
            b.lineTo(p);

        first = false;
    }

    if (close)
        b.close();

    return b.detach();
}

void Arrow(const Pen &pen, float s = 1.f, float dx = 0.f, float dy = 0.f)
{
    const auto P { [s, dx, dy](float x, float y){ return SkPoint::Make(dx + x * s, dy + y * s); } };
    pen.fill(Poly({ P(5, 3), P(5, 19), P(9, 15.5f), P(11.8f, 21), P(14.2f, 19.8f), P(11.5f, 14.5f), P(16.5f, 14.5f) }));
}

// A horizontal two-headed arrow from x0 to x1 at y
void DoubleArrow(const Pen &pen, float x0, float x1, float y)
{
    pen.line(x0 + 1.f, y, x1 - 1.f, y, 1.6f);
    pen.fill(Poly({ { x0, y }, { x0 + 3.5f, y - 3 }, { x0 + 3.5f, y + 3 } }));
    pen.fill(Poly({ { x1, y }, { x1 - 3.5f, y - 3 }, { x1 - 3.5f, y + 3 } }));
}

void ToolGlyph(const Pen &pen, Tool tool)
{
    switch (tool)
    {
    case Tool::Pointer:
        Arrow(pen);
        break;
    case Tool::Pencil:
        pen.fill(Poly({ { 3.5f, 20.5f }, { 5.5f, 14.8f }, { 15.6f, 4.7f }, { 19.3f, 8.4f }, { 9.2f, 18.5f } }));
        pen.detail(5.5f, 14.8f, 9.2f, 18.5f, 1.f);
        pen.detail(13.6f, 6.7f, 17.3f, 10.4f, 1.f);
        break;
    case Tool::Eraser:
        pen.fill(Poly({ { 3.5f, 15.f }, { 12.f, 6.5f }, { 18.5f, 13.f }, { 10.f, 21.5f } }));
        pen.detail(7.6f, 10.9f, 14.1f, 17.4f, 1.2f);
        break;
    case Tool::Text:
        pen.line(12, 4, 12, 20, 1.6f);
        pen.line(9, 4, 15, 4, 1.6f);
        pen.line(9, 20, 15, 20, 1.6f);
        pen.line(10, 12, 14, 12, 1.2f);
        break;
    case Tool::Scissors:
        pen.line(8.8f, 14.f, 16.5f, 3.f, 1.8f);
        pen.line(15.2f, 14.f, 7.5f, 3.f, 1.8f);
        pen.circle(7.f, 17.5f, 3.f, 1.6f);
        pen.circle(17.f, 17.5f, 3.f, 1.6f);
        break;
    case Tool::Join:
    {
        // A tube of glue: its nozzle at the right
        SkPathBuilder body;
        body.addRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(3, 8, 13.5f, 17), 1.5f, 1.5f));
        pen.fill(body.detach());
        pen.fill(Poly({ { 13, 9.5f }, { 16, 11.2f }, { 20.5f, 12.f }, { 20.5f, 13.f }, { 16, 13.8f }, { 13, 15.5f } }));
        pen.detail(5.5f, 8.8f, 5.5f, 16.2f, 1.f);
        break;
    }
    case Tool::Solo:
        Arrow(pen, 0.72f, -1.f, 0.f);
        pen.letter("S", 16.5f, 21.f, 11.f);
        break;
    case Tool::Mute:
        Arrow(pen, 0.72f, -1.f, 0.f);
        pen.letter("M", 16.f, 21.f, 10.5f);
        break;
    case Tool::Zoom:
        pen.circle(10.f, 10.f, 5.8f, 1.8f);
        pen.line(14.4f, 14.4f, 20.f, 20.f, 3.f);
        pen.line(7.5f, 10.f, 12.5f, 10.f, 1.4f);
        pen.line(10.f, 7.5f, 10.f, 12.5f, 1.4f);
        break;
    case Tool::Fade:
    {
        SkPathBuilder b;
        b.moveTo(3, 19);
        b.quadTo(14, 19, 21, 5);
        pen.stroke(b.detach(), 1.8f);
        pen.line(3, 19, 21, 19, 1.2f);
        pen.line(21, 5, 21, 19, 1.2f);
        break;
    }
    case Tool::Gain:
        pen.line(12, 5, 12, 19, 1.6f);
        pen.fill(Poly({ { 12, 2.5f }, { 8.5f, 6.5f }, { 15.5f, 6.5f } }));
        pen.fill(Poly({ { 12, 21.5f }, { 8.5f, 17.5f }, { 15.5f, 17.5f } }));
        pen.line(4, 12, 20, 12, 1.4f);
        break;
    case Tool::AutoSelect:
        Arrow(pen, 0.72f, -1.f, 0.f);
        pen.stroke(Poly({ { 10, 20 }, { 15, 14.5f }, { 21, 17 } }, false), 1.4f);
        pen.dot(10, 20, 1.8f);
        pen.dot(15, 14.5f, 1.8f);
        pen.dot(21, 17, 1.8f);
        break;
    case Tool::AutoCurve:
    {
        SkPathBuilder b;
        b.moveTo(3.5f, 19);
        b.cubicTo(11, 19, 13, 5, 20.5f, 5);
        pen.stroke(b.detach(), 1.6f);
        pen.dot(3.5f, 19, 2.f);
        pen.dot(20.5f, 5, 2.f);
        break;
    }
    case Tool::Marquee:
        pen.line(12, 3, 12, 9.5f, 1.4f);
        pen.line(12, 14.5f, 12, 21, 1.4f);
        pen.line(3, 12, 9.5f, 12, 1.4f);
        pen.line(14.5f, 12, 21, 12, 1.4f);
        break;
    case Tool::Flex:
        // A flex marker (a line with its handle) and the audio squeezed on one side, stretched on the other
        pen.line(12, 6, 12, 21, 1.6f);
        pen.fill(Poly({ { 8.5f, 3.f }, { 15.5f, 3.f }, { 12.f, 7.5f } }));
        pen.fill(Poly({ { 3.f, 9.f }, { 9.5f, 13.5f }, { 3.f, 18.f } }));
        pen.fill(Poly({ { 21.f, 9.f }, { 14.5f, 13.5f }, { 21.f, 18.f } }));
        break;
    case Tool::Slip:
        pen.line(4, 5, 4, 19, 1.6f);
        pen.line(20, 5, 20, 19, 1.6f);
        DoubleArrow(pen, 7, 17, 12);
        break;
    case Tool::Rotate:
    {
        pen.line(4, 5, 4, 19, 1.6f);
        pen.line(20, 5, 20, 19, 1.6f);
        SkPathBuilder b;
        b.addArc(SkRect::MakeLTRB(7.5f, 7.5f, 16.5f, 16.5f), 200.f, 270.f);
        pen.stroke(b.detach(), 1.6f);
        pen.fill(Poly({ { 8.f, 8.5f }, { 8.f, 13.f }, { 12.f, 10.f } }));
        break;
    }
    case Tool::Count:
        break;
    }
}

}

void LV::DrawToolIcon(SkCanvas &c, Tool tool, const SkRect &box)
{
    c.save();
    c.translate(box.x(), box.y());
    c.scale(box.width() / 24.f, box.height() / 24.f);

    for (const bool outline : { true, false })
        ToolGlyph(Pen { c, outline }, tool);

    c.restore();
}

static int DensestScale()
{
    int scale { 1 };

    if (auto app { MApp::Get() })
        for (const MScreen *screen : app->screens())
            scale = std::max(scale, int(screen->props().scale));

    return scale;
}

// A 16 pt menu icon drawn by @p draw (its box in pixels), kept by @p key
static std::shared_ptr<RImage> MenuImage(uint64_t key, const std::function<void(SkCanvas &, float size)> &draw)
{
    static std::map<std::pair<uint64_t, int>, std::shared_ptr<RImage>> cache;
    const int scale { DensestScale() };
    const auto at { std::make_pair(key, scale) };

    if (const auto it { cache.find(at) }; it != cache.end())
        return it->second;

    auto ream { RCore::Get() };

    if (!ream || !ream->mainDevice())
        return {};

    const auto &formats { ream->mainDevice()->textureFormats().formats() };
    const auto format { formats.find(DRM_FORMAT_ABGR8888) }; // RGBA in memory

    if (format == formats.end())
        return {};

    const int size { 16 * scale };
    SkBitmap bitmap;

    if (!bitmap.tryAllocPixels(SkImageInfo::Make(size, size, kRGBA_8888_SkColorType, kPremul_SkAlphaType)))
        return {};

    bitmap.eraseColor(SK_ColorTRANSPARENT);
    {
        SkCanvas c { bitmap };
        draw(c, float(size));
    }

    RPixelBufferInfo info {};
    info.pixels = static_cast<UInt8*>(bitmap.getPixels());
    info.stride = UInt32(bitmap.rowBytes());
    info.format = format->format();
    info.size = SkISize::Make(size, size);
    auto image { RImage::MakeFromPixels(info, *format) };
    cache[at] = image;
    return image;
}

std::shared_ptr<RImage> LV::ToolIconImage(Tool tool)
{
    return MenuImage(uint64_t(tool), [tool](SkCanvas &c, float size){ DrawToolIcon(c, tool, SkRect::MakeWH(size, size)); });
}

std::shared_ptr<RImage> LV::SwatchImage(SkColor color)
{
    return MenuImage((uint64_t(1) << 32) | color, [color](SkCanvas &c, float size){
        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(color);
        c.drawRoundRect(SkRect::MakeLTRB(size * 0.1f, size * 0.1f, size * 0.9f, size * 0.9f), size * 0.18f, size * 0.18f, p);
    });
}

std::shared_ptr<RImage> LV::TrackIconImage(int kind, SkColor color)
{
    return MenuImage((uint64_t(2 + kind) << 32) | color, [kind, color](SkCanvas &c, float size){
        TrackIcon::Draw(c, SkSize::Make(size, size), TrackIcon::Kind(kind), color);
    });
}

/* ------------------------------------------- Cursors ------------------------------------------- */

CZCursorShape LV::ToolCursorShape(Tool tool) noexcept
{
    switch (tool)
    {
    case Tool::Text:    return CZCursorShape::Text;
    case Tool::Marquee: return CZCursorShape::Crosshair;
    case Tool::Zoom:    return CZCursorShape::ZoomIn;
    case Tool::Pencil:
    case Tool::Scissors:
    case Tool::Fade:
    case Tool::AutoCurve: return CZCursorShape::Crosshair;
    case Tool::Eraser:    return CZCursorShape::NotAllowed;
    case Tool::Join:      return CZCursorShape::Copy;
    case Tool::Gain:      return CZCursorShape::ResizeRow;
    case Tool::Slip:
    case Tool::Rotate:
    case Tool::Flex:      return CZCursorShape::ResizeColumn;
    default:              return CZCursorShape::Default;
    }
}

static int ShownImage { -1 };

void LV::ClearCursorImage()
{
#ifdef LV_CURSOR_IMAGE
    if (ShownImage == -1)
        return;

    ShownImage = -1;

    if (auto app { MApp::Get() })
        app->clearCursorImage();
#endif
}

void LV::ShowCursorImage(int id, const std::function<void(SkCanvas &)> &draw, SkIPoint hotspot)
{
#ifdef LV_CURSOR_IMAGE
    auto app { MApp::Get() };

    if (!app || ShownImage == id)
        return;

    ShownImage = id;
    constexpr int Size { 24 };
    const int scale { DensestScale() };
    SkBitmap bitmap;

    if (!bitmap.tryAllocPixels(SkImageInfo::MakeN32Premul(Size * scale, Size * scale)))
        return;

    bitmap.eraseColor(SK_ColorTRANSPARENT);
    SkCanvas canvas { bitmap };
    canvas.scale(float(scale), float(scale));
    draw(canvas);
    app->setCursorImage(bitmap.pixmap(), hotspot, scale);
#else
    (void)id; (void)draw; (void)hotspot;
#endif
}

void LV::ShowToolCursor(Tool tool)
{
    // The standard shapes for these (and the system's arrow for the Pointer)
    if (tool == Tool::Pointer || tool == Tool::Text || tool == Tool::Marquee || tool == Tool::Zoom || tool == Tool::Count)
    {
        ClearCursorImage();
        return;
    }

    // Where it points, in the 24 pt box
    SkIPoint hotspot { 12, 12 };

    switch (tool)
    {
    case Tool::Pencil:
    case Tool::Eraser:     hotspot = { 4, 20 }; break;
    case Tool::Scissors:   hotspot = { 12, 7 }; break;
    case Tool::Join:       hotspot = { 20, 12 }; break;
    case Tool::Solo:
    case Tool::Mute:
    case Tool::AutoSelect: hotspot = { 3, 2 }; break;
    case Tool::Fade:       hotspot = { 3, 19 }; break;
    default: break;
    }

    ShowCursorImage(int(tool), [tool](SkCanvas &c){ DrawToolIcon(c, tool, SkRect::MakeWH(24, 24)); }, hotspot);
}

/* ------------------------------------------ ToolMenu ------------------------------------------- */

void ToolMenu::keyboardKeyEvent(const CZKeyboardKeyEvent &e)
{
    if (e.isPressed && onKey && onKey(e.code, Canvas::Shift()))
    {
        setMapped(false);
        return;
    }

    MMenu::keyboardKeyEvent(e);
}

CZ::MHelpTag &LV::HoverTag()
{
    // Never destroyed: it may outlive the windows (its parent), and Marco may be gone at exit
    static CZ::MHelpTag *tag { new CZ::MHelpTag() };
    return *tag;
}
