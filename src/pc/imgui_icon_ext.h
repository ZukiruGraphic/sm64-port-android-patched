// imgui_icon_ext.h - ekstensi kecil buat icon font (Nerd Font dsb).
//
// Masalah yang dipecahkan: nengahin icon pakai CalcTextSize itu TIDAK
// simetris. CalcTextSize mengembalikan kotak advance + line height,
// sedangkan tinta glyph punya side bearing dan offset baseline sendiri,
// jadi icon selalu geser beberapa piksel dari tengah.
//
// Di sini icon ditengahin berdasarkan bounding box TINTA glyph-nya
// (ImFontGlyph X0/Y0/X1/Y1 dari font yang di-bake di ukuran gambar),
// jadi titik tengah tinta icon persis di titik tengah yang diminta.
//
// Pakai:
//   ImGuiExt::DrawIconCentered(dl, center, size, "\xEF\x80\x93", color);
//   ImVec2 ink = ImGuiExt::IconInkSize(size, glyph); // ukuran tinta icon
#pragma once
#include "imgui.h"

namespace ImGuiExt {

// Decode codepoint UTF-8 pertama (icon = 1 glyph).
inline unsigned int IconCodepoint(const char *utf8) {
    const unsigned char *s = (const unsigned char *)utf8;
    if (!s || !s[0]) return 0;
    if (s[0] < 0x80) return s[0];
    if ((s[0] & 0xE0) == 0xC0 && s[1])
        return ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
    if ((s[0] & 0xF0) == 0xE0 && s[1] && s[2])
        return ((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
    if ((s[0] & 0xF8) == 0xF0 && s[1] && s[2] && s[3])
        return ((s[0] & 0x07) << 18) | ((s[1] & 0x3F) << 12)
             | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    return s[0];
}

// Glyph icon di ukuran gambar yang diminta (bbox sudah dalam piksel
// ukuran itu, tidak perlu diskala lagi). NULL kalau tidak ketemu.
inline const ImFontGlyph *IconGlyph(float size, const char *utf8Glyph) {
    ImFont *font = ImGui::GetFont();
    if (!font) return nullptr;
    ImFontBaked *baked = font->GetFontBaked(size);
    if (!baked) return nullptr;
    return baked->FindGlyph((ImWchar)IconCodepoint(utf8Glyph));
}

// Ukuran tinta icon (bukan advance, bukan line height).
inline ImVec2 IconInkSize(float size, const char *utf8Glyph) {
    const ImFontGlyph *g = IconGlyph(size, utf8Glyph);
    if (!g) return ImGui::CalcTextSize(utf8Glyph);
    return ImVec2(g->X1 - g->X0, g->Y1 - g->Y0);
}

// Offset dari posisi gambar AddText ke titik tengah tinta icon.
// Posisi gambar buat nengahin di `center` = center - offset ini.
inline ImVec2 IconCenterOffset(float size, const char *utf8Glyph) {
    const ImFontGlyph *g = IconGlyph(size, utf8Glyph);
    if (!g) {
        ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, utf8Glyph);
        return ImVec2(ts.x * 0.5f, ts.y * 0.5f);
    }
    return ImVec2((g->X0 + g->X1) * 0.5f, (g->Y0 + g->Y1) * 0.5f);
}

// Gambar icon dengan titik tengah tintanya persis di `center`.
inline void DrawIconCentered(ImDrawList *dl, ImVec2 center, float size,
                             const char *utf8Glyph, ImU32 color) {
    ImVec2 off = IconCenterOffset(size, utf8Glyph);
    dl->AddText(ImGui::GetFont(), size,
                ImVec2(center.x - off.x, center.y - off.y), color, utf8Glyph);
}

} // namespace ImGuiExt
