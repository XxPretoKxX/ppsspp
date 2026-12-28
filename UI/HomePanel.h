#pragma once

// AstroPlay: the panel that slides up from the bottom of the home screen.

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "Common/Data/Text/I18n.h"
#include "Common/Data/Text/Parsers.h"
#include "Common/File/DiskFree.h"
#include "Common/File/FileUtil.h"
#include "Common/StringUtils.h"
#include "Common/TimeUtil.h"
#include "Common/UI/PopupScreens.h"
#include "Common/UI/Root.h"
#include "Common/UI/ScreenManager.h"
#include "Common/UI/ScrollView.h"
#include "Common/UI/ViewGroup.h"
#include "Core/System.h"
#include "Core/Util/RecentFiles.h"
#include "UI/AstroDraw.h"

struct HomePanelAction {
	ImageID icon;
	std::string text;
	std::function<void()> run;
	bool close;  // Close the panel first, for things that change the list of games.
};

struct HomePanelData {
	Path selected;
	std::vector<Path> games;
	std::function<void(const Path &)> play;
	std::function<void()> openSaves;
	std::function<void()> openDetails;
	std::vector<HomePanelAction> actions;
};

// A box that's drawn by a function, that gets its bounds.
class PanelCard : public UI::Clickable {
public:
	PanelCard(float width, float height, std::string_view description, std::function<void(UIContext &, const Bounds &)> draw, UI::LayoutParams *layoutParams = nullptr)
		: UI::Clickable(layoutParams), width_(width), height_(height), description_(description), draw_(draw) {}

	void SetPlain(bool plain) { plain_ = plain; }
	void Draw(UIContext &dc) override {
		const uint32_t ink = Astro::Ink(dc);
		if (HasFocus()) {
			dc.FillRoundRect(UI::Drawable(colorAlpha(ink, 0.9f)), bounds_.Expand(2.0f), 16.0f);
			dc.FillRoundRect(UI::Drawable(colorAlpha(dc.GetTheme().popupStyle.background.color, 1.0f)), bounds_, 16.0f);
		}
		if (!plain_ || down_) {
			dc.FillRoundRect(UI::Drawable(colorAlpha(ink, down_ ? 0.16f : 0.07f)), bounds_, 16.0f);
		}
		dc.Flush();
		draw_(dc, bounds_);
		dc.SetFontScale(1.0f, 1.0f);
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		w = width_;
		h = height_;
	}
	std::string DescribeText() const override { return description_; }

private:
	float width_;
	float height_;
	std::string description_;
	std::function<void(UIContext &, const Bounds &)> draw_;
	bool plain_ = false;
};

class PanelPill : public UI::Clickable {
public:
	PanelPill(ImageID icon, std::string_view text) : UI::Clickable(new UI::LinearLayoutParams(UI::WRAP_CONTENT, UI::WRAP_CONTENT)), icon_(icon), text_(text) {}
	void Draw(UIContext &dc) override {
		const uint32_t ink = Astro::Ink(dc);
		if (HasFocus()) {
			dc.FillRoundRect(UI::Drawable(ink), bounds_.Expand(2.0f), 16.0f);
			dc.FillRoundRect(UI::Drawable(colorAlpha(dc.GetTheme().popupStyle.background.color, 1.0f)), bounds_, 16.0f);
		}
		dc.FillRoundRect(UI::Drawable(colorAlpha(ink, down_ ? 0.25f : 0.1f)), bounds_, 16.0f);
		Astro::Icon(dc, icon_, bounds_.x + 20.0f, bounds_.centerY(), 17.0f, ink);
		dc.DrawText(Astro::Font(15), text_, bounds_.x + 35.0f, bounds_.centerY(), ink, ALIGN_VCENTER);
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		dc.MeasureText(Astro::Font(15), 1.0f, 1.0f, text_, &w, &h, 0);
		w += 49.0f;
		h = 34.0f;
	}
	std::string DescribeText() const override { return text_; }

private:
	ImageID icon_;
	std::string text_;
};

