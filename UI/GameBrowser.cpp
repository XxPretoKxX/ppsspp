// Copyright (c) 2013- PPSSPP Project.

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License 2.0 for more details.

// A copy of the GPL 2.0 should have been included with the program.
// If not, see http://www.gnu.org/licenses/

// Official git repository and contact information can be found at
// https://github.com/hrydgard/ppsspp and http://www.ppsspp.org/.

#include <algorithm>
#include <cmath>

#include "ppsspp_config.h"

#include "Common/System/Display.h"
#include "Common/UI/Context.h"
#include "Common/UI/View.h"
#include "Common/UI/ViewGroup.h"
#include "Common/UI/Root.h"
#include "Common/UI/ScreenManager.h"

#include "Common/Net/URL.h"
#include "Common/File/FileUtil.h"
#include "Common/TimeUtil.h"
#include "Common/StringUtils.h"
#include "Common/System/OSD.h"
#include "Common/Data/Encoding/Utf8.h"
#include "Core/System.h"
#include "Core/Util/RecentFiles.h"
#include "Core/HLE/sceCtrl.h"
#include "Core/ELF/PBPReader.h"
#include "Core/FileLoaders/PS1EbootFileLoader.h"
#include "Core/Loaders.h"

#include "UI/GameBrowser.h"
#include "UI/GameButton.h"
#include "UI/RoundButton.h"
#include "UI/AstroDraw.h"
#include "UI/HomePanel.h"
#include "UI/MiscScreens.h"
#include "Common/System/Display.h"
#include "UI/RemoteISOScreen.h"
#include "UI/SavedataScreen.h"
#include "UI/ControlMappingScreen.h"
#include "UI/GameInfoCache.h"
#include "UI/RetroAchievementScreens.h"
#include "Common/Data/Color/RGBAUtil.h"
#include "Common/Data/Text/Parsers.h"
#include "Common/File/DiskFree.h"
#include "Common/UI/ScrollView.h"
#include "Core/KeyMap.h"
#include "Core/RetroAchievements.h"
#include "UI/Store.h"
#include "UI/UploadScreen.h"
#include "UI/Background.h"
#include "Core/Config.h"
#include "Common/Data/Text/I18n.h"
#include "Core/Util/DarwinFileSystemServices.h" // For the browser

// Folders get bigger lines too, though not as big as the games.
static constexpr float LIST_FOLDER_H = 50.0f;

// The home screen's left and right margins.
static constexpr int HOME_MARGIN = 28;

GameBrowser::GameBrowser(int token, const Path &path, BrowseFlags browseFlags, bool portrait, int *viewMode, ScreenManager *screenManager, std::string_view lastText, std::string_view lastLink, UI::LayoutParams *layoutParams)
	: LinearLayout(ORIENT_VERTICAL, layoutParams), viewMode_(viewMode), browseFlags_(browseFlags), portrait_(portrait), lastText_(lastText), lastLink_(lastLink), screenManager_(screenManager), token_(token) {
	using namespace UI;
	path_.SetUserAgent(StringFromFormat("PPSSPP/%s", PPSSPP_GIT_VERSION));
	Path memstickRoot = GetSysDirectory(DIRECTORY_MEMSTICK_ROOT);
	aliasMatch_ = memstickRoot;
	if (memstickRoot == GetSysDirectory(DIRECTORY_PSP)) {
		aliasDisplay_ = "ms:/PSP/";
	} else {
		aliasDisplay_ = "ms:/";
	}
	if (System_GetPropertyBool(SYSPROP_LIMITED_FILE_BROWSING) &&
		(path.Type() == PathType::NATIVE || path.Type() == PathType::CONTENT_URI)) {
		// Note: We don't restrict if the path is HTTPS, otherwise remote disc streaming breaks!
		path_.RestrictToRoot(GetSysDirectory(DIRECTORY_MEMSTICK_ROOT));
	}
	path_.SetPath(path);
	Refresh();
}

void GameBrowser::FocusGame(const Path &GetPath) {
	// If the button's still there, just focus it. That keeps the search results and scroll position.
	if (gameList_) {
		for (int i = 0; i < gameList_->GetNumSubviews(); i++) {
			GameButton *button = dynamic_cast<GameButton *>(gameList_->GetViewByIndex(i));
			if (button && button->GetPath() == GetPath && button->GetVisibility() == UI::V_VISIBLE) {
				button->SetFocus(UI::FocusFlags::CAUSE_RESTORE);
				return;
			}
		}
	}
	// Otherwise, Refresh focuses it when it recreates the buttons.
	focusPath_ = GetPath;
	refreshPending_ = true;
}

void GameBrowser::SetPath(const Path &path) {
	path_.SetPath(path);
	g_Config.currentDirectory = path_.GetPath();
	refreshPending_ = true;
}

bool GameBrowser::Touch(const TouchInput &input) {
	if (input.flags & TouchInputFlags::MOUSE) {
		// The browser can extend past the scroll view it's in, so check that too.
		mouseHover_ = bounds_.Contains(input.x, input.y) && (!Parent() || Parent()->GetBounds().Contains(input.x, input.y));
	}
	return LinearLayout::Touch(input);
}

float *GameBrowserIconScale(GameBrowserViewMode viewMode) {
	return viewMode == GameBrowserViewMode::GRID ? &g_Config.fGameGridScale : &g_Config.fGameListScale;
}

// Draw notices the change and refreshes every browser.
void StepGameBrowserIconScale(GameBrowserViewMode viewMode, bool bigger) {
	float *scale = GameBrowserIconScale(viewMode);
	if (bigger) {
		*scale = std::min(*scale * 1.25f, MAX_GAME_GRID_SCALE);
	} else {
		*scale = std::max(*scale / 1.25f, MIN_GAME_GRID_SCALE);
	}
}

