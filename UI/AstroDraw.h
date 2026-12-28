#pragma once

// AstroPlay: drawing helpers shared by the home screen, its panel and the splash.

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "Common/Data/Color/RGBAUtil.h"
#include "Common/File/Path.h"
#include "Common/GPU/thin3d.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/System/Display.h"
#include "Common/UI/Context.h"
#include "Common/UI/View.h"
#include "Core/Config.h"
#include "UI/GameInfoCache.h"

namespace Astro {

// The design is made for a desktop's height. This shrinks it to fit a phone's.
inline float Scale() {
	return std::clamp(g_display.dp_yres / 600.0f, 0.64f, 1.0f);
}
inline float TileSize() {
	return 138.0f * Scale() * g_Config.fGameGridScale;
}
inline float SelectedTileSize() {
	return 180.0f * Scale() * g_Config.fGameGridScale;
}
// The tabs get a row of their own, if there's room.
inline bool TabsHaveOwnRow() {
	return g_display.dp_yres >= 400.0f;
}

inline FontStyle Font(float size, FontStyleFlags flags = FontStyleFlags::Default) {
	return FontStyle(FontFamily::SansSerif, (int)(size + 0.5f), flags);
}

// Plain ASCII and the accented letters of Western Europe. Leaves the rest alone.
inline std::string Upper(std::string_view text) {
	std::string result(text);
	for (size_t i = 0; i < result.size(); i++) {
		unsigned char c = (unsigned char)result[i];
		if (c >= 'a' && c <= 'z') {
			result[i] = c - 32;
		} else if (c == 0xC3 && i + 1 < result.size()) {
			i++;
			c = (unsigned char)result[i];
			if (c >= 0xA0 && c <= 0xBE && c != 0xB7) {
				result[i] = (char)(c - 32);
			}
		} else if (c >= 0xC0) {
			// Skip the rest of the character.
			while (i + 1 < result.size() && ((unsigned char)result[i + 1] & 0xC0) == 0x80) {
				i++;
			}
		}
	}
	return result;
}

// A color of its own for each game. ABGR.
inline uint32_t PathColor(const Path &path) {
	static const uint32_t colors[] = { 0xFF1C1CB9, 0xFFEB6325, 0xFF3D8015, 0xFF0C41C2, 0xFFED3A7C, 0xFF6E760F, 0xFF5D18BE, 0xFF0762A1, 0xFFCA3843, 0xFF90740E, 0xFFEA3393, 0xFF695547 };
	uint32_t hash = 0;
	for (char c : path.GetFilename()) {
		hash = hash * 31 + (uint8_t)c;
	}
	return colors[hash % (sizeof(colors) / sizeof(colors[0]))];
}

// A rounded rectangle as a triangle fan, with a color for each point. Texture coordinates go from u1,v1 to u2,v2.
template <class ColorFunc>
inline void RoundedFan(UIContext &dc, const Bounds &b, float radius, ColorFunc colorAt, float u1 = 0.0f, float v1 = 0.0f, float u2 = 1.0f, float v2 = 1.0f) {
	const int steps = 8;
	radius = std::min(radius, std::min(b.w, b.h) * 0.5f);
	auto vertex = [&](float x, float y) {
		const float tx = (x - b.x) / b.w, ty = (y - b.y) / b.h;
		dc.Draw()->V(x, y, colorAt(tx, ty), u1 + (u2 - u1) * tx, v1 + (v2 - v1) * ty);
	};
	float px = 0.0f, py = 0.0f, firstX = 0.0f, firstY = 0.0f;
	const float cx = b.centerX(), cy = b.centerY();
	for (int corner = 0; corner < 4; corner++) {
		const float ox = (corner == 0 || corner == 3) ? b.x2() - radius : b.x + radius;
		const float oy = (corner == 0 || corner == 1) ? b.y2() - radius : b.y + radius;
		for (int i = 0; i <= steps; i++) {
			const float angle = ((float)corner + (float)i / steps) * 1.5707963f;
			const float x = ox + cosf(angle) * radius;
			const float y = oy + sinf(angle) * radius;
			if (corner == 0 && i == 0) {
				firstX = x;
				firstY = y;
			} else {
				vertex(cx, cy);
				vertex(px, py);
				vertex(x, y);
			}
			px = x;
			py = y;
		}
	}
	vertex(cx, cy);
	vertex(px, py);
	vertex(firstX, firstY);
}

inline void RoundedGradient(UIContext &dc, const Bounds &b, float radius, uint32_t topLeft, uint32_t bottomRight, float alpha) {
	dc.Flush();
	dc.BeginNoTex();
	RoundedFan(dc, b, radius, [&](float x, float y) {
		return colorAlpha(colorBlend(bottomRight, topLeft, std::clamp((x + y) * 0.5f, 0.0f, 1.0f)), alpha);
	});
	dc.Flush();
	dc.Begin();
}

// Transparent at the top, dark at the bottom, for text on pictures.
inline void RoundedShade(UIContext &dc, const Bounds &b, float radius, float strength) {
	// In two parts, since the fan only has its center and edges to put colors on.
	dc.Flush();
	dc.BeginNoTex();
	RoundedFan(dc, b, radius, [&](float x, float y) {
		return colorAlpha(0, strength * std::clamp((y - 0.2f) / 0.8f, 0.0f, 1.0f));
	});
	dc.Flush();
	dc.Begin();
}

// Fills the box with the texture, cropping what doesn't fit.
inline void RoundedTexture(UIContext &dc, Draw::Texture *texture, const Bounds &b, float radius, uint32_t color) {
	const float aspect = (float)texture->Width() / (float)texture->Height();
	const float box = b.w / b.h;
	float cropX = 0.0f, cropY = 0.0f;
	if (aspect > box) {
		cropX = (1.0f - box / aspect) * 0.5f;
	} else {
		cropY = (1.0f - aspect / box) * 0.5f;
	}
	dc.Flush();
	dc.GetDrawContext()->BindTexture(0, texture);
	RoundedFan(dc, b, radius, [=](float, float) { return color; }, cropX, cropY, 1.0f - cropX, 1.0f - cropY);
	dc.Flush();
	dc.RebindTexture();
}

inline Draw::Texture *GameArt(UIContext &dc, const Path &path) {
	std::shared_ptr<GameInfo> info = g_gameInfoCache->GetInfo(dc.GetDrawContext(), path, GameInfoFlags::PIC1);
	return info->Ready(GameInfoFlags::PIC1) ? info->pic1.texture : nullptr;
}
inline Draw::Texture *GameIcon(UIContext &dc, const Path &path) {
	std::shared_ptr<GameInfo> info = g_gameInfoCache->GetInfo(dc.GetDrawContext(), path, GameInfoFlags::PARAM_SFO | GameInfoFlags::ICON);
	return info->Ready(GameInfoFlags::ICON) ? info->icon.texture : nullptr;
}
inline std::string GameTitle(const Path &path) {
	std::shared_ptr<GameInfo> info = g_gameInfoCache->GetInfo(nullptr, path, GameInfoFlags::PARAM_SFO);
	std::string title = info->Ready(GameInfoFlags::PARAM_SFO) ? info->GetTitle() : path.GetFilename();
	std::replace(title.begin(), title.end(), '\n', ' ');
	return title;
}

// A square cover. PSP icons are wide, so the whole icon goes in the middle, with its edges stretched to fill the rest.
inline void SquareCover(UIContext &dc, Draw::Texture *icon, const Path &path, const Bounds &b, float radius, float alpha) {
	if (!icon) {
		RoundedGradient(dc, b, radius, PathColor(path), 0xFF140D0D, alpha);
		return;
	}
	const float aspect = (float)icon->Width() / (float)icon->Height();
	if (aspect < 1.2f) {
		RoundedTexture(dc, icon, b, radius, whiteAlpha(alpha));
		return;
	}
	const float h = b.w / aspect;
	const float gap = (b.h - h) * 0.5f;
	const float texel = 0.5f / icon->Height();
	dc.Flush();
	dc.GetDrawContext()->BindTexture(0, icon);
	// Whole width, just the first and last line.
	RoundedFan(dc, b, radius, [=](float, float y) { return colorAlpha(y < 0.5f ? 0xFFA0A0A0 : 0xFF707070, alpha); }, 0.0f, texel, 1.0f, texel);
	dc.Flush();
	dc.PushScissor(Bounds(b.x, b.centerY(), b.w, b.h * 0.5f + 1.0f));
	dc.GetDrawContext()->BindTexture(0, icon);
	RoundedFan(dc, b, radius, [=](float, float y) { return colorAlpha(0xFF707070, 1.0f); }, 0.0f, 1.0f - texel, 1.0f, 1.0f - texel);
	dc.Flush();
	dc.PopScissor();
	dc.GetDrawContext()->BindTexture(0, icon);
	dc.Draw()->DrawTexRect(Bounds(b.x, b.y + gap, b.w, h), 0, 0, 1, 1, whiteAlpha(alpha));
	dc.Flush();
	dc.RebindTexture();
}

inline void Star(UIContext &dc, float cx, float cy, float radius, uint32_t color, bool filled) {
	float x[10], y[10];
	for (int i = 0; i < 10; i++) {
		const float r = (i & 1) ? radius * 0.45f : radius;
		const float angle = i * 0.6283185f - 1.5707963f;
		x[i] = cx + cosf(angle) * r;
		y[i] = cy + sinf(angle) * r;
	}
	const ImageID white = dc.GetTheme().whiteImage;
	dc.Flush();
	dc.BeginNoTex();
	for (int i = 0; i < 10; i++) {
		const int j = (i + 1) % 10;
		if (filled) {
			dc.Draw()->V(cx, cy, color, 0, 0);
			dc.Draw()->V(x[i], y[i], color, 0, 0);
			dc.Draw()->V(x[j], y[j], color, 0, 0);
		} else {
			dc.Draw()->Line(white, x[i], y[i], x[j], y[j], 0.9f, color);
			dc.Draw()->FillCircle(x[i], y[i], 0.9f, 8, color);
		}
	}
	dc.Flush();
	dc.Begin();
}

// An ellipse that fades out from the middle.
inline void Glow(UIContext &dc, float cx, float cy, float rx, float ry, uint32_t color, float alpha) {
	const int segments = 64, rings = 5;
	dc.Flush();
	dc.BeginNoTex();
	for (int ring = 0; ring < rings; ring++) {
		const float r1 = (float)ring / rings, r2 = (float)(ring + 1) / rings;
		const uint32_t c1 = colorAlpha(color, alpha * (1.0f - r1) * (1.0f - r1));
		const uint32_t c2 = colorAlpha(color, alpha * (1.0f - r2) * (1.0f - r2));
		for (int i = 0; i < segments; i++) {
			const float a = i * 6.2831853f / segments, b = (i + 1) * 6.2831853f / segments;
			const float ax = cosf(a) * rx, ay = sinf(a) * ry, bx = cosf(b) * rx, by = sinf(b) * ry;
			DrawBuffer *d = dc.Draw();
			d->V(cx + ax * r1, cy + ay * r1, c1, 0, 0);
			d->V(cx + ax * r2, cy + ay * r2, c2, 0, 0);
			d->V(cx + bx * r2, cy + by * r2, c2, 0, 0);
			d->V(cx + ax * r1, cy + ay * r1, c1, 0, 0);
			d->V(cx + bx * r2, cy + by * r2, c2, 0, 0);
			d->V(cx + bx * r1, cy + by * r1, c1, 0, 0);
		}
	}
	dc.Flush();
	dc.Begin();
}

inline void Ring(UIContext &dc, float cx, float cy, float radius, float thickness, float from, float to, uint32_t color) {
	if (to <= from) {
		return;
	}
	dc.Flush();
	dc.BeginNoTex();
	dc.Draw()->CircleSegment(cx, cy, radius, thickness, 40, from * 6.2831853f - 1.5707963f, to * 6.2831853f - 1.5707963f, color, 1.0f);
	dc.Flush();
	dc.Begin();
}

inline void Dot(UIContext &dc, float cx, float cy, float radius, uint32_t color) {
	dc.Flush();
	dc.BeginNoTex();
	dc.Draw()->FillCircle(cx, cy, radius, 32, color);
	dc.Flush();
	dc.Begin();
}

inline void Icon(UIContext &dc, ImageID icon, float cx, float cy, float size, uint32_t color) {
	const AtlasImage *image = dc.Draw()->GetAtlas()->getImage(icon);
	if (image && image->h > 0) {
		dc.Flush();
		dc.RebindTexture();
		dc.Draw()->DrawImage(icon, cx, cy, size / std::max(image->w, image->h), color, ALIGN_CENTER);
	}
}

// White, or whatever the theme writes with.
inline uint32_t Ink(const UIContext &dc) {
	return dc.GetTheme().infoStyle.fgColor;
}

}  // namespace Astro