class HomePanelScreen : public UIDialogScreen {
public:
	HomePanelScreen(HomePanelData data) : data_(std::move(data)) {
		start_ = time_now_d();
		for (const std::string &file : g_recentFiles.GetRecentFiles()) {
			recent_.push_back(Path(file));
		}
		for (const std::string &file : g_Config.vFavoriteGames) {
			favorites_.push_back(Path(file));
		}
		// Adding up the files can take a while, on a phone's storage.
		storage_ = std::make_shared<Storage>();
		std::thread([storage = storage_, saves = GetSysDirectory(DIRECTORY_SAVEDATA), states = GetSysDirectory(DIRECTORY_SAVESTATE), shots = GetSysDirectory(DIRECTORY_SCREENSHOT), root = GetSysDirectory(DIRECTORY_PSP)]() {
			int64_t space = 0;
			if (free_disk_space(root, space)) {
				storage->free = space;
			}
			storage->bytes[0] = Size(saves);
			storage->bytes[1] = Size(states);
			storage->bytes[2] = Size(shots);
			storage->ready = true;
		}).detach();
	}

	const char *tag() const override { return "HomePanel"; }
	bool isTransparent() const override { return true; }

	void TriggerFinish(DialogResult result) override {
		// Slide down first.
		if (closing_ == 0.0) {
			closing_ = time_now_d();
			result_ = result;
		}
	}

	void update() override {
		UIDialogScreen::update();
		if (closing_ != 0.0 && !finished_ && time_now_d() - closing_ > CLOSE_TIME) {
			finished_ = true;
			UIDialogScreen::TriggerFinish(result_);
			if (after_) {
				after_();
			}
		}
	}

	bool touch(const TouchInput &touch) override {
		if ((touch.flags & TouchInputFlags::DOWN) && sheet_ && touch.y < sheet_->GetBounds().y) {
			TriggerFinish(DR_BACK);
			return true;
		}
		return UIDialogScreen::touch(touch);
	}

	ScreenRenderFlags render(ScreenRenderMode mode) override {
		if (sheetParams_) {
			sheetParams_->bottom = MARGIN - (1.0f - Openness()) * (g_display.dp_yres);
		}
		return UIDialogScreen::render(mode);
	}

protected:
	void DrawBackground(UIContext &dc) override {
		const float open = Openness();
		dc.BeginNoTex();
		dc.Draw()->RectVGradient(0.0f, 0.0f, g_display.dp_xres, g_display.dp_yres, colorAlpha(0, 0.15f * open), colorAlpha(0, 0.8f * open));
		dc.Flush();
		dc.Begin();
	}

	void CreateViews() override {
		using namespace UI;
		auto mm = GetI18NCategory(I18NCat::MAINMENU);
		const float s = Astro::Scale();
		const float gap = 8.0f;
		const float tall = std::max(236.0f * s, 176.0f);

		root_ = new AnchorLayout(new LayoutParams(FILL_PARENT, FILL_PARENT));
		static_cast<AnchorLayout *>(root_)->Overflow(true);
		sheetParams_ = new AnchorLayoutParams(FILL_PARENT, WRAP_CONTENT, MARGIN * 1.5f, NONE, MARGIN * 1.5f, -2000.0f);
		sheet_ = root_->Add(new Sheet(sheetParams_));
		sheet_->SetSpacing(0.0f);
		sheet_->SetPadding(Margins(20, 0, 20, 14));

		sheet_->Add(new PanelHandle(new LinearLayoutParams(FILL_PARENT, 24.0f)))->OnClick.Add([this](UI::EventParams &) { TriggerFinish(DR_BACK); });
		TextView *title = sheet_->Add(new TextView(mm->T("Your panel"), ALIGN_LEFT, true, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(0, 0, 0, 8))));
		title->SetTextSize(TextSize::Small);