bool GameBrowser::Key(const KeyInput &input) {
	// Ctrl+wheel and Ctrl+Plus/Minus (Cmd on Apple platforms) change the icon size, like zooming in a
	// file manager.
	const bool zoomMod = (input.flags & KeyInputFlags::DOWN) && (input.flags & KEY_MOD_SHORTCUT);
	if (zoomMod && mouseHover_ && (input.keyCode == NKCODE_EXT_MOUSEWHEEL_UP || input.keyCode == NKCODE_EXT_MOUSEWHEEL_DOWN)) {
		// A touchpad sends a stream of small deltas, so add them up and step once per notch's worth.
		int delta = (input.flags & KeyInputFlags::HAS_WHEEL_DELTA) ? input.Delta() : WHEEL_DELTA_PER_NOTCH;
		// Zoom by the fingers' direction (up is bigger), whatever the natural scrolling setting.
		if ((input.keyCode == NKCODE_EXT_MOUSEWHEEL_DOWN) != ((input.flags & KeyInputFlags::WHEEL_FLIPPED) != 0)) {
			delta = -delta;
		}
		// Start over on a change of direction, or when a leftover is from an earlier gesture.
		const double now = time_now_d();
		if ((delta > 0) != (wheelZoomAccum_ > 0) || now - lastWheelZoomTime_ > 0.5) {
			wheelZoomAccum_ = 0;
		}
		lastWheelZoomTime_ = now;
		wheelZoomAccum_ += delta;
		while (wheelZoomAccum_ >= WHEEL_DELTA_PER_NOTCH) {
			StepGameBrowserIconScale(ViewMode(), true);
			wheelZoomAccum_ -= WHEEL_DELTA_PER_NOTCH;
		}
		while (wheelZoomAccum_ <= -WHEEL_DELTA_PER_NOTCH) {
			StepGameBrowserIconScale(ViewMode(), false);
			wheelZoomAccum_ += WHEEL_DELTA_PER_NOTCH;
		}
		return true;
	}
	if (zoomMod) {
		// Plus is shifted on most layouts, so accept the key it shares (Equals on US layouts) too.
		switch (input.keyCode) {
		case NKCODE_PLUS:
		case NKCODE_EQUALS:
		case NKCODE_NUMPAD_ADD:
			StepGameBrowserIconScale(ViewMode(), true);
			return true;
		case NKCODE_MINUS:
		case NKCODE_NUMPAD_SUBTRACT:
			StepGameBrowserIconScale(ViewMode(), false);
			return true;
		default:
			break;
		}
	}

	// Alt+Up goes to the parent directory, as in file managers.
	if ((input.flags & KeyInputFlags::DOWN) && (input.flags & KeyInputFlags::ModAlt) && input.keyCode == NKCODE_DPAD_UP && input.deviceId == DEVICE_ID_KEYBOARD) {
		if ((browseFlags_ & BrowseFlags::NAVIGATE) && path_.CanNavigateUp()) {
			NavigateUp();
			return true;
		}
	}

	// Backspace with no search going also goes to the parent directory, as in file managers. Never on
	// a repeat, or holding it would climb to the root (or carry on up after clearing a search). Not
	// every platform flags repeats, so this also tracks whether it's held.
	if (input.keyCode == NKCODE_DEL && input.deviceId == DEVICE_ID_KEYBOARD) {
		if (input.flags & KeyInputFlags::UP) {
			backspaceHeld_ = false;
		} else if (input.flags & KeyInputFlags::DOWN) {
			const bool repeat = backspaceHeld_ || (input.flags & KeyInputFlags::IS_REPEAT);
			backspaceHeld_ = true;
			if (!repeat && search_.searchFilter.empty() && (browseFlags_ & BrowseFlags::NAVIGATE) && path_.CanNavigateUp()) {
				NavigateUp();
				return true;
			}
		}
	}

	bool retval = LinearLayout::Key(input);
	if (retval) {
		return true;
	}

	return search_.Key(gameList_, input);
}

void GameBrowser::SetSearchFilter(const std::string &filter, bool setKeyboardFocus) {
	search_.searchFilter = filter;
	// We don't refresh because game info loads asynchronously anyway.
	search_.ApplySearchFilter(gameList_, setKeyboardFocus);
}

GameBrowserViewMode GameBrowser::ViewMode() const {
	// Anything else is the list, including 2 (the old large list).
	return *viewMode_ == (int)GameBrowserViewMode::GRID ? GameBrowserViewMode::GRID : GameBrowserViewMode::LIST;
}

void GameBrowser::LayoutChange(UI::EventParams &e) {
	*viewMode_ = e.a;
	refreshPending_ = true;
}

void GameBrowser::BrowseClick(UI::EventParams &e) {
	auto mm = GetI18NCategory(I18NCat::MAINMENU);
	System_BrowseForFolder(token_, mm->T("Choose folder"), path_.GetPath(), [this](std::string_view filename, int) {
		SetPath(Path(filename));
	});
}

void GameBrowser::StorageClick(UI::EventParams &e) {
	std::vector<std::string> storageDirs = System_GetPropertyStringVec(SYSPROP_ADDITIONAL_STORAGE_DIRS);
	if (storageDirs.empty()) {
		// Shouldn't happen - this button shouldn't be clickable.
		return;
	}
	if (storageDirs.size() == 1) {
		SetPath(Path(storageDirs[0]));
	} else {
		// TODO: We should popup a dialog letting the user choose one.
		SetPath(Path(storageDirs[0]));
	}
}

void GameBrowser::OnHomeClick(UI::EventParams &e) {
	if (path_.GetPath().Type() == PathType::CONTENT_URI) {
		Path rootPath = path_.GetPath().GetRootVolume();
		if (rootPath != path_.GetPath()) {
			SetPath(rootPath);
			return;
		}
		if (System_GetPropertyBool(SYSPROP_ANDROID_SCOPED_STORAGE)) {
			// There'll be no sensible home, ignore.
			return;
		}
	}

	SetPath(HomePath());
}

// TODO: This doesn't make that much sense for Android, especially after scoped storage..
// Maybe we should have no home directory in this case. Or it should just navigate to the root
// of the current folder tree.
Path GameBrowser::HomePath() {
	if (!homePath_.empty()) {
		return homePath_;
	}
#if PPSSPP_PLATFORM(ANDROID) || PPSSPP_PLATFORM(SWITCH) || PPSSPP_PLATFORM(WINDOWS) || PPSSPP_PLATFORM(UWP) || PPSSPP_PLATFORM(IOS)
	return g_Config.memStickDirectory;
#else
	return Path(getenv("HOME"));
#endif
}

void GameBrowser::PinToggleClick(UI::EventParams &e) {
	auto &pinnedPaths = g_Config.vPinnedPaths;
	const std::string path = File::ResolvePath(path_.GetPath().ToString());
	if (IsCurrentPathPinned()) {
		pinnedPaths.erase(std::remove(pinnedPaths.begin(), pinnedPaths.end(), path), pinnedPaths.end());
	} else {
		pinnedPaths.push_back(path);
	}
	refreshPending_ = true;
}

// Whether UmdMount takes it: a PSP disc image (also a UMD video, or a PSN game's ISO in an EBOOT.PBP),
// or a disc's files in a directory.
static bool IsUmdPath(const Path &path, bool isDirectory) {
	if (!isDirectory) {
		const std::string ext = path.GetFileExtension();
		// Trusted by name, since opening every image would make big folders slow to list.
		if (ext == ".iso" || ext == ".cso") {
			return true;
		}
		// A CHD can hold a PS1 disc, and a PBP can be homebrew or a PS1 game.
		if (ext != ".chd" && ext != ".pbp") {
			return false;
		}
	}
	std::unique_ptr<FileLoader> loader(ConstructFileLoader(path));
	std::string error;
	switch (Identify_File(loader.get(), &error)) {
	case IdentifiedFileType::PSP_ISO:
	case IdentifiedFileType::PSP_ISO_NP:
	case IdentifiedFileType::PSP_DISC_DIRECTORY:
	case IdentifiedFileType::PSP_UMD_VIDEO_ISO:
		return true;
	default:
		return false;
	}
}

bool GameBrowser::HasSpecialFiles(std::vector<Path> &filenames) {
	if (path_.GetPath().ToString() == "!RECENT") {
		filenames.clear();
		for (auto &str : g_recentFiles.GetRecentFiles()) {
			Path path(str);
			if ((browseFlags_ & BrowseFlags::UMDS_ONLY) && !IsUmdPath(path, File::IsDirectory(path))) {
				continue;
			}
			filenames.push_back(path);
		}
		return true;
	}
	if (path_.GetPath().ToString() == "!FAVORITES") {
		filenames.clear();
		favoritesShown_ = g_Config.vFavoriteGames;
		for (const std::string &game : favoritesShown_) {
			filenames.push_back(Path(game));
		}
		return true;
	}
	return false;
}

void GameBrowser::Update() {
	LinearLayout::Update();
	if (refreshPending_) {
		path_.Refresh();
	}
	if ((listingPending_ && path_.IsListingReady()) || refreshPending_) {
		Refresh();
		refreshPending_ = false;
	}
	if (search_.searchPending) {
		search_.ApplySearchFilter(gameList_, false);
	}
	if (centerFrames_ > 0 && carouselScroll_) {
		centerFrames_--;
		for (int i = 0; i < gameList_->GetNumSubviews(); i++) {
			GameButton *button = dynamic_cast<GameButton *>(gameList_->GetViewByIndex(i));
			if (button && button->GetPath() == selectedPath_) {
				carouselScroll_->ScrollToCenter(button);
				break;
			}
		}
	}
	UpdateSelectedInfo();
}

