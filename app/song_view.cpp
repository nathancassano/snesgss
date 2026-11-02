// The pattern editor, drawn character by character like the original:
// 97 columns per row, a blank separator line before each section marker and
// before the song end, the view centered on the cursor row.
#include <cstdio>

#include "app.h"
#include "imgui.h"

namespace gss {

namespace {

const char* const NOTE_NAMES[12] = {"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};

constexpr int ROW_CHARS = 1 + 4 + 1 + 2 + 1 + 11 * 8;  // 97

// Screen character column -> editor column, -1 for the gaps.
const int COLUMN_AT[ROW_CHARS] = {
	-1, 0, 0, 0, 0,
	-1, 1, 1,
	-1, 2, 2, 2, 3, 3, 4, 4, 5, 6, 6,
	-1, 7, 7, 7, 8, 8, 9, 9, 10, 11, 11,
	-1, 12, 12, 12, 13, 13, 14, 14, 15, 16, 16,
	-1, 17, 17, 17, 18, 18, 19, 19, 20, 21, 21,
	-1, 22, 22, 22, 23, 23, 24, 24, 25, 26, 26,
	-1, 27, 27, 27, 28, 28, 29, 29, 30, 31, 31,
	-1, 32, 32, 32, 33, 33, 34, 34, 35, 36, 36,
	-1, 37, 37, 37, 38, 38, 39, 39, 40, 41, 41,
	-1,
};

// The original's colors were Windows BGR values; these are the same colors.
constexpr ImU32 rgb(int r, int g, int b) { return IM_COL32(r, g, b, 255); }
const ImU32 COL_WHITE = rgb(255, 255, 255);
const ImU32 COL_BLACK = rgb(0, 0, 0);
const ImU32 COL_GRAY = rgb(128, 128, 128);
const ImU32 COL_MEASURE = rgb(0xe8, 0xe8, 0xe8);
const ImU32 COL_CURSOR_ROW = rgb(0xc0, 0xc0, 0xff);
const ImU32 COL_MUTED = rgb(0xe0, 0xe0, 0xe0);
const ImU32 COL_FACE = rgb(0xf0, 0xf0, 0xf0);

// Selection darkens the background: red -32, green and blue -16.
ImU32 darken(ImU32 c)
{
	int r = (int)(c & 255) - 32, g = (int)((c >> 8) & 255) - 16, b = (int)((c >> 16) & 255) - 16;
	if (r < 0) r = 0;
	if (g < 0) g = 0;
	if (b < 0) b = 0;
	return rgb(r, g, b);
}

}  // namespace

int App::pattern_top_row2x() const
{
	const Song& s = editor_->song();
	const int phgt = pattern_lines_;
	int rcnt = phgt / 2;
	int row = editor_->row_view * 2;

	while (rcnt > 0) {
		row -= 2;
		if (row < 0) break;
		if (s.row(row / 2).marker || row / 2 == s.length) --rcnt;
		--rcnt;
	}

	if (rcnt < 0) ++row;
	if (s.row(editor_->row_cur).marker) row += 2;
	if (row < 0) row = 0;
	if (row / 2 + phgt + 1 >= MAX_ROWS) row = (MAX_ROWS - phgt + 1) * 2;

	return row;
}

int App::pattern_screen_to_row(int srow) const
{
	const Song& s = editor_->song();
	int row = pattern_top_row2x();

	while (srow > 0) {
		row += 2;
		if (row / 2 >= MAX_ROWS) break;
		if (s.row(row / 2).marker || row / 2 == s.length) --srow;
		--srow;
	}

	return row / 2;
}

void App::draw_song_view()
{
	SongEditor& ed = *editor_;
	const Song& s = ed.song();

	ImGui::PushFont(pattern_font_, pattern_font_size_);
	char_w_ = ImGui::CalcTextSize("1").x;
	char_h_ = ImGui::GetTextLineHeight();

	ImGui::BeginChild("pattern", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const ImVec2 avail = ImGui::GetContentRegionAvail();
	ImDrawList* dl = ImGui::GetWindowDrawList();
	pattern_lines_ = (int)(avail.y / char_h_);
	if (pattern_lines_ < 2) pattern_lines_ = 2;

	dl->AddRectFilled(origin, ImVec2(origin.x + avail.x, origin.y + avail.y), COL_FACE);

	auto cell = [&](int x, int y, const char* text, ImU32 fg, ImU32 bg) {
		const float px = origin.x + x * char_w_, py = origin.y + y * char_h_;
		int n = 0;
		while (text[n]) ++n;
		dl->AddRectFilled(ImVec2(px, py), ImVec2(px + n * char_w_, py + char_h_), bg);
		dl->AddText(ImVec2(px, py), fg, text);
	};

	// colors for one field, like RenderPatternColor
	auto colors = [&](int row, int col, ImU32 bg, ImU32& fg_out, ImU32& bg_out) {
		if (ed.row_cur != row || ed.col_cur != col) {
			fg_out = row < s.length ? COL_BLACK : COL_GRAY;
			bg_out = bg;
			if (ed.in_selection(row, col)) bg_out = darken(bg);
		} else {
			fg_out = COL_WHITE;
			bg_out = COL_BLACK;
		}
	};

	// header
	cell(0, 0, " RowN Sp ", COL_BLACK, COL_WHITE);
	for (int chn = 0; chn < CHANNELS; ++chn) {
		char h[16];
		std::snprintf(h, sizeof(h), " CHANNEL%d ", chn + 1);
		cell(9 + chn * 11, 0, h, ed.channel_mute[chn] ? COL_MUTED : COL_BLACK, COL_WHITE);
		cell(9 + chn * 11 + 10, 0, " ", COL_BLACK, COL_WHITE);
	}

	int row2x = pattern_top_row2x();
	const int measure = s.measure > 0 ? s.measure : 1;  // a zero measure crashed the original
	int rowhl = 0;
	for (int row = 0; row < row2x / 2; ++row) {
		if (s.row(row).marker) rowhl = 0;
		++rowhl;
	}

	for (int y = 1; y < pattern_lines_;) {
		const int row = row2x / 2;
		if (row >= MAX_ROWS) break;

		if (!(row2x & 1)) {
			if (row && (s.row(row).marker || (s.length < MAX_ROWS - 1 && row == s.length))) ++y;  // separator line
		} else {
			const Row& r = s.row(row);
			if (r.marker) rowhl = 0;

			ImU32 bg = !(rowhl % measure) ? COL_MEASURE : COL_WHITE;
			if (row == ed.row_cur) bg = COL_CURSOR_ROW;

			ImU32 fg, b;
			char buf[16];
			int x = 0;

			colors(row, -1, bg, fg, b);
			cell(x, y, row == s.loop_start ? "L" : " ", fg, b);
			x += 1;

			colors(row, 0, bg, fg, b);
			std::snprintf(buf, sizeof(buf), "%04d", row);
			cell(x, y, buf, fg, b);
			x += 4;

			colors(row, -1, bg, fg, b);
			cell(x, y, row == s.length ? "E" : " ", fg, b);
			x += 1;

			colors(row, 1, bg, fg, b);
			if (r.speed) std::snprintf(buf, sizeof(buf), "%02d", r.speed % 100);
			else std::snprintf(buf, sizeof(buf), "..");
			cell(x, y, buf, fg, b);
			x += 2;

			colors(row, -1, bg, fg, b);
			cell(x, y, " ", fg, b);
			x += 1;

			for (int chn = 0; chn < CHANNELS; ++chn) {
				const NoteField& n = r.chn[chn];
				const int base = chn * 5 + 2;

				colors(row, base, bg, fg, b);
				if (n.note == 0) std::snprintf(buf, sizeof(buf), "...");
				else if (n.note == 1) std::snprintf(buf, sizeof(buf), "---");
				else std::snprintf(buf, sizeof(buf), "%s%d", NOTE_NAMES[(n.note - 2) % 12], ((n.note - 2) / 12) % 10);
				cell(x, y, buf, fg, b);
				x += 3;

				colors(row, base + 1, bg, fg, b);
				if (n.instrument) std::snprintf(buf, sizeof(buf), "%02d", n.instrument % 100);
				else std::snprintf(buf, sizeof(buf), "..");
				cell(x, y, buf, fg, b);
				x += 2;

				colors(row, base + 2, bg, fg, b);
				if (n.volume != 255) std::snprintf(buf, sizeof(buf), "%02d", n.volume % 100);
				else std::snprintf(buf, sizeof(buf), "..");
				cell(x, y, buf, fg, b);
				x += 2;

				colors(row, base + 3, bg, fg, b);
				buf[0] = n.effect ? (char)n.effect : '.';
				buf[1] = 0;
				cell(x, y, buf, fg, b);
				x += 1;

				colors(row, base + 4, bg, fg, b);
				if (n.value != 255) std::snprintf(buf, sizeof(buf), "%02d", n.value % 100);
				else std::snprintf(buf, sizeof(buf), "..");
				cell(x, y, buf, fg, b);
				x += 2;

				colors(row, -1, bg, fg, b);
				cell(x, y, " ", fg, b);
				x += 1;
			}

			if ((!row || r.marker) && !r.name.empty()) cell(x, y, r.name.c_str(), COL_BLACK, COL_FACE);

			++y;
			++rowhl;
		}

		++row2x;
	}

	// --- mouse ---
	ImGui::SetCursorScreenPos(origin);
	ImGui::InvisibleButton("pattern_area", ImVec2(avail.x > 1 ? avail.x : 1, avail.y > 1 ? avail.y : 1),
	                       ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);

	const ImVec2 mouse = ImGui::GetMousePos();
	const int mcol = (int)((mouse.x - origin.x) / char_w_);
	const int mline = (int)((mouse.y - origin.y) / char_h_);
	const bool hovered = ImGui::IsItemHovered();
	const bool shift = ImGui::GetIO().KeyShift;

	if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
		const bool left = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
		if (mcol >= 0 && mcol < ROW_CHARS) {
			if (mline == 0) {  // header: left click mutes, right click solos
				if (mcol >= 9) ed.toggle_mute((mcol - 9) / 11, !left);
			} else if (left) {
				const int col = COLUMN_AT[mcol];
				const int row = pattern_screen_to_row(mline - 1);
				if (col >= 0 && row >= 0 && row < MAX_ROWS) {
					if (col >= 1) ed.start_selection(col, row);
					ed.move_cursor(row, col, false);
					ed.col_cur_prev = -1;
					dragging_ = true;
				}
			}
		}
		if (left && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) double_click_pending_ = true;
	}

	if (dragging_ && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
		// auto-scroll near the edges, throttled like the original's 25 ms timer
		const Uint64 now = SDL_GetTicks();
		if (now >= scroll_delay_until_) {
			if (mline < 3 && ed.row_view > 0) {
				--ed.row_view;
				scroll_delay_until_ = now + 25;
			}
			if (mline >= pattern_lines_ - 2 && ed.row_view < MAX_ROWS - 1) {
				++ed.row_view;
				scroll_delay_until_ = now + 25;
			}
		}
		if (mcol >= 0 && mcol < ROW_CHARS && mline > 0) {
			const int col = COLUMN_AT[mcol];
			const int row = pattern_screen_to_row(mline - 1);
			if (col >= 1 && row >= 0 && row < MAX_ROWS) {
				ed.sel_col_e = col;
				ed.sel_row_e = row;
				ed.update_selection();
			}
		}
	}

	if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
		dragging_ = false;
		if (double_click_pending_) {  // double click selects the section in this channel, Shift the whole song
			if (mline >= 1) ed.set_channel_selection(true, !shift);
			double_click_pending_ = false;
		}
	}

	if (hovered && ImGui::GetIO().MouseWheel != 0.0f) ed.move_row(-(int)ImGui::GetIO().MouseWheel);

	ImGui::EndChild();
	ImGui::PopFont();
}

}  // namespace gss