		LinearLayout *grid = sheet_->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, tall)));
		grid->SetSpacing(gap);
		const float w = (g_display.dp_xres - MARGIN * 3.0f - 40.0f - gap * 3.0f) / 4.0f;
		auto column = [&]() {
			LinearLayout *c = grid->Add(new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(w, tall)));
			c->SetSpacing(gap);
			return c;
		};

		// The collection, the time played and the storage.
		LinearLayout *c1 = column();
		const float third = (tall - gap * 2.0f) / 3.0f;
		c1->Add(new PanelCard(w, third, mm->T("Games played"), [this](UIContext &dc, const Bounds &b) { DrawCollection(dc, b); }));
		c1->Add(new PanelCard(w, third, mm->T("Play time"), [this](UIContext &dc, const Bounds &b) { DrawPlayTime(dc, b); }))->OnClick.Add([this](UI::EventParams &) { data_.openDetails(); });
		c1->Add(new PanelCard(w, third, mm->T("Storage"), [this](UIContext &dc, const Bounds &b) { DrawStorage(dc, b); }))->OnClick.Add([this](UI::EventParams &) { data_.openSaves(); });

		// The saves, over the selected game's art.
		LinearLayout *c2 = column();
		c2->Add(new PanelCard(w, tall, mm->T("My saves"), [this](UIContext &dc, const Bounds &b) {
			auto mm = GetI18NCategory(I18NCat::MAINMENU);
			DrawArt(dc, data_.selected, b);
			Astro::Icon(dc, ImageID("I_FILE_SAVE"), b.x + 20.0f, b.y2() - 20.0f, 16.0f, 0xFFFFFFFF);
			dc.DrawText(Astro::Font(16, FontStyleFlags::Bold), mm->T("My saves"), b.x + 34.0f, b.y2() - 20.0f, 0xFFFFFFFF, ALIGN_VCENTER);
		}))->OnClick.Add([this](UI::EventParams &) { data_.openSaves(); });

		// Continue playing, and the favorites.
		LinearLayout *c3 = column();
		const float bottom = std::max(52.0f, tall * 0.29f);
		const Path last = recent_.empty() ? Path() : recent_[0];
		c3->Add(new PanelCard(w, tall - bottom - gap, mm->T("Continue playing"), [this, last](UIContext &dc, const Bounds &b) {
			auto mm = GetI18NCategory(I18NCat::MAINMENU);
			DrawArt(dc, last, b);
			Astro::Icon(dc, ImageID("I_PLAY"), b.x + 16.0f, b.y2() - 38.0f, 10.0f, 0xD0FFFFFF);
			dc.DrawText(Astro::Font(13), mm->T("Continue playing"), b.x + 26.0f, b.y2() - 38.0f, 0xD0FFFFFF, ALIGN_VCENTER);
			Line(dc, last.empty() ? std::string(mm->T("Nothing yet")) : Astro::GameTitle(last), Bounds(b.x + 12.0f, b.y2() - 30.0f, b.w - 24.0f, 22.0f), Astro::Font(16, FontStyleFlags::Bold), 0xFFFFFFFF);
		}))->OnClick.Add([this, last](UI::EventParams &) { Play(last); });
		const Path favorite = favorites_.empty() ? Path() : favorites_[0];
		c3->Add(new PanelCard(w, bottom, mm->T("Favorites"), [this, favorite](UIContext &dc, const Bounds &b) {
			auto mm = GetI18NCategory(I18NCat::MAINMENU);
			const float size = b.h - 16.0f;
			const Bounds thumb(b.x + 8.0f, b.y + 8.0f, size, size);
			if (favorite.empty()) {
				dc.FillRoundRect(UI::Drawable(colorAlpha(Astro::Ink(dc), 0.08f)), thumb, 8.0f);
				Astro::Star(dc, thumb.centerX(), thumb.centerY(), 9.0f, colorAlpha(Astro::Ink(dc), 0.5f), false);
			} else {
				Astro::SquareCover(dc, Astro::GameIcon(dc, favorite), favorite, thumb, 6.0f, 1.0f);
			}
			const float x = thumb.x2() + 10.0f;
			Astro::Star(dc, x + 5.0f, b.centerY() - 10.0f, 6.0f, 0xFF4DD3FC, true);
			dc.DrawText(Astro::Font(13), mm->T("Favorites"), x + 15.0f, b.centerY() - 10.0f, colorAlpha(Astro::Ink(dc), 0.65f), ALIGN_VCENTER);
			Line(dc, favorite.empty() ? std::string(mm->T("None yet")) : Astro::GameTitle(favorite), Bounds(x, b.centerY(), b.x2() - x - 8.0f, 22.0f), Astro::Font(15, FontStyleFlags::Bold), Astro::Ink(dc));
		}))->OnClick.Add([this, favorite](UI::EventParams &) { Play(favorite); });

		// The last few games.
		LinearLayout *c4 = column();
		c4->SetSpacing(0.0f);
		c4->SetBG(UI::Drawable(0));
		const float head = 28.0f;
		PanelCard *header = c4->Add(new PanelCard(w, head, "", [](UIContext &dc, const Bounds &b) {
			auto mm = GetI18NCategory(I18NCat::MAINMENU);
			dc.DrawTextRectSqueeze(Astro::Font(16, FontStyleFlags::Bold), mm->T("Played recently"), Bounds(b.x + 6.0f, b.y, b.w - 8.0f, b.h), Astro::Ink(dc), ALIGN_VCENTER);
		}));
		header->SetPlain(true);
		header->SetEnabled(false);
		const float row = (tall - head) / 3.0f;
		for (size_t i = 0; i < recent_.size() && i < 3; i++) {
			const Path game = recent_[i];
			PanelCard *card = c4->Add(new PanelCard(w, row, Astro::GameTitle(game), [game](UIContext &dc, const Bounds &b) {
				const float size = std::min(b.h - 10.0f, 44.0f);
				Astro::SquareCover(dc, Astro::GameIcon(dc, game), game, Bounds(b.x + 6.0f, b.centerY() - size * 0.5f, size, size), 6.0f, 1.0f);
				const float x = b.x + size + 16.0f;
				Line(dc, Astro::GameTitle(game), Bounds(x, b.centerY() - 20.0f, b.x2() - x - 6.0f, 20.0f), Astro::Font(15), Astro::Ink(dc));
				std::shared_ptr<GameInfo> info = g_gameInfoCache->GetInfo(nullptr, game, GameInfoFlags::PARAM_SFO);
				if (info->Ready(GameInfoFlags::PARAM_SFO)) {
					Line(dc, info->id, Bounds(x, b.centerY(), b.x2() - x - 6.0f, 18.0f), Astro::Font(12), colorAlpha(Astro::Ink(dc), 0.5f));
				}
			}));
			card->SetPlain(true);
			card->OnClick.Add([this, game](UI::EventParams &) { Play(game); });
		}

		ScrollView *actionScroll = sheet_->Add(new ScrollView(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, 38.0f, Margins(0, 12, 0, 0))));
		LinearLayout *actions = actionScroll->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(WRAP_CONTENT, FILL_PARENT)));
		actions->SetPadding(Margins(2, 2, 2, 2));
		actions->SetSpacing(8.0f);
		for (const HomePanelAction &action : data_.actions) {
			actions->Add(new PanelPill(action.icon, action.text))->OnClick.Add([this, action](UI::EventParams &) {
				if (action.close) {
					after_ = action.run;
					TriggerFinish(DR_OK);
				} else {
					action.run();
				}
			});
		}
		root_->SetDefaultFocusView(c3);
	}