void GameBrowser::Measure(const UIContext &dc, UI::MeasureSpec horiz, UI::MeasureSpec vert) {
	// Under a popup (like the one with the icon size buttons), the screen isn't recreated or updated,
	// only laid out, so the grid picks up a new size here.
	if (gameGrid_) {
		gameGrid_->SetCellSize(150 * g_Config.fGameGridScale, 85 * g_Config.fGameGridScale);
	}
	LinearLayout::Measure(dc, horiz, vert);
}

void GameBrowser::Draw(UIContext &dc) {
	using namespace UI;

	if (lastScale_ != *GameBrowserIconScale(ViewMode()) || lastViewMode_ != ViewMode()) {
		refreshPending_ = true;
		// Keep the focus on the same game, as a keyboard zoom leaves it there.
		if (gameList_ && focusPath_.empty()) {
			for (int i = 0; i < gameList_->GetNumSubviews(); i++) {
				GameButton *button = dynamic_cast<GameButton *>(gameList_->GetViewByIndex(i));
				if (button && button->HasFocus()) {
					focusPath_ = button->GetPath();
					break;
				}
			}
		}
	}

	if (hasDropShadow_) {
		// Darken things behind.
		dc.FillRect(UI::Drawable(0x60000000), dc.GetBounds().Expand(dropShadowExpand_));
		float dropsize = 30.0f;
		dc.Draw()->DrawImage4Grid(dc.GetTheme().dropShadow4Grid,
			bounds_.x - dropsize, bounds_.y,
			bounds_.x2() + dropsize, bounds_.y2() + dropsize * 1.5f, 0xDF000000, 3.0f);
	}

	if (clip_) {
		dc.PushScissor(bounds_);
	}

	dc.FillRect(bg_, bounds_);
	for (View *view : views_) {
		if (view->GetVisibility() == V_VISIBLE) {
			// Check if bounds are in current scissor rectangle.
			if (dc.GetScissorBounds().Intersects(dc.TransformBounds(view->GetBounds())))
				view->Draw(dc);
		}
	}

	if (clip_) {
		dc.PopScissor();
	}
}

void GameBrowser::SetSearchBar(SearchBar *searchBar) {
	search_.searchBar = searchBar;
	search_.searchBar->OnCancel.Add([this](UI::EventParams &) {
		SetSearchFilter("", false);
	});
}

static bool IsValidPBP(const Path &path, bool allowHomebrew) {
	if (!File::Exists(path))
		return false;

	std::unique_ptr<FileLoader> loader(ConstructFileLoader(path));

	PBPReader pbp(loader.get());
	// Some old homebrew (like Ozone and Trig Wars) ships a plain ELF named EBOOT.PBP. It has no
	// PARAM.SFO, but Identify_File accepts it and it boots.
	if (pbp.IsELF()) {
		return true;
	}

	std::vector<u8> sfoData;
	if (!pbp.GetSubFile(PBP_PARAM_SFO, &sfoData))
		return false;

	ParamSFOData sfo;
	sfo.ReadSFO(sfoData);
	if (!allowHomebrew && sfo.GetValueString("DISC_ID").empty())
		return false;

	return true;
}

// AstroPlay: the selected game's name and details, over its art.
class HeroView : public UI::InertView {
public:
	HeroView(UI::LayoutParams *layoutParams) : UI::InertView(layoutParams) {}

	void SetGame(std::string_view label, std::string_view title) {
		label_ = label;
		title_ = title;
		start_ = time_now_d();
	}
	void SetChips(std::string_view playTime, std::string_view lastSave, bool hasSave) {
		playTime_ = playTime;
		lastSave_ = lastSave;
		hasSave_ = hasSave;
	}
	void Draw(UIContext &dc) override {
		const uint32_t color = dc.GetTheme().infoStyle.fgColor;
		// Fades and rises in when it changes.
		const float t = std::clamp((float)(time_now_d() - start_) / 0.35f, 0.0f, 1.0f);
		const float ease = t * (2.0f - t);
		const float x = bounds_.x;
		const float s = Astro::Scale();
		const float y = bounds_.y2() - ContentHeight() + (1.0f - ease) * 14.0f;
		const float w = std::min(bounds_.w, 760.0f);

		dc.DrawTextRectSqueeze(Astro::Font(14), Astro::Upper(label_), Bounds(x, y, w, 16.0f), colorAlpha(color, 0.75f * ease), ALIGN_VCENTER);
		const FontStyle titleFont = Astro::Font(50.0f * s, FontStyleFlags::Light);
		dc.DrawTextRectSqueeze(titleFont, title_, Bounds(x, y + 16.0f, w, 60.0f * s), colorAlpha(color, ease), ALIGN_VCENTER | FLAG_ELLIPSIZE_TEXT);

		const float chipY = bounds_.y2() - 27.0f + (1.0f - ease) * 14.0f;
		float chipX = x;
		if (!playTime_.empty()) {
			chipX += DrawChip(dc, playTime_, chipX, chipY, 0xFF24BFFB, ease) + 8.0f;
		}
		if (!lastSave_.empty()) {
			DrawChip(dc, lastSave_, chipX, chipY, hasSave_ ? 0xFF99D334 : color, ease);
		}
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		w = 300.0f;
		// All that's left of the screen: the rest is the top, the buttons, the covers with a title, and the handle.
		const float top = (Astro::TabsHaveOwnRow() ? 92.0f : 54.0f) + 12.0f;
		const float buttons = 46.0f + 8.0f + 6.0f;
		h = std::max(ContentHeight(), g_display.dp_yres - top - buttons - Astro::SelectedTileSize() - 38.0f - 18.0f);
	}
	std::string DescribeText() const override { return title_; }

private:
	static float ContentHeight() {
		return 16.0f + 60.0f * Astro::Scale() + 6.0f + 27.0f;
	}

	float DrawChip(UIContext &dc, std::string_view text, float x, float y, uint32_t color, float alpha) {
		// Same tint for the text on dark, but it needs the plain color on white.
		const uint32_t fg = dc.GetTheme().infoStyle.fgColor;
		const bool lightText = (fg & 0xFF) > 0x80;
		float w, h;
		dc.MeasureText(dc.GetTheme().uiFontTiny, 1.0f, 1.0f, text, &w, &h, 0);
		const Bounds chip(x, y, w + 24.0f, 26.0f);
		dc.FillRoundRect(UI::Drawable(colorAlpha(color, 0.2f * alpha)), chip, 12.0f);
		dc.Flush();
		dc.DrawText(dc.GetTheme().uiFontTiny, text, chip.centerX(), chip.centerY(), colorAlpha(lightText ? colorBlend(color, 0xFFFFFFFF, 0.6f) : fg, alpha), ALIGN_CENTER);
		return chip.w;
	}

	std::string label_;
	std::string title_;
	std::string playTime_;
	std::string lastSave_;
	bool hasSave_ = false;
	double start_ = 0.0;
};

// AstroPlay: the solid play button.
class PlayButton : public UI::Clickable {
public:
	PlayButton(UI::LayoutParams *layoutParams) : UI::Clickable(layoutParams) {}

