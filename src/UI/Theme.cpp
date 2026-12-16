#include <UI/Theme.h>
#include <CZ/AK/AKApp.h>
#include <CZ/AK/AKEmoji.h>
#include <CZ/skia/core/SkFontMetrics.h>
#include <CZ/skia/core/SkFontMgr.h>
#include <CZ/skia/core/SkRRect.h>
#include <CZ/skia/core/SkPathBuilder.h>
#include <CZ/skia/core/SkTypeface.h>
#include <CZ/skia/src/base/SkUTF.h>
#include <CZ/skia/core/SkColorFilter.h>
#include <CZ/skia/core/SkMaskFilter.h>
#include <CZ/skia/core/SkBlurTypes.h>
#include <CZ/skia/core/SkImage.h>
#include <CZ/skia/core/SkSurface.h>
#include <CZ/skia/effects/SkGradientShader.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

using namespace CZ;

namespace LV::Theme
{

SkFont Font(float size, Weight weight) noexcept
{
    static std::map<int, sk_sp<SkTypeface>> faces;
    auto &face { faces[int(weight)] };

    if (!face)
    {
        const SkFontStyle style { int(weight), SkFontStyle::kNormal_Width, SkFontStyle::kUpright_Slant };
        auto mgr { AKApp::Get()->fontManager() };
        face = mgr->matchFamilyStyle("Inter", style);

        if (!face)
            face = mgr->matchFamilyStyle(nullptr, style);
    }

    SkFont font { face, size };
    font.setSubpixel(true);
    font.setEdging(SkFont::Edging::kAntiAlias);
    font.setHinting(SkFontHinting::kNone);
    return font;
}

// @p font, or one with a typeface that has every character of @p text (Inter has no ∞, for one)
static SkFont Covering(std::string_view text, const SkFont &font) noexcept
{
    const int count { font.countText(text.data(), text.size(), SkTextEncoding::kUTF8) };

    if (count <= 0 || count > 64)
        return font;

    SkGlyphID glyphs[64];
    font.textToGlyphs(text.data(), text.size(), SkTextEncoding::kUTF8, glyphs);

    for (int i = 0; i < count; i++)
    {
        if (glyphs[i] != 0)
            continue;

        // The missing character: a face that has it (kept per character)
        const char *p { text.data() };
        const char *end { text.data() + text.size() };
        SkUnichar missing { 0 };

        for (int n = 0; p < end && n <= i; n++)
            missing = SkUTF::NextUTF8(&p, end);

        static std::map<SkUnichar, sk_sp<SkTypeface>> faces;
        auto &face { faces[missing] };

        if (!face)
            face = AKApp::Get()->fontManager()->matchFamilyStyleCharacter(nullptr, font.getTypeface()->fontStyle(), nullptr, 0, missing);

        if (!face)
            return font;

        SkFont fallback { font };
        fallback.setTypeface(face);
        return fallback;
    }

    return font;
}

float TextWidth(std::string_view text, const SkFont &font) noexcept
{
    return Covering(text, font).measureText(text.data(), text.size(), SkTextEncoding::kUTF8);
}

float DrawText(SkCanvas &c, std::string_view text, float x, float y, const SkFont &font, SkColor color, Align align) noexcept
{
    const float w { TextWidth(text, font) };

    if (align == Align::Center)
        x -= w * 0.5f;
    else if (align == Align::Right)
        x -= w;

    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color);
    c.drawSimpleText(text.data(), text.size(), SkTextEncoding::kUTF8, x, y, Covering(text, font), paint);
    return w;
}

std::string Elide(std::string_view text, const SkFont &font, float maxWidth) noexcept
{
    if (TextWidth(text, font) <= maxWidth)
        return std::string(text);

    // Where it can be cut: never inside a character (e.g. an emoji of several code points)
    std::vector<size_t> cuts;

    for (size_t pos = 0; pos < text.size(); pos = AKNextCharacter(text, pos))
        cuts.push_back(pos);

    for (auto cut { cuts.rbegin() }; cut != cuts.rend() && *cut > 0; ++cut)
        if (std::string out { std::string(text.substr(0, *cut)) + "…" }; TextWidth(out, font) <= maxWidth)
            return out;

    return {};
}

