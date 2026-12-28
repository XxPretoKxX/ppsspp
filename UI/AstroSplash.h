#pragma once

// AstroPlay: the opening. The name in thick geometric strokes, that light up, and shoot off to the side at the end.

#include <cmath>
#include <vector>

#include "UI/AstroDraw.h"

namespace Astro {

struct SplashStroke {
	std::vector<Point2D> points;
	float width;
};

struct SplashLetter {
	float x, w;
	std::vector<SplashStroke> strokes;
};

class SplashLogo {
public:
	SplashLogo() {
		// All in the same units: letters are 156 tall, with strokes of about 28.
		float x = 0.0f;
		auto add = [&](float w, std::vector<SplashStroke> strokes) {
			letters_.push_back({ x, w, std::move(strokes) });
			x += w + 48.0f;
		};
		const float T = 14.0f, M = 78.0f, B = 142.0f, TOP = 0.0f, BOTTOM = 156.0f;
		const SplashStroke aShape = { Path({ { 16, BOTTOM }, { 16, 46 } }).Arc(48, 46, 32, 180, 270).To(174, T).Arc(174, 46, 32, 270, 360).To(206, BOTTOM).Get(), 30 };
		const SplashStroke aBar = { { { 16, 92 }, { 206, 92 } }, 28 };
		const SplashStroke pShape = { Path({ { 14, BOTTOM }, { 14, T }, { 176, T } }).Arc(176, 46, 32, 270, 450).To(14, M).Get(), 28 };
		add(222, { aShape, aBar });
		add(260, { { Path({ { 250, T }, { 42, T } }).Arc(42, 46, 32, 270, 90).To(218, M).Arc(218, 110, 32, 270, 450).To(6, B).Get(), 28 } });
		add(232, { { { { 0, T }, { 232, T } }, 28 }, { { { 116, T }, { 116, BOTTOM } }, 34 } });
		add(222, { pShape, { { { 112, M }, { 200, BOTTOM - 4 } }, 30 } });
		add(248, { { Path({ { 78, T }, { 170, T } }).Arc(170, 78, 64, 270, 450).To(78, B).Arc(78, 78, 64, 90, 270).Get(), 28 } });
		add(210, { pShape });
		add(190, { { { { 14, TOP }, { 14, B }, { 190, B } }, 28 } });
		add(222, { aShape, aBar });
		add(230, { { Path({ { 4, 4 }, { 92, 72 } }).Arc(115, 44, 36, 130, 50).To(226, 4).Get(), 30 }, { { { 115, 80 }, { 115, BOTTOM } }, 36 } });
		width_ = x - 48.0f;
	}