	void Draw(UIContext &dc) override {
		using namespace UI;
		const uint32_t ink = Astro::Ink(dc);
		const uint32_t paper = dc.GetTheme().backgroundColor | 0xFF000000;
		if (HasFocus()) {
			dc.FillRoundRect(Drawable(colorAlpha(ink, 0.35f)), bounds_.Expand(4.0f), 24.0f);
		}
		dc.FillRoundRect(Drawable(down_ ? colorBlend(ink, paper, 0.8f) | 0xFF000000 : ink), bounds_, 24.0f);
		auto mm = GetI18NCategory(I18NCat::MAINMENU);
		float w, h;
		const FontStyle font = Astro::Font(19, FontStyleFlags::Bold);
		dc.MeasureText(font, 1.0f, 1.0f, mm->T("Play"), &w, &h, 0);
		const float x = bounds_.centerX() - (w + 24.0f) * 0.5f;
		Astro::Icon(dc, ImageID("I_PLAY"), x + 7.0f, bounds_.centerY(), 16.0f, paper);
		dc.DrawText(font, mm->T("Play"), x + 24.0f, bounds_.centerY(), paper, ALIGN_VCENTER);
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		w = 146.0f;
		h = 46.0f;
	}
	std::string DescribeText() const override {
		auto mm = GetI18NCategory(I18NCat::MAINMENU);
		return std::string(mm->T("Play"));
	}
};

class FavoriteButton : public UI::Clickable {
public:
	FavoriteButton(std::function<bool()> isFavorite) : UI::Clickable(new UI::LinearLayoutParams(UI::WRAP_CONTENT, UI::WRAP_CONTENT)), isFavorite_(isFavorite) {}
	void Draw(UIContext &dc) override {
		const uint32_t ink = Astro::Ink(dc);
		if (HasFocus()) {
			Astro::Ring(dc, bounds_.centerX(), bounds_.centerY(), bounds_.h * 0.5f + 2.0f, 2.0f, 0.0f, 1.0f, ink);
		}
		Astro::Dot(dc, bounds_.centerX(), bounds_.centerY(), bounds_.h * 0.5f, colorAlpha(ink, down_ ? 0.3f : 0.14f));
		const bool on = isFavorite_();
		Astro::Star(dc, bounds_.centerX(), bounds_.centerY(), 11.0f, on ? 0xFF4DD3FC : ink, on);
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		w = 46.0f;
		h = 46.0f;
	}
	std::string DescribeText() const override { return "Favorite"; }

private:
	std::function<bool()> isFavorite_;
};

// The tile at the end of the row, to add games.
class PlusTile : public UI::Clickable {
public:
	PlusTile() : UI::Clickable(new UI::LinearLayoutParams(UI::WRAP_CONTENT, UI::WRAP_CONTENT)) {}
	void Draw(UIContext &dc) override {
		const uint32_t ink = Astro::Ink(dc);
		if (HasFocus()) {
			dc.FillRoundRect(UI::Drawable(ink), bounds_.Expand(3.0f), 16.0f);
			dc.FillRoundRect(UI::Drawable(dc.GetTheme().backgroundColor), bounds_, 16.0f);
		}
		dc.FillRoundRect(UI::Drawable(colorAlpha(ink, down_ ? 0.25f : 0.1f)), bounds_, 16.0f);
		Astro::Icon(dc, ImageID("I_PLUS"), bounds_.centerX(), bounds_.centerY(), 30.0f, colorAlpha(ink, 0.8f));
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		w = h = Astro::TileSize();
	}
	std::string DescribeText() const override { return "Add"; }
};

// The little bar at the bottom of the screen that brings up the panel, by tapping it, dragging it or moving down to it.
class HandleView : public UI::Clickable {
public:
	HandleView(std::function<void()> open, UI::LayoutParams *layoutParams) : UI::Clickable(layoutParams), open_(open) {}
	void Draw(UIContext &dc) override {
		dc.FillRoundRect(UI::Drawable(colorAlpha(Astro::Ink(dc), down_ ? 0.9f : 0.5f)), Bounds::FromCenterWH(bounds_.centerX(), bounds_.centerY(), 64.0f, 5.0f), 8.0f);
	}
	bool Touch(const TouchInput &input) override {
		if ((input.flags & TouchInputFlags::MOVE) && dragging_ && input.y < bounds_.y - 16.0f) {
			dragging_ = false;
			down_ = false;
			open_();
			return true;
		}
		return UI::Clickable::Touch(input);
	}
	void FocusChanged(UI::FocusFlags flags) override {
		UI::Clickable::FocusChanged(flags);
		if ((flags & UI::FocusFlags::GOT_FOCUS) && (flags & UI::FocusFlags::CAUSE_FOCUS_MOVE)) {
			open_();
		}
	}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		// Bigger than it looks, for fingers.
		w = 220.0f;
		h = 28.0f;
	}
	std::string DescribeText() const override { return "Panel"; }

private:
	void ClickInternal() override { open_(); }
	std::function<void()> open_;
};

// The newest of the game's saves and save states, or 0 if there are none.
static uint64_t GetLastSaveTime(const GameInfo &info) {
	uint64_t newest = 0;
	for (const Path &dir : info.GetSaveDataDirectories()) {
		std::vector<File::FileInfo> files;
		File::GetFilesInDir(dir, &files);
		for (const auto &file : files) {
			newest = std::max(newest, file.mtime);
		}
	}
	if (!info.id.empty()) {
		std::vector<File::FileInfo> states;
		File::GetFilesInDir(GetSysDirectory(DIRECTORY_SAVESTATE), &states, "ppst:");
		for (const auto &state : states) {
			if (startsWith(state.name, info.id)) {
				newest = std::max(newest, state.mtime);
			}
		}
	}
	return newest;
}

// The last selected game, to come back to it after playing.
static Path g_lastSelectedGame;

void GameBrowser::SelectGame(const Path &path, bool scroll) {
	selectedPath_ = path;
	selectedInfoPending_ = true;
	if (scroll) {
		centerFrames_ = 30;
	}
	if (hero_) {
		hero_->SetGame("", "");
		hero_->SetChips("", "", false);
	}
	for (int i = 0; gameList_ && i < gameList_->GetNumSubviews(); i++) {
		GameButton *button = dynamic_cast<GameButton *>(gameList_->GetViewByIndex(i));
		if (button) {
			button->SetSelected(button->GetPath() == selectedPath_);
		}
	}
}

void GameBrowser::AddGames() {
	if (System_GetPropertyBool(SYSPROP_HAS_FOLDER_BROWSER)) {
		UI::EventParams e{};
		BrowseClick(e);
	} else {
		OpenPanel();
	}
}

void GameBrowser::OpenPanel() {
	// From Update, since it can be a focus change that asks for it.
	panelPending_ = true;
}

