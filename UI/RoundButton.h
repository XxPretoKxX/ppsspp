#pragma once

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>

#include "Common/Data/Color/RGBAUtil.h"
#include "Common/Data/Text/I18n.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/UI/Context.h"
#include "Common/UI/View.h"
#include "Common/UI/ViewGroup.h"
#include "UI/AstroDraw.h"

// AstroPlay: a round button with just an icon, plain until it's focused or pressed.
class RoundButton : public UI::Clickable {
public:
	RoundButton(ImageID icon, std::string_view description, bool filled = false, UI::LayoutParams *layoutParams = nullptr)
		: UI::Clickable(layoutParams ? layoutParams : new UI::LinearLayoutParams(UI::WRAP_CONTENT, UI::WRAP_CONTENT, UI::Gravity::G_VCENTER)), icon_(icon), description_(description), filled_(filled) {}

	void Draw(UIContext &dc) override {
		const uint32_t color = dc.GetTheme().infoStyle.fgColor;
		const float radius = bounds_.h * 0.5f;
		dc.Flush();
		dc.BeginNoTex();
		if (HasFocus()) {
			dc.Draw()->Circle(bounds_.centerX(), bounds_.centerY(), radius - 1.0f, 2.0f, 48, 0.0f, color, 1.0f);
		}
		if (filled_ || HasFocus() || down_) {
			dc.Draw()->FillCircle(bounds_.centerX(), bounds_.centerY(), radius, 48, colorAlpha(color, down_ ? 0.3f : 0.14f));
		}
		dc.Flush();
		dc.Begin();
		const AtlasImage *image = dc.Draw()->GetAtlas()->getImage(icon_);
		if (image && image->h > 0) {
			dc.Draw()->DrawImage(icon_, bounds_.centerX(), bounds_.centerY(), 22.0f / std::max(image->w, image->h), color, ALIGN_CENTER);
		}
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		w = 42.0f;
		h = 42.0f;
	}
	std::string DescribeText() const override { return description_; }

private:
	ImageID icon_;
	std::string description_;
	bool filled_;
};

// AstroPlay: a tab as plain text, with a pill around the current one.
class PillTab : public UI::Clickable {
public:
	PillTab(std::string_view text, std::function<bool()> isCurrent, UI::LayoutParams *layoutParams = nullptr)
		: UI::Clickable(layoutParams), text_(text), isCurrent_(isCurrent) {}

	void Draw(UIContext &dc) override {
		const uint32_t color = dc.GetTheme().infoStyle.fgColor;
		const Bounds pill(bounds_.x, bounds_.centerY() - 16.0f, bounds_.w, 32.0f);
		if (HasFocus() || down_) {
			dc.FillRoundRect(UI::Drawable(colorAlpha(color, down_ ? 0.25f : 0.1f)), pill, 16.0f);
			if (HasFocus()) {
				dc.Draw()->DrawRoundRect(pill, 16.0f, color, RoundRectStyle::OutlineMedium);
			}
		}
		dc.Flush();
		dc.DrawText(Astro::Font(15, FontStyleFlags::Bold), text_, bounds_.centerX(), bounds_.centerY(), colorAlpha(color, isCurrent_() ? 1.0f : 0.6f), ALIGN_CENTER);
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		dc.MeasureText(Astro::Font(15, FontStyleFlags::Bold), 1.0f, 1.0f, text_, &w, &h, 0);
		w += 30.0f;
		h = 38.0f;
	}
	std::string DescribeText() const override { return text_; }

private:
	std::string text_;
	std::function<bool()> isCurrent_;
};

// AstroPlay: who's playing, as a circle with initials and the name.
class ProfileButton : public UI::Clickable {
public:
	ProfileButton(UI::LayoutParams *layoutParams) : UI::Clickable(layoutParams) {}
	void Draw(UIContext &dc) override {
		const uint32_t ink = Astro::Ink(dc);
		if (HasFocus() || down_) {
			dc.FillRoundRect(UI::Drawable(colorAlpha(ink, down_ ? 0.25f : 0.14f)), bounds_, 24.0f);
			if (HasFocus()) {
				dc.Draw()->DrawRoundRect(bounds_, 24.0f, ink, RoundRectStyle::OutlineMedium);
			}
		}
		const std::string name = Name();
		const float r = 16.0f;
		const Bounds circle(bounds_.x + 5.0f, bounds_.centerY() - r, r * 2.0f, r * 2.0f);
		Astro::RoundedGradient(dc, circle, r, Astro::PathColor(Path(name)), 0xFF140D0D, 1.0f);
		dc.DrawText(Astro::Font(14, FontStyleFlags::Bold), Astro::Upper(name.substr(0, 1)), circle.centerX(), circle.centerY(), 0xFFFFFFFF, ALIGN_CENTER);
		dc.DrawText(Astro::Font(15, FontStyleFlags::Bold), name, circle.x2() + 9.0f, bounds_.centerY(), ink, ALIGN_VCENTER);
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		dc.MeasureText(Astro::Font(15, FontStyleFlags::Bold), 1.0f, 1.0f, Name(), &w, &h, 0);
		w += 60.0f;
		h = 42.0f;
	}
	std::string DescribeText() const override { return Name(); }

private:
	static std::string Name() {
		if (g_Config.sNickName.empty() || g_Config.sNickName == "PPSSPP") {
			return std::string(GetI18NCategory(I18NCat::MAINMENU)->T("Player"));
		}
		return g_Config.sNickName;
	}
};