float CenterBaseline(const SkFont &font, float top, float height) noexcept
{
    SkFontMetrics m;
    font.getMetrics(&m);
    const float cap { m.fCapHeight > 0.f ? m.fCapHeight : -m.fAscent * 0.7f };
    return top + (height + cap) * 0.5f;
}

void FillRRect(SkCanvas &c, const SkRect &rect, float radius, SkColor color) noexcept
{
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color);
    c.drawRRect(SkRRect::MakeRectXY(rect, radius, radius), paint);
}

void FillRect(SkCanvas &c, const SkRect &rect, SkColor color) noexcept
{
    SkPaint paint;
    paint.setColor(color);
    c.drawRect(rect, paint);
}


/* -------------------------------------------- Plates ------------------------------------------- */

void DrawPlate(SkCanvas &c, const SkRect &rect, SkColor color, float radius, bool joinLeft, bool joinRight) noexcept
{
    // Flat: a joined side is square
    const SkVector left { joinLeft ? SkVector { 0.f, 0.f } : SkVector { radius, radius } };
    const SkVector right { joinRight ? SkVector { 0.f, 0.f } : SkVector { radius, radius } };
    const SkVector radii[4] { left, right, right, left };
    SkRRect rrect;
    rrect.setRectRadii(rect, radii);
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color);
    c.drawRRect(rrect, paint);
}

void DrawCheckbox(SkCanvas &c, const SkRect &box, bool on, std::string_view label, bool enabled) noexcept
{
    const SkRect square { SkRect::MakeXYWH(box.left(), box.centerY() - 7.f, 14.f, 14.f) };
    FillRRect(c, square, 3.f, !enabled ? 0xFF4A4A4A : on ? 0xFF2F7BEA : 0xFF5C5C5C);

    if (on)
    {
        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(enabled ? SK_ColorWHITE : GlyphDisabled);
        p.setStyle(SkPaint::kStroke_Style);
        p.setStrokeWidth(1.8f);
        p.setStrokeCap(SkPaint::kRound_Cap);
        p.setStrokeJoin(SkPaint::kRound_Join);
        SkPathBuilder tick;
        tick.moveTo(square.left() + 3.5f, square.centerY());
        tick.lineTo(square.left() + 6.f, square.centerY() + 3.f);
        tick.lineTo(square.right() - 3.f, square.top() + 3.5f);
        c.drawPath(tick.detach(), p);
    }

    const SkFont font { Font(12.f) };
    DrawText(c, label, square.right() + 7.f, CenterBaseline(font, box.top(), box.height()), font, enabled ? Text : GlyphDisabled);
}

void DrawPopup(SkCanvas &c, const SkRect &rect, std::string_view text, bool enabled) noexcept
{
    const SkFont font { Font(12.f) };
    DrawPlate(c, rect, 0xFF505050, 5.f);
    DrawText(c, Elide(text, font, rect.width() - 36.f), rect.left() + 9.f, CenterBaseline(font, rect.top(), rect.height()), font, enabled ? Text : GlyphDisabled);

    const SkRect arrows { SkRect::MakeXYWH(rect.right() - 21.f, rect.top() + 3.f, 18.f, rect.height() - 6.f) };
    FillRRect(c, arrows, 4.f, enabled ? 0xFF2F7BEA : 0xFF5A5A5A);
    SkPaint pen;
    pen.setAntiAlias(true);
    pen.setStyle(SkPaint::kStroke_Style);
    pen.setStrokeWidth(1.4f);
    pen.setStrokeCap(SkPaint::kRound_Cap);
    pen.setColor(SK_ColorWHITE);
    const float ax { arrows.centerX() }, ay { arrows.centerY() };
    c.drawLine(ax - 3.f, ay - 1.5f, ax, ay - 4.5f, pen);
    c.drawLine(ax, ay - 4.5f, ax + 3.f, ay - 1.5f, pen);
    c.drawLine(ax - 3.f, ay + 1.5f, ax, ay + 4.5f, pen);
    c.drawLine(ax, ay + 4.5f, ax + 3.f, ay + 1.5f, pen);
}

}