void GameBrowser::PushPanel() {
	auto mm = GetI18NCategory(I18NCat::MAINMENU);
	HomePanelData data;
	data.selected = selectedPath_;
	for (int i = 0; gameList_ && i < gameList_->GetNumSubviews(); i++) {
		GameButton *button = dynamic_cast<GameButton *>(gameList_->GetViewByIndex(i));
		if (button && button->IsHoldEnabled()) {
			data.games.push_back(button->GetPath());
		}
	}
	data.play = [this](const Path &path) { pendingLaunch_ = path; };
	data.openSaves = [this]() { screenManager_->push(new SavedataScreen(Path())); };
	data.openDetails = [this]() {
		if (!selectedPath_.empty()) {
			UI::EventParams e{};
			e.s = selectedPath_.ToString();
			OnHoldChoice.Trigger(e);
		}
	};
	auto add = [&](const char *icon, std::string_view text, std::function<void()> run, bool close = false) {
		data.actions.push_back({ ImageID(icon), std::string(text), run, close });
	};
	const bool isFolder = (browseFlags_ & BrowseFlags::NAVIGATE) != 0;
	if (isFolder && System_GetPropertyBool(SYSPROP_HAS_FOLDER_BROWSER)) {
		add("I_FOLDER_OPEN", mm->T("Games folder"), [this]() { UI::EventParams e{}; BrowseClick(e); }, true);
	}
	if (isFolder) {
		add("I_HOME_ICON", mm->T("Start folder"), [this]() { UI::EventParams e{}; OnHomeClick(e); }, true);
	}
	if (isFolder && System_GetPropertyBool(SYSPROP_HAS_ADDITIONAL_STORAGE)) {
		add("I_SDCARD", mm->T("SD card"), [this]() { UI::EventParams e{}; StorageClick(e); }, true);
	}
	if ((browseFlags_ & BrowseFlags::PIN) && !path_.GetPath().empty()) {
		const bool pinned = IsCurrentPathPinned();
		add(pinned ? "I_UNPIN" : "I_PIN", pinned ? mm->T("UnpinPath", "Unpin") : mm->T("PinPath", "Pin"), [this]() { UI::EventParams e{}; PinToggleClick(e); }, true);
	}
	if (path_.GetPath().ToString()[0] != '!') {
		add("I_ROTATE_LEFT", mm->T("Refresh"), [this]() { path_.Refresh(); refreshPending_ = true; }, true);
	}
	if ((browseFlags_ & BrowseFlags::UPLOAD_BUTTON) && !path_.GetPath().empty()) {
		add("I_FOLDER_UPLOAD", mm->T("Send files"), [this]() { screenManager_->push(new UploadScreen(path_.GetPath())); });
	}
	if (browseFlags_ & BrowseFlags::HOMEBREW_STORE) {
		add("I_HOMEBREW_STORE", mm->T("Homebrew store"), [this]() { screenManager_->push(new StoreScreen()); }, true);
	}
	add("I_WINNER_CUP", mm->T("Achievements"), [this]() { screenManager_->push(new RetroAchievementsSettingsScreen(Path())); });
	add("I_CONTROLLER", mm->T("Controls"), [this]() { screenManager_->push(new ControlMappingScreen(Path())); });
	add("I_LARGE_LIST", mm->T("Show as list"), [this]() { *viewMode_ = (int)GameBrowserViewMode::LIST; refreshPending_ = true; }, true);
	add("I_SLIDERS", mm->T("Cover size"), [this]() { UI::EventParams e{}; GridSettingsClick(e); }, true);
	// The credits have to stay reachable: this is a modified PPSSPP, under the GPL.
	add("I_INFO", mm->T("About"), [this]() { screenManager_->push(new CreditsScreen()); });
	screenManager_->push(new HomePanelScreen(std::move(data)));
}

void GameBrowser::AddCarouselPanels() {
	using namespace UI;
	auto mm = GetI18NCategory(I18NCat::MAINMENU);

	hero_ = Add(new HeroView(new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(HOME_MARGIN, 0, HOME_MARGIN, 0))));
	LinearLayout *buttons = Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(HOME_MARGIN, 8, HOME_MARGIN, 6))));
	buttons->SetSpacing(12.0f);
	playButton_ = buttons->Add(new PlayButton(new LinearLayoutParams(WRAP_CONTENT, WRAP_CONTENT)));
	playButton_->OnClick.Add([this](UI::EventParams &) {
		if (!selectedPath_.empty()) {
			g_lastSelectedGame = selectedPath_;
			UI::EventParams e{};
			e.s = selectedPath_.ToString();
			OnChoice.Trigger(e);
		}
	});
	buttons->Add(new FavoriteButton([this]() { return IsFavoriteGame(selectedPath_); }))->OnClick.Add([this](UI::EventParams &) {
		if (!selectedPath_.empty()) {
			ToggleFavoriteGame(selectedPath_);
			g_Config.Save("ToggleFavorite");
		}
	});

	Add(carouselScroll_);
	Add(new HandleView([this]() { OpenPanel(); }, new LinearLayoutParams(WRAP_CONTENT, WRAP_CONTENT, Gravity::G_HCENTER)));
}

void GameBrowser::UpdateSelectedInfo() {
	if (panelPending_) {
		panelPending_ = false;
		if (UI::IsFocusMovementEnabled()) {
			// Come back to the game, not to the handle.
			FocusGame(selectedPath_);
		}
		PushPanel();
	}
	if (!pendingLaunch_.empty()) {
		UI::EventParams e{};
		e.s = pendingLaunch_.ToString();
		pendingLaunch_.clear();
		OnChoice.Trigger(e);
		return;
	}
	if (path_.GetPath().ToString() == "!FAVORITES" && favoritesShown_ != g_Config.vFavoriteGames) {
		refreshPending_ = true;
	}
	if (!carousel_ || !hero_ || !selectedInfoPending_ || selectedPath_.empty()) {
		return;
	}

	auto mm = GetI18NCategory(I18NCat::MAINMENU);
	std::shared_ptr<GameInfo> info = g_gameInfoCache->GetInfo(nullptr, selectedPath_, GameInfoFlags::PARAM_SFO);
	if (!info->Ready(GameInfoFlags::PARAM_SFO)) {
		return;
	}
	selectedInfoPending_ = false;

	auto ga = GetI18NCategory(I18NCat::GAME);
	std::string label(ga->T(GameRegionToString(info->region)));
	if (!info->id.empty()) {
		label += "  \xC2\xB7  " + info->id;
	}
	hero_->SetGame(label, ReplaceAll(info->GetTitle(), "\n", " "));

	const int seconds = info->id.empty() ? 0 : g_Config.TimeTracker().GetPlayedSeconds(info->id);
	const std::string played = seconds >= 3600 ? StringFromFormat("%dh %02dmin", seconds / 3600, (seconds / 60) % 60) : StringFromFormat("%dmin", seconds / 60);
	const time_t saved = (time_t)GetLastSaveTime(*info);
	std::string saveText(mm->T("No saves yet"));
	if (saved != 0) {
		char date[64];
		strftime(date, sizeof(date), "%d/%m/%Y %H:%M", localtime(&saved));
		saveText = std::string(mm->T("Last save")) + ": " + date;
	}
	hero_->SetChips(seconds > 0 ? played : "", saveText, saved != 0);
}

// A gamepad starts at the selected game, rather than at the first cover.
bool GameBrowser::SetFocus(UI::FocusFlags cause) {
	for (int i = 0; carousel_ && gameList_ && i < gameList_->GetNumSubviews(); i++) {
		GameButton *button = dynamic_cast<GameButton *>(gameList_->GetViewByIndex(i));
		if (button && button->GetPath() == selectedPath_ && button->SetFocus(cause)) {
			return true;
		}
	}
	return LinearLayout::SetFocus(cause);
}

