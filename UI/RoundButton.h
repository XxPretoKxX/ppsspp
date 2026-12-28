#pragma once

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>

#include "Common/Data/Color/RGBAUtil.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/UI/Context.h"
#include "Common/UI/View.h"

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
			dc.Draw()->DrawImage(icon_, bounds_.centerX(), bounds_.centerY(), 24.0f / std::max(image->w, image->h), color, ALIGN_CENTER);
		}
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		w = 48.0f;
		h = 48.0f;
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
		const bool current = isCurrent_();
		const Bounds pill(bounds_.x, bounds_.centerY() - 17.0f, bounds_.w, 34.0f);
		if (HasFocus()) {
			dc.FillRoundRect(UI::Drawable(color), pill.Expand(2.0f), 16.0f);
			dc.FillRoundRect(UI::Drawable(dc.GetTheme().backgroundColor), pill, 16.0f);
		}
		if (current || down_) {
			dc.FillRoundRect(UI::Drawable(colorAlpha(color, down_ ? 0.3f : 0.14f)), pill, 16.0f);
		}
		dc.Flush();
		dc.DrawText(dc.GetTheme().uiFontSmall, text_, bounds_.centerX(), bounds_.centerY(), colorAlpha(color, current ? 1.0f : 0.6f), ALIGN_CENTER);
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		dc.MeasureText(dc.GetTheme().uiFontSmall, 1.0f, 1.0f, text_, &w, &h, 0);
		w += 28.0f;
		h = 48.0f;
	}
	std::string DescribeText() const override { return text_; }

private:
	std::string text_;
	std::function<bool()> isCurrent_;
};