	// shine: where the light is, 0 to 1 across. exit: seconds since it started leaving, or negative.
	void Draw(UIContext &dc, float cx, float cy, float width, float shine, float exit) const {
		const float scale = width / width_;
		const ImageID white = dc.GetTheme().whiteImage;
		dc.Flush();
		dc.BeginNoTex();
		for (size_t i = 0; i < letters_.size(); i++) {
			const SplashLetter &letter = letters_[i];
			float shift = 0.0f, stretch = 1.0f, alpha = 1.0f;
			if (exit >= 0.0f) {
				// The last letters leave first.
				const float delay = 0.055f * (letters_.size() - 1 - i);
				const float t = std::clamp((exit - delay) / 0.75f, 0.0f, 1.0f);
				shift = t < 0.2f ? -0.03f * width * (t / 0.2f) : (t - 0.2f) * (t - 0.2f) * (t - 0.2f) * 4.0f * width - 0.03f * width;
				stretch = 1.0f + 6.0f * t * t * t;
				alpha = 1.0f - t * t * t;
				if (t >= 1.0f) {
					continue;
				}
			}
			const float left = cx - width * 0.5f + letter.x * scale + shift;
			const float top = cy - 78.0f * scale;
			auto color = [&](float px) {
				const float d = fabsf((letter.x + px) / width_ - shine) / 0.09f;
				const float light = exit >= 0.0f ? 1.0f : std::max(0.0f, 1.0f - d);
				return colorAlpha(colorBlend(0xFFFFFFFF, 0xFFD2CAC9, light), alpha);
			};
			for (const SplashStroke &stroke : letter.strokes) {
				const float half = stroke.width * 0.5f * scale;
				for (size_t p = 0; p + 1 < stroke.points.size(); p++) {
					const Point2D a = stroke.points[p], b = stroke.points[p + 1];
					// In pieces, so the light can move along long strokes.
					const int pieces = std::max(1, (int)(hypotf(b.x - a.x, b.y - a.y) / 24.0f));
					for (int k = 0; k < pieces; k++) {
						const float t1 = (float)k / pieces, t2 = (float)(k + 1) / pieces;
						const float x1 = a.x + (b.x - a.x) * t1, y1 = a.y + (b.y - a.y) * t1;
						const float x2 = a.x + (b.x - a.x) * t2, y2 = a.y + (b.y - a.y) * t2;
						dc.Draw()->Line(white, left + x1 * scale * stretch, top + y1 * scale, left + x2 * scale * stretch, top + y2 * scale, half, color((x1 + x2) * 0.5f));
					}
					if (p > 0) {
						// Corners.
						dc.Draw()->FillCircle(left + a.x * scale * stretch, top + a.y * scale, half, 20, color(a.x));
					}
				}
			}
		}
		dc.Flush();
		dc.Begin();
	}

private:
	class Path {
	public:
		Path(std::vector<Point2D> points) : points_(std::move(points)) {}
		Path &To(float x, float y) {
			points_.push_back({ x, y });
			return *this;
		}
		// In degrees, clockwise from the right. Goes the way the angles do.
		Path &Arc(float cx, float cy, float r, float from, float to) {
			for (int i = 0; i <= 10; i++) {
				const float a = (from + (to - from) * i / 10.0f) * 0.01745329f;
				points_.push_back({ cx + cosf(a) * r, cy + sinf(a) * r });
			}
			return *this;
		}
		std::vector<Point2D> Get() const { return points_; }

	private:
		std::vector<Point2D> points_;
	};

	std::vector<SplashLetter> letters_;
	float width_ = 0.0f;
};

// Lines of light that go by.
inline void SplashStreaks(UIContext &dc, const Bounds &b, float time) {
	dc.Flush();
	dc.BeginNoTex();
	for (int i = 0; i < 22; i++) {
		auto random = [i](int n) { return fmodf(fabsf(sinf((i + 1) * 12.9898f + n * 78.233f)) * 43758.5453f, 1.0f); };
		const float t = (time - random(0) * 0.38f) / (0.38f + random(1) * 0.38f);
		if (t <= 0.0f || t >= 1.0f) {
			continue;
		}
		const float w = b.w * (0.18f + random(2) * 0.34f);
		const float x = b.x - b.w * 0.6f + t * t * b.w * 2.3f;
		const float y = b.y + b.h * (0.36f + random(3) * 0.28f);
		const float h = random(4) > 0.75f ? 2.0f : 1.0f;
		const uint32_t c = colorAlpha(0xFFFFE6DC, (0.45f + random(5) * 0.55f) * std::min(1.0f, t * 8.0f) * (1.0f - t));
		const uint32_t clear = c & 0x00FFFFFF;
		DrawBuffer *d = dc.Draw();
		d->V(x, y, clear, 0, 0);
		d->V(x + w, y, c, 0, 0);
		d->V(x + w, y + h, c, 0, 0);
		d->V(x, y, clear, 0, 0);
		d->V(x + w, y + h, c, 0, 0);
		d->V(x, y + h, clear, 0, 0);
	}
	dc.Flush();
	dc.Begin();
}

}  // namespace Astro