void GameBrowser::Refresh() {
	using namespace UI;

	lastViewMode_ = ViewMode();
	lastScale_ = *GameBrowserIconScale(lastViewMode_);
	const bool gridStyle = lastViewMode_ == GameBrowserViewMode::GRID;

	// Kill all the contents
	Clear();
	search_.searchStates.clear();

	auto mm = GetI18NCategory(I18NCat::MAINMENU);

	gameList_ = nullptr;
	gameGrid_ = nullptr;
	carouselScroll_ = nullptr;
	playButton_ = nullptr;
	hero_ = nullptr;
	carousel_ = carouselWanted_ && gridStyle;
	SetSpacing(carousel_ ? 0.0f : 10.0f);

	// Wraps the buttons onto another row when the screen is too narrow for them.
	FlowLayout *topBar = new FlowLayout(new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(carousel_ ? HOME_MARGIN : 0, 12, 8, 0)));
	topBar->SetSpacing(10.0f);
	topBar->SetRowSpacing(10.0f);
	// In the row of covers, the games come first, and this goes below them.
	if (!carousel_) {
		Add(topBar);
	}

	// Recent isn't a real folder, so it gets no path or refresh.
	const bool isRecent = path_.GetPath().ToString() == "!RECENT" || path_.GetPath().ToString() == "!FAVORITES";

	std::string pathStr = path_.GetPath().IsNetworkRoot() ? std::string(mm->T("Network")) : GetFriendlyPath(path_.GetPath(), aliasMatch_, aliasDisplay_);

	if (browseFlags_ & BrowseFlags::NAVIGATE) {
		Choice *homeChoice = topBar->Add(new Choice(ImageID("I_HOME_ICON"), new LayoutParams(WRAP_CONTENT, 64.0f)));
		homeChoice->SetRoundCorners(RoundCorners::All);
		homeChoice->OnClick.Handle(this, &GameBrowser::OnHomeClick);
		if (System_GetPropertyBool(SYSPROP_HAS_ADDITIONAL_STORAGE)) {
			Choice *sdCardChoice = topBar->Add(new Choice(ImageID("I_SDCARD"), new LayoutParams(WRAP_CONTENT, 64.0f)));
			sdCardChoice->SetRoundCorners(RoundCorners::All);
			sdCardChoice->OnClick.Handle(this, &GameBrowser::StorageClick);
		}
#if PPSSPP_PLATFORM(IOS_APP_STORE)
		// Don't show a browse button, not meaningful to browse outside the documents folder it seems,
		// as we can't list things like document folders of another app, as far as I can tell.
		// However, we do show a Load.. button for picking individual files, that seems to work.
#elif PPSSPP_PLATFORM(IOS) || PPSSPP_PLATFORM(MAC)
		// on Darwin, we don't show the 'Browse' text alongside the image
		// we show just the image, because we don't need to emphasize the button on Darwin
		// (tvOS has no folder browser.)
		if (System_GetPropertyBool(SYSPROP_HAS_FOLDER_BROWSER)) {
			Choice *browseChoice = topBar->Add(new Choice(ImageID("I_FOLDER_OPEN"), new LayoutParams(WRAP_CONTENT, 64.0f)));
			browseChoice->SetRoundCorners(RoundCorners::All);
			browseChoice->OnClick.Handle(this, &GameBrowser::BrowseClick);
		}
#else
		if ((browseFlags_ & BrowseFlags::BROWSE) && System_GetPropertyBool(SYSPROP_HAS_FOLDER_BROWSER)) {
			// Collapse the button title on very small screens (Retroid Pocket) or portrait mode.
			std::string_view browseTitle = (g_display.dp_xres <= 550 || portrait_) ? "" : mm->T("Browse");
			Choice *browseChoice = topBar->Add(new Choice(browseTitle, ImageID("I_FOLDER_OPEN"), new LayoutParams(WRAP_CONTENT, 64.0f)));
			browseChoice->SetRoundCorners(RoundCorners::All);
			browseChoice->OnClick.Handle(this, &GameBrowser::BrowseClick);
		}
		if (System_GetPropertyInt(SYSPROP_DEVICE_TYPE) == DEVICE_TYPE_TV) {
			Choice *enterPathChoice = topBar->Add(new Choice(mm->T("Enter Path"), new LayoutParams(WRAP_CONTENT, 64.0f)));
			enterPathChoice->SetRoundCorners(RoundCorners::All);
			enterPathChoice->OnClick.Add([=](UI::EventParams &) {
				auto mm = GetI18NCategory(I18NCat::MAINMENU);
				System_InputBoxGetString(token_, mm->T("Enter Path"), path_.GetPath().ToString(), false, [=](std::string_view responseString, int responseValue) {
					this->SetPath(Path(responseString));
					});
				});
		}
#endif
	}

	TextView *pathView = nullptr;
	if (!isRecent) {
		pathView = new TextView(pathStr, ALIGN_VCENTER | FLAG_WRAP_TEXT, true, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, carousel_ ? Margins(HOME_MARGIN, 8, 8, 8) : Margins(8, 0, 8, 0)));
		if (!carousel_) {
			Add(pathView);
		}
	}

	if (browseFlags_ & BrowseFlags::HOMEBREW_STORE) {
		Choice *hbStore = topBar->Add(new Choice(mm->T("Homebrew store"), ImageID("I_HOMEBREW_STORE"), new UI::LinearLayoutParams(WRAP_CONTENT, 64.0f)));
		hbStore->OnClick.Handle(this, &GameBrowser::OnHomebrewStore);
		hbStore->SetRoundCorners(RoundCorners::All);
	}

	if (browseFlags_ & BrowseFlags::UPLOAD_BUTTON) {
		Choice *uploadChoice = topBar->Add(new Choice(ImageID("I_FOLDER_UPLOAD"), new UI::LinearLayoutParams(WRAP_CONTENT, 64.0f)));
		uploadChoice->OnClick.Add([this](UI::EventParams &e) {
			screenManager_->push(new UploadScreen(path_.GetPath()));
		});
		// Nowhere to put the files until a game folder has been chosen.
		uploadChoice->SetEnabledFunc([this]() {
			return !path_.GetPath().empty();
		});
		uploadChoice->SetRoundCorners(RoundCorners::All);
	}

	ChoiceStrip *layoutChoice = topBar->Add(new ChoiceStrip(ORIENT_HORIZONTAL));
	layoutChoice->AddChoice(ImageID("I_GRID"));
	layoutChoice->AddChoice(ImageID("I_LARGE_LIST"));
	layoutChoice->SetSelection((int)lastViewMode_, false);
	layoutChoice->SetRoundCorners();
	layoutChoice->OnChoice.Handle(this, &GameBrowser::LayoutChange);
	if (!isRecent) {
		Choice *rotateChoice = topBar->Add(new Choice(ImageID("I_ROTATE_LEFT"), new LayoutParams(64.0f, 64.0f)));
		rotateChoice->SetRoundCorners(RoundCorners::All);
		rotateChoice->OnClick.Add([=](UI::EventParams &e) {
			path_.Refresh();
			refreshPending_ = true;
		});
	}

	Choice *gridSettingsChoice = topBar->Add(new Choice(ImageID("I_GEAR"), new LayoutParams(64.0f, 64.0f)));
	gridSettingsChoice->SetRoundCorners(RoundCorners::All);
	gridSettingsChoice->OnClick.Handle(this, &GameBrowser::GridSettingsClick);

	if (carousel_) {
		carouselScroll_ = new ScrollView(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, Astro::SelectedTileSize() + 38.0f));
		carouselScroll_->SetShadows(false);
		carouselScroll_->SetTag("Carousel");
		LinearLayout *covers = new LinearLayoutList(ORIENT_HORIZONTAL, new LinearLayoutParams(WRAP_CONTENT, FILL_PARENT));
		covers->SetSpacing(12.0f);
		covers->SetPadding(Margins(HOME_MARGIN, 6, HOME_MARGIN, 0));
		gameList_ = covers;
		carouselScroll_->Add(covers);
	} else if (gridStyle) {
		// Measure sets the cell size.
		gameGrid_ = new UI::GridLayoutList(UI::GridLayoutSettings(), new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(0, 0, 6, 0)));
		gameList_ = gameGrid_;
	} else {
		UI::LinearLayout *gl = new UI::LinearLayoutList(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT));
		gl->SetSpacing(6.0f);
		gameList_ = gl;
	}
	if (!carousel_) {
		Add(gameList_);
	}

	// Find games in the current directory and create new ones.
	std::vector<GameButton *> dirButtons;
	std::vector<GameButton *> gameButtons;

	listingPending_ = !path_.IsListingReady();

	// TODO: If listing failed, show a special error message.

	std::vector<Path> filenames;
	if (HasSpecialFiles(filenames)) {
		for (size_t i = 0; i < filenames.size(); i++) {
			gameButtons.push_back(new GameButton(GameButtonType::Game, filenames[i], lastViewMode_, new UI::LinearLayoutParams(gridStyle ? UI::WRAP_CONTENT : UI::FILL_PARENT, UI::WRAP_CONTENT)));
		}
	} else if (!listingPending_) {
		const bool umdsOnly = browseFlags_ & BrowseFlags::UMDS_ONLY;
		std::vector<File::FileInfo> fileInfo;
		path_.GetListing(fileInfo, umdsOnly ? "iso:cso:chd:pbp:" : "iso:cso:chd:pbp:elf:prx:ppdmp:cue:ccd:mds:bin:img:");
		// PS1 discs: a .bin or .img shows up as its cue sheet or .ccd, when it has one.
		RemoveDescribedDiscImages(&fileInfo);
		// Drives and servers aren't games, and probing a server that's gone away can take seconds.
		const bool probeDirs = !path_.GetPath().IsRoot() && !path_.GetPath().IsNetworkRoot();
		for (size_t i = 0; i < fileInfo.size(); i++) {
			bool isGame = !fileInfo[i].isDirectory;
			bool isSaveData = false;
			// Check if eboot directory. TODO: Should ideally be done off-thread somehow.
			if (!probeDirs) {
				// Just a directory.
			} else if (!isGame && path_.GetPath().size() >= 4 && IsValidPBP(path_.GetPath() / fileInfo[i].name / "EBOOT.PBP", true))
				isGame = true;
			else if (!isGame && File::Exists(path_.GetPath() / fileInfo[i].name / "PSP_GAME/SYSDIR"))
				isGame = true;
			else if (!isGame && File::Exists(path_.GetPath() / fileInfo[i].name / "PARAM.SFO"))
				isSaveData = true;

			if (umdsOnly && (isSaveData || (isGame && !IsUmdPath(fileInfo[i].fullName, fileInfo[i].isDirectory)))) {
				continue;
			}

			if (!isGame && !isSaveData) {
				if (browseFlags_ & BrowseFlags::NAVIGATE) {
					dirButtons.push_back(new GameButton(GameButtonType::Dir, fileInfo[i].fullName, lastViewMode_, new UI::LinearLayoutParams(UI::FILL_PARENT, UI::FILL_PARENT)));
					if (fileInfo[i].fullName.IsNetworkRoot()) {
						dirButtons.back()->SetAsAbsolute();
					}
				}
			} else {
				gameButtons.push_back(new GameButton(GameButtonType::Game, fileInfo[i].fullName, lastViewMode_, new UI::LinearLayoutParams(gridStyle ? UI::WRAP_CONTENT : UI::FILL_PARENT, UI::WRAP_CONTENT)));
			}
		}

		// Put RAR/ZIP files at the end to get them out of the way. Game update packages go here
		// too - they're not something to boot, they're something to install.
		// We do support unpacking some of them automatically.
		if ((browseFlags_ & BrowseFlags::ARCHIVES) && !umdsOnly) {
			fileInfo.clear();
			path_.GetListing(fileInfo, "zip:rar:r00:r01:7z:pkg:");
			if (!fileInfo.empty()) {
				for (size_t i = 0; i < fileInfo.size(); i++) {
					if (!fileInfo[i].isDirectory) {
						GameButton *b = new GameButton(GameButtonType::Other, fileInfo[i].fullName, lastViewMode_, new UI::LinearLayoutParams(UI::FILL_PARENT, UI::WRAP_CONTENT));
						gameButtons.push_back(b);
					}
				}
			}
		}
	}

	if (carousel_) {
		if (gameButtons.empty()) {
			// Nothing to play here, so choosing a folder comes first.
			TextView *title = Add(new TextView(mm->T(listingPending_ ? "Loading..." : isRecent ? "Nothing here yet" : "No games in this folder"), ALIGN_LEFT | FLAG_WRAP_TEXT, false, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(HOME_MARGIN, 24, HOME_MARGIN, 4))));
			title->SetTextSize(TextSize::Big);
			Add(topBar);
			if (pathView) {
				Add(pathView);
			}
			Add(carouselScroll_);
		} else {
			AddCarouselPanels();
			// The panel has all of these.
			delete topBar;
			delete pathView;
			topBar = nullptr;
			pathView = nullptr;
		}
	}
	auto makeCarouselItem = [&](GameButton *button) {
		if (carousel_) {
			button->SetCarousel(true);
			button->ReplaceLayoutParams(new LinearLayoutParams(WRAP_CONTENT, WRAP_CONTENT));
		}
		return button;
	};
	auto addGames = [&]() {
		for (size_t i = 0; i < gameButtons.size(); i++) {
			GameButton *b = gameList_->Add(makeCarouselItem(gameButtons[i]));
			b->OnClick.Handle(this, &GameBrowser::GameButtonClick);
			b->OnHoldClick.Handle(this, &GameBrowser::GameButtonHoldClick);
			b->OnHighlight.Handle(this, &GameBrowser::GameButtonHighlight);

			if (!focusPath_.empty() && b->GetPath() == focusPath_ && b->SetFocus(FocusFlags::CAUSE_RESTORE)) {
				UI::ScrollFocusedViewIntoView();
			}
		}
	};
	if (carousel_) {
		// The games before the folders.
		addGames();
	}

	GameButton *upButton = nullptr;
	if (browseFlags_ & BrowseFlags::NAVIGATE) {
		if (path_.CanNavigateUp()) {
			upButton = gameList_->Add(makeCarouselItem(new GameButton(GameButtonType::Dir, Path(".."), lastViewMode_, new UI::LinearLayoutParams(UI::FILL_PARENT, UI::FILL_PARENT))));
			upButton->OnClick.Handle(this, &GameBrowser::NavigateClick);
		}

		// Add any pinned paths before other directories.
		auto pinnedPaths = GetPinnedPaths();
		for (const auto &pinnedPath : pinnedPaths) {
			GameButton *pinnedDir = gameList_->Add(makeCarouselItem(new GameButton(GameButtonType::Dir, pinnedPath, lastViewMode_, new UI::LinearLayoutParams(UI::FILL_PARENT, UI::FILL_PARENT))));
			pinnedDir->OnClick.Handle(this, &GameBrowser::NavigateClick);
			pinnedDir->SetPinned(true);
			pinnedDir->SetAsAbsolute();
		}
	}

	if (listingPending_) {
		gameList_->Add(new UI::TextView(mm->T("Loading..."), ALIGN_CENTER, false, new UI::LinearLayoutParams(UI::FILL_PARENT, UI::FILL_PARENT)));
	}

	for (size_t i = 0; i < dirButtons.size(); i++) {
		gameList_->Add(makeCarouselItem(dirButtons[i]))->OnClick.Handle(this, &GameBrowser::NavigateClick);
		if (!focusPath_.empty() && dirButtons[i]->GetPath() == focusPath_ && dirButtons[i]->SetFocus(FocusFlags::CAUSE_RESTORE)) {
			UI::ScrollFocusedViewIntoView();
		}
	}

	if (!carousel_) {
		addGames();
	} else if (!gameButtons.empty()) {
		// Keep the selection if it's still there. Coming back from a game, focusPath_ is the one just played.
		const Path wanted = !focusPath_.empty() ? focusPath_ : !selectedPath_.empty() ? selectedPath_ : g_lastSelectedGame;
		Path select = gameButtons[0]->GetPath();
		for (GameButton *button : gameButtons) {
			if (button->GetPath() == wanted) {
				select = wanted;
			}
		}
		SelectGame(select, select != gameButtons[0]->GetPath());
	} else {
		selectedPath_.clear();
	}
	// A listing that's still loading has no buttons to focus yet.
	if (!listingPending_) {
		if (focusFirstItem_) {
			// The folder's own contents rather than "..", which only shows up first if it's empty.
			UI::View *first = !dirButtons.empty() ? (UI::View *)dirButtons[0] : !gameButtons.empty() ? (UI::View *)gameButtons[0] : upButton;
			if (first && first->SetFocus(FocusFlags::CAUSE_RESTORE)) {
				UI::ScrollFocusedViewIntoView();
			}
		}
		focusFirstItem_ = false;
		focusPath_.clear();
	}

	if (carousel_ && !gameButtons.empty()) {
		gameList_->Add(new PlusTile())->OnClick.Add([this](UI::EventParams &) { AddGames(); });
	}

	// Show a button to toggle pinning at the very end.
	// TODO: That's not very friendly.
	if ((browseFlags_ & BrowseFlags::PIN) && !path_.GetPath().empty() && topBar) {
		std::string caption = ""; // IsCurrentPathPinned() ? "-" : "+";
		if (!gridStyle) {
			caption = IsCurrentPathPinned() ? mm->T("UnpinPath", "Unpin") : mm->T("PinPath", "Pin");
		}
		UI::ViewGroup *pinParent = carousel_ ? topBar : gameList_;
		UI::Choice *pinButton = pinParent->Add(new UI::Choice(caption, new UI::LinearLayoutParams(carousel_ ? UI::Size(64.0f) : UI::Size(UI::FILL_PARENT), carousel_ ? UI::Size(64.0f) : UI::Size(UI::FILL_PARENT))));
		pinButton->OnClick.Handle(this, &GameBrowser::PinToggleClick);
		pinButton->SetIconLeft(ImageID(IsCurrentPathPinned() ? "I_UNPIN" : "I_PIN"));
		pinButton->SetRoundCorners();
	}

	if (path_.GetPath().empty()) {
		Add(new TextView(mm->T("UseBrowseOrLoad", "Use Browse to choose a folder, or Load to choose a file.")));
	}

	if (!lastText_.empty() && topBar) {
		Add(new Spacer());
		Choice *lastChoice = Add(new Choice(lastText_, ImageID("I_LINK_OUT"), new UI::LinearLayoutParams(UI::WRAP_CONTENT, UI::WRAP_CONTENT, Margins(carousel_ ? HOME_MARGIN : 0, 0, 0, 12))));
		lastChoice->OnClick.Add([lastLink = lastLink_](UI::EventParams &) {
			System_LaunchUrl(LaunchUrlType::BROWSER_URL, lastLink.c_str());
		});
		lastChoice->SetRoundCorners(RoundCorners::All);
		lastChoice->SetHighlighted(true);
	}

	// The new buttons are all visible, so filter them again if a search is active.
	if (!search_.searchFilter.empty()) {
		search_.ApplySearchFilter(gameList_, false);
	}
}