// AstroPlay: a floating button that shows what the buttons do.
class HelpBubble : public UI::Clickable {
public:
	HelpBubble(UI::LayoutParams *layoutParams) : UI::Clickable(layoutParams) {}
	bool Touch(const TouchInput &input) override {
		if (open_ && (input.flags & TouchInputFlags::DOWN) && !bounds_.Contains(input.x, input.y)) {
			open_ = false;
		}
		return UI::Clickable::Touch(input);
	}
	void Draw(UIContext &dc) override {
		const uint32_t ink = Astro::Ink(dc);
		const float target = open_ ? 1.0f : 0.0f;
		anim_ += (target - anim_) * 0.25f;
		if (anim_ > 0.02f) {
			DrawList(dc, anim_);
		}
		const float u = bounds_.w / 48.0f;
		if (HasFocus()) {
			dc.FillRoundRect(UI::Drawable(ink), bounds_.Expand(2.0f), 16.0f);
		}
		dc.FillRoundRect(UI::Drawable(colorAlpha(colorBlend(ink, dc.GetTheme().backgroundColor, 0.17f), 0.8f)), bounds_, 16.0f);
		Astro::Dot(dc, bounds_.centerX(), bounds_.centerY(), 17.0f * u, colorAlpha(ink, 0.14f));
		Astro::Dot(dc, bounds_.centerX(), bounds_.centerY(), 12.5f * u, colorAlpha(ink, 0.28f));
		Astro::Dot(dc, bounds_.centerX(), bounds_.centerY(), 8.0f * u, colorAlpha(ink, 0.88f));
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		w = h = 48.0f * std::max(Astro::Scale(), 0.72f);
	}
	std::string DescribeText() const override { return "Help"; }

private:
	void ClickInternal() override { open_ = !open_; }

	void DrawList(UIContext &dc, float alpha) {
		auto mm = GetI18NCategory(I18NCat::MAINMENU);
		const uint32_t ink = Astro::Ink(dc);
		const std::pair<std::string_view, std::string_view> items[] = {
			{ mm->T("Tap / D-pad"), mm->T("Choose a game") },
			{ mm->T("Tap again / X"), mm->T("Play") },
			{ mm->T("Hold"), mm->T("Details") },
			{ "L  R", mm->T("Change tab") },
			{ mm->T("Bar below / Down"), mm->T("Panel") },
		};
		const float rowH = 27.0f;
		const float w = 310.0f;
		const float h = rowH * (float)std::size(items) + 40.0f;
		const Bounds b(bounds_.x2() - w, bounds_.y - h - 10.0f + (1.0f - alpha) * 20.0f, w, h);
		dc.FillRoundRect(UI::Drawable(colorAlpha(colorBlend(ink, dc.GetTheme().popupStyle.background.color, 0.12f), alpha)), b.Expand(1.0f), 16.0f);
		dc.FillRoundRect(UI::Drawable(colorAlpha(dc.GetTheme().popupStyle.background.color, alpha)), b, 16.0f);
		dc.Flush();
		dc.DrawText(Astro::Font(12), Astro::Upper(mm->T("Shortcuts")), b.x + 16.0f, b.y + 18.0f, colorAlpha(ink, 0.5f * alpha), ALIGN_VCENTER);
		float y = b.y + 32.0f;
		for (const auto &[key, action] : items) {
			float kw, kh;
			dc.MeasureText(Astro::Font(13), 1.0f, 1.0f, key, &kw, &kh, 0);
			const Bounds cap(b.x2() - 16.0f - kw - 16.0f, y + 3.0f, kw + 16.0f, 21.0f);
			dc.FillRoundRect(UI::Drawable(colorAlpha(ink, 0.12f * alpha)), cap, 8.0f);
			dc.Flush();
			dc.DrawText(Astro::Font(13), key, cap.centerX(), cap.centerY(), colorAlpha(ink, alpha), ALIGN_CENTER);
			dc.DrawText(Astro::Font(15), action, b.x + 16.0f, y + rowH * 0.5f, colorAlpha(ink, 0.9f * alpha), ALIGN_VCENTER);
			y += rowH;
		}
	}

	bool open_ = false;
	float anim_ = 0.0f;
};