private:
	static constexpr float MARGIN = 12.0f;
	static constexpr double OPEN_TIME = 0.4;
	static constexpr double CLOSE_TIME = 0.2;

	struct Storage {
		std::atomic<int64_t> free{ -1 };
		std::atomic<uint64_t> bytes[3]{};
		std::atomic<bool> ready{ false };
	};

	class Sheet : public UI::LinearLayout {
	public:
		Sheet(UI::LayoutParams *params) : UI::LinearLayout(ORIENT_VERTICAL, params) {}
		void Draw(UIContext &dc) override {
			const uint32_t ink = Astro::Ink(dc);
			dc.FillRoundRect(UI::Drawable(colorBlend(ink, dc.GetTheme().popupStyle.background.color, 0.1f) | 0xFF000000), bounds_.Expand(1.0f), 24.0f);
			dc.FillRoundRect(UI::Drawable(dc.GetTheme().popupStyle.background.color), bounds_, 24.0f);
			dc.Flush();
			UI::LinearLayout::Draw(dc);
		}
	};

	class PanelHandle : public UI::Clickable {
	public:
		PanelHandle(UI::LayoutParams *params) : UI::Clickable(params) {}
		void Draw(UIContext &dc) override {
			dc.FillRoundRect(UI::Drawable(colorAlpha(Astro::Ink(dc), HasFocus() || down_ ? 0.9f : 0.3f)), Bounds::FromCenterWH(bounds_.centerX(), bounds_.centerY(), 56.0f, 5.0f), 8.0f);
		}
		std::string DescribeText() const override { return "Close"; }
	};

	static uint64_t Size(const Path &path) {
		return File::Exists(path) ? File::ComputeRecursiveDirectorySize(path) : 0;
	}

	float Openness() const {
		if (closing_ != 0.0) {
			const float t = std::clamp((float)((time_now_d() - closing_) / CLOSE_TIME), 0.0f, 1.0f);
			return 1.0f - t * t;
		}
		const float t = std::clamp((float)((time_now_d() - start_) / OPEN_TIME), 0.0f, 1.0f);
		return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
	}

	void Play(const Path &path) {
		if (path.empty()) {
			return;
		}
		after_ = [play = data_.play, path]() { play(path); };
		TriggerFinish(DR_OK);
	}

	static void Line(UIContext &dc, std::string_view text, const Bounds &b, const FontStyle &font, uint32_t color) {
		dc.PushScissor(b);
		dc.DrawText(font, text, b.x, b.centerY(), color, ALIGN_VCENTER);
		dc.PopScissor();
	}

	static void DrawArt(UIContext &dc, const Path &path, const Bounds &b) {
		if (path.empty()) {
			Astro::RoundedShade(dc, b, 12.0f, 0.5f);
			return;
		}
		Draw::Texture *art = Astro::GameArt(dc, path);
		if (!art) {
			art = Astro::GameIcon(dc, path);
		}
		if (art) {
			Astro::RoundedTexture(dc, art, b, 12.0f, 0xFFFFFFFF);
		} else {
			Astro::RoundedGradient(dc, b, 12.0f, Astro::PathColor(path), 0xFF140D0D, 1.0f);
		}
		Astro::RoundedShade(dc, b, 12.0f, 0.9f);
	}

	int PlayedCount() {
		const double now = time_now_d();
		if (countedAt_ == 0.0 || now - countedAt_ > 1.0) {
			countedAt_ = now;
			played_ = 0;
			// Don't go reading a huge collection just for this.
			for (size_t i = 0; i < data_.games.size() && i < 200; i++) {
				std::shared_ptr<GameInfo> info = g_gameInfoCache->GetInfo(nullptr, data_.games[i], GameInfoFlags::PARAM_SFO);
				if (info->Ready(GameInfoFlags::PARAM_SFO) && !info->id.empty() && g_Config.TimeTracker().GetPlayedSeconds(info->id) > 0) {
					played_++;
				}
			}
		}
		return played_;
	}

	void DrawCollection(UIContext &dc, const Bounds &b) {
		auto mm = GetI18NCategory(I18NCat::MAINMENU);
		const uint32_t ink = Astro::Ink(dc);
		const int total = (int)std::min(data_.games.size(), (size_t)200);
		const int played = PlayedCount();
		const float x = b.x + 12.0f, w = b.w - 24.0f;
		const struct { int count; uint32_t color; } counts[3] = { { (int)data_.games.size(), 0xFFAFA39C }, { (int)recent_.size(), 0xFF24BFFB }, { (int)favorites_.size(), 0xFF99D334 } };
		for (int i = 0; i < 3; i++) {
			const float cx = x + (w - 26.0f) * i * 0.5f;
			Astro::Dot(dc, cx + 4.0f, b.y + 15.0f, 4.0f, counts[i].color);
			dc.DrawText(Astro::Font(15, FontStyleFlags::Bold), StringFromFormat("%d", counts[i].count), cx + 13.0f, b.y + 15.0f, ink, ALIGN_VCENTER);
		}
		const float progress = total > 0 ? (float)played / total : 0.0f;
		dc.DrawText(Astro::Font(12), mm->T("Games played"), x, b.y2() - 20.0f, colorAlpha(ink, 0.6f), ALIGN_VCENTER);
		dc.DrawText(Astro::Font(12), StringFromFormat("%d%%", (int)(progress * 100.0f + 0.5f)), x + w, b.y2() - 20.0f, colorAlpha(ink, 0.6f), ALIGN_VCENTER | ALIGN_RIGHT);
		dc.Flush();
		dc.BeginNoTex();
		dc.Draw()->Rect(x, b.y2() - 10.0f, w, 4.0f, colorAlpha(ink, 0.12f));
		dc.Draw()->Rect(x, b.y2() - 10.0f, w * progress, 4.0f, ink);
		dc.Flush();
		dc.Begin();
	}

	void DrawPlayTime(UIContext &dc, const Bounds &b) {
		auto mm = GetI18NCategory(I18NCat::MAINMENU);
		const uint32_t ink = Astro::Ink(dc);
		int seconds = 0;
		if (!data_.selected.empty()) {
			std::shared_ptr<GameInfo> info = g_gameInfoCache->GetInfo(nullptr, data_.selected, GameInfoFlags::PARAM_SFO);
			if (info->Ready(GameInfoFlags::PARAM_SFO)) {
				seconds = g_Config.TimeTracker().GetPlayedSeconds(info->id);
			}
		}
		const int all = g_Config.TimeTracker().GetTotalPlayedSeconds();
		const float share = all > 0 ? (float)seconds / all : 0.0f;
		const float r = b.h * 0.5f - 11.0f;
		const float cx = b.x + 12.0f + r;
		Astro::Ring(dc, cx, b.centerY(), r, 4.0f, 0.0f, 1.0f, colorAlpha(ink, 0.12f));
		Astro::Ring(dc, cx, b.centerY(), r, 4.0f, 0.0f, share, 0xFF24BFFB);
		dc.DrawText(Astro::Font(12, FontStyleFlags::Bold), StringFromFormat("%d%%", (int)(share * 100.0f + 0.5f)), cx, b.centerY(), ink, ALIGN_CENTER);
		const Bounds text(cx + r + 12.0f, b.y, b.x2() - cx - r - 20.0f, b.h);
		Line(dc, mm->T("Play time"), Bounds(text.x, b.centerY() - 20.0f, text.w, 20.0f), Astro::Font(15, FontStyleFlags::Bold), ink);
		const std::string time = StringFromFormat("%dh %02dmin", seconds / 3600, (seconds / 60) % 60) + " / " + StringFromFormat("%dh %02dmin", all / 3600, (all / 60) % 60);
		dc.DrawTextRectSqueeze(Astro::Font(12), time, Bounds(text.x, b.centerY(), text.w, 18.0f), colorAlpha(ink, 0.6f), ALIGN_VCENTER);
	}

	void DrawStorage(UIContext &dc, const Bounds &b) {
		auto mm = GetI18NCategory(I18NCat::MAINMENU);
		const uint32_t ink = Astro::Ink(dc);
		static const uint32_t colors[3] = { 0xFFFAA560, 0xFFB672F4, 0xFF99D334 };
		const float r = b.h * 0.5f - 9.0f;
		const float cx = b.x2() - 10.0f - r;
		uint64_t used = 0;
		for (int i = 0; i < 3; i++) {
			used += storage_->bytes[i];
		}
		Astro::Ring(dc, cx, b.centerY(), r, 4.0f, 0.0f, 1.0f, colorAlpha(ink, 0.12f));
		float from = 0.0f;
		for (int i = 0; i < 3 && used > 0; i++) {
			const float to = from + (float)((double)storage_->bytes[i] / used);
			Astro::Ring(dc, cx, b.centerY(), r, 4.0f, from, to, colors[i]);
			from = to;
		}
		dc.DrawTextRectSqueeze(Astro::Font(10, FontStyleFlags::Bold), storage_->ready ? NiceSizeFormat(used) : "...", Bounds(cx - r + 4.0f, b.centerY() - 10.0f, r * 2.0f - 8.0f, 20.0f), ink, ALIGN_CENTER);
		const float w = cx - r - b.x - 18.0f;
		dc.DrawTextRectSqueeze(Astro::Font(15, FontStyleFlags::Bold), mm->T("Storage"), Bounds(b.x + 12.0f, b.centerY() - 20.0f, w, 20.0f), ink, ALIGN_VCENTER);
		const int64_t free = storage_->free;
		if (free >= 0) {
			dc.DrawTextRectSqueeze(Astro::Font(12), NiceSizeFormat(free) + " " + std::string(mm->T("free")), Bounds(b.x + 12.0f, b.centerY(), w, 18.0f), colorAlpha(ink, 0.6f), ALIGN_VCENTER);
		}
	}

	HomePanelData data_;
	std::vector<Path> recent_;
	std::vector<Path> favorites_;
	std::shared_ptr<Storage> storage_;
	Sheet *sheet_ = nullptr;
	UI::AnchorLayoutParams *sheetParams_ = nullptr;
	std::function<void()> after_;
	double start_ = 0.0;
	double closing_ = 0.0;
	double countedAt_ = 0.0;
	int played_ = 0;
	bool finished_ = false;
	DialogResult result_ = DR_BACK;
};