bool GameBrowser::IsCurrentPathPinned() {
	const auto &paths = g_Config.vPinnedPaths;
	if (paths.empty()) {
		return false;
	}
	std::string resolved = File::ResolvePath(path_.GetPath().ToString());
	return std::find(paths.begin(), paths.end(), resolved) != paths.end();
}

std::vector<Path> GameBrowser::GetPinnedPaths() const {
#ifndef _WIN32
	static const std::string sepChars = "/";
#else
	static const std::string sepChars = "/\\";
#endif
	if (g_Config.vPinnedPaths.empty()) {
		// Early-out.
		return std::vector<Path>();
	}

	const std::string currentPath = File::ResolvePath(path_.GetPath().ToString());
	const std::vector<std::string> paths = g_Config.vPinnedPaths;
	std::vector<Path> results;
	for (size_t i = 0; i < paths.size(); ++i) {
		// We want to exclude the current path, and its direct children.
		if (paths[i] == currentPath) {
			continue;
		}
		// Only if the rest starts a new path component: C:\Games2 isn't inside C:\Games.
		const bool endsInSep = !currentPath.empty() && sepChars.find(currentPath.back()) != std::string::npos;
		if (startsWith(paths[i], currentPath) && (endsInSep || sepChars.find(paths[i][currentPath.size()]) != std::string::npos)) {
			std::string descendant = paths[i].substr(currentPath.size());
			// If there's only one separator (or none), its a direct child.
			if (descendant.find_last_of(sepChars) == descendant.find_first_of(sepChars)) {
				continue;
			}
		}

		results.push_back(Path(paths[i]));
	}
	return results;
}

void GameBrowser::GameButtonClick(UI::EventParams &e) {
	GameButton *button = dynamic_cast<GameButton *>(e.v);
	if (!button) {
		return;
	}
	if (carousel_) {
		g_lastSelectedGame = button->GetPath();
	}
	if (carousel_ && button->GetPath() != selectedPath_) {
		// The first tap selects, the second one (or the play button) starts the game.
		SelectGame(button->GetPath(), true);
		return;
	}
	UI::EventParams e2{};
	e2.s = button->GetPath().ToString();
	OnChoice.Trigger(e2);
}

void GameBrowser::GameButtonHoldClick(UI::EventParams &e) {
	GameButton *button = dynamic_cast<GameButton *>(e.v);
	if (!button) {
		return;
	}
	UI::EventParams e2{};
	e2.s = button->GetPath().ToString();
	OnHoldChoice.Trigger(e2);
}

void GameBrowser::GameButtonHighlight(UI::EventParams &e) {
	const UI::FocusFlags flags = (UI::FocusFlags)e.a;
	if (carousel_ && (flags & UI::FocusFlags::GOT_FOCUS) && (flags & (UI::FocusFlags::CAUSE_FOCUS_MOVE | UI::FocusFlags::CAUSE_RESTORE))) {
		// Not when it's a click that focused it, or that would start the game right away.
		SelectGame(Path(e.s), true);
	}
	OnHighlight.Trigger(e);
}

void GameBrowser::NavigateClick(UI::EventParams &e) {
	GameButton *button = dynamic_cast<GameButton *>(e.v);
	if (!button) {
		return;
	}
	Path text = button->GetPath();
	if (button->NavigateAsAbsolute()) {
		path_.SetPath(text);
	} else if (text.ToString() == "..") {
		NavigateUp();
		return;
	} else {
		path_.Navigate(text.GetFilename());
	}
	focusFirstItem_ = true;
	PathChanged();
}

void GameBrowser::NavigateUp() {
	// Focus the directory we came out of, in the parent's listing.
	focusPath_ = path_.GetPath();
	path_.Navigate("..");
	PathChanged();
}

void GameBrowser::PathChanged() {
	g_Config.currentDirectory = path_.GetPath();
	// Clear the search filter. This allow for smooth directory navigation using search
	// (although there's no good way of going up...)
	SetSearchFilter("", false);
	refreshPending_ = true;
}

void GameBrowser::GridSettingsClick(UI::EventParams &e) {
	auto sy = GetI18NCategory(I18NCat::SYSTEM);
	auto gridSettings = new GridSettingsPopupScreen(sy->T("Games list settings"), ViewMode());
	gridSettings->OnRecentChanged.Handle(this, &GameBrowser::OnRecentClear);
	if (e.v)
		gridSettings->SetPopupOrigin(e.v);

	screenManager_->push(gridSettings);
}

void GameBrowser::OnRecentClear(UI::EventParams &e) {
	screenManager_->RecreateAllViews();
	System_Notify(SystemNotification::UI);
}

void GameBrowser::OnHomebrewStore(UI::EventParams &e) {
	screenManager_->push(new StoreScreen());
}
