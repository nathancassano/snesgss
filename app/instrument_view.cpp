// Instrument editor (F3).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "app.h"
#include "brr.h"
#include "imgui.h"
#include "modal.h"

namespace gss {

void App::clear_instrument(int i)
{
	Instrument& ins = module_->instruments[i];
	// InstrumentClear() left the ramp and unroll flags as they were
	const bool ramp = ins.ramp_enable, unroll = ins.loop_unroll;
	ins = Instrument();
	ins.ramp_enable = ramp;
	ins.loop_unroll = unroll;
	samples_changed();
}

void App::swap_instruments(int a, int b)
{
	std::swap(module_->instruments[a], module_->instruments[b]);

	// renumber the notes that use them, in every song
	const int n1 = a + 1, n2 = b + 1;
	for (Song& s : module_->songs) {
		if (!s.allocated()) continue;
		for (Row& r : s.rows())
			for (NoteField& n : r.chn) {
				if (n.instrument == n1) n.instrument = (uint8_t)n2;
				else if (n.instrument == n2) n.instrument = (uint8_t)n1;
			}
	}
	samples_changed();
}

void App::cleanup_instruments()
{
	bool use[MAX_INSTRUMENTS + 1] = {};

	for (const Song& s : module_->songs) {
		if (!s.allocated()) continue;
		for (int row = 0; row < s.length && row < MAX_ROWS; ++row)
			for (const NoteField& n : s.row(row).chn)
				if (n.instrument <= MAX_INSTRUMENTS) use[n.instrument] = true;
	}

	// LEGACY BUG: the original checked numbers 0..98 against slots -1..97, so
	// the last slot (99) is never removed. Slot -1 was never reached, since
	// number 0 (no instrument) is always "used".
	int cnt = 0;
	for (int num = 1; num < MAX_INSTRUMENTS; ++num) {
		if (!use[num] && module_->instruments[num - 1].has_source()) {
			clear_instrument(num - 1);
			++cnt;
		}
	}

	samples_changed();
	message(std::to_string(cnt) + " instrument(s) removed");
}

namespace {

// Waveform and envelope preview, as RenderADSR() drew it: 400 pixels per
// second, grey marks every 1/4 s, the source amplitude in green with the loop
// start (red) and end (blue), and the ADSR curve in lime.
void draw_preview(const Instrument& ins, ImVec2 size)
{
	static const float attack_time[16] = {4100, 2600, 1500, 1000, 640, 380, 260, 160, 96, 64, 40, 24, 16, 10, 6, 0};
	static const float decay_time[8] = {1200, 740, 440, 290, 180, 110, 74, 37};
	static const float sustain_level[8] = {1.0f / 8, 2.0f / 8, 3.0f / 8, 4.0f / 8, 5.0f / 8, 6.0f / 8, 7.0f / 8, 1.0f};
	static const float sustain_time[32] = {-1, 38000, 28000, 24000, 19000, 14000, 12000, 9400, 7100, 5900, 4700,
	                                       3500, 2900, 2400, 1800, 1500, 1200, 880, 740, 590, 440, 370, 290, 220,
	                                       180, 150, 110, 92, 74, 55, 37, 18};
	const float pps = 400;

	ImDrawList* dl = ImGui::GetWindowDrawList();
	const ImVec2 o = ImGui::GetCursorScreenPos();
	ImGui::Dummy(size);

	float w = size.x, h = size.y;
	dl->AddRectFilled(o, ImVec2(o.x + w, o.y + h), IM_COL32(0, 0, 0, 255));

	auto at = [](int v, int n) { return v < 0 ? 0 : (v >= n ? n - 1 : v); };
	const float ax = pps * (attack_time[at(ins.env_ar, 16)] / 1000.0f);
	const float dx = ax + pps * (decay_time[at(ins.env_dr, 8)] / 1000.0f);
	const float sx_t = sustain_time[at(ins.env_sr, 32)];
	w -= 4;
	h -= 4;
	const float dy = (h - 1) - (h - 2) * sustain_level[at(ins.env_sl, 8)];
	const float sx = dx + pps * (sx_t / 1000.0f);

	auto line = [&](float x1, float y1, float x2, float y2, ImU32 c, float t = 1.0f) {
		dl->AddLine(ImVec2(o.x + x1, o.y + y1), ImVec2(o.x + x2, o.y + y2), c, t);
	};

	int cnt = 0;
	for (float x = 1; x < w - 1; x += pps / 4.0f, ++cnt)
		line(x + 2, 2, x + 2, h, !(cnt & 3) ? IM_COL32(192, 192, 192, 255) : IM_COL32(0x30, 0x30, 0x30, 255));

	if (ins.has_source()) {
		const float vol = volume_scale(ins.source_volume);
		const float step = (float)ins.source_rate / pps;
		float off = 0;
		bool loops = false, loope = false;

		for (float x = 1; x < w - 1; x += 1.0f) {
			float level = 0;
			if (ins.loop_enable || off < ins.length) {
				const int i = (int)off;
				const int smp = (i >= 0 && i < (int)ins.source.size()) ? ins.source[i] : 0;
				level = (h - 2) / 32768.0f * (float)std::abs(smp) * vol;
			}
			const float y = h / 2 - level / 2;
			off += step;

			line(x + 2, y + 2, x + 2, y + level + 2, IM_COL32(0, 128, 0, 255));

			if (off >= ins.loop_start && !loops && ins.loop_enable) {
				loops = true;
				line(x + 2, 2, x + 2, h, IM_COL32(255, 0, 0, 255));
			}

			if (off >= ins.length || off >= ins.source_length || (ins.loop_enable && off >= ins.loop_end)) {
				off = ins.loop_enable ? (float)ins.loop_start : (float)ins.length;
				if (!loope && ins.loop_enable) {
					loope = true;
					line(x + 2, 2, x + 2, h, IM_COL32(0, 0, 255, 255));
				}
			}
			if (step <= 0) break;
		}
	}

	const ImU32 lime = IM_COL32(0, 255, 0, 255);
	line(3, h - 1, ax + 2, 2, lime, 2);
	line(ax + 2, 2, dx + 2, dy + 2, lime, 2);
	if (sx_t >= 0) line(dx + 2, dy + 2, sx + 2, h - 1, lime, 2);
	else line(dx + 2, dy + 2, w - 1, dy + 2, lime, 2);
}

}  // namespace

void App::draw_instruments()
{
	SongEditor& ed = *editor_;
	const float avail_h = ImGui::GetContentRegionAvail().y;

	// --- list -----------------------------------------------------------------
	ImGui::BeginGroup();
	ImGui::PushFont(pattern_font_, pattern_font_size_);
	if (ImGui::BeginListBox("##instruments", ImVec2(300, avail_h - ImGui::GetFrameHeightWithSpacing() * 3))) {
		for (int i = 0; i < MAX_INSTRUMENTS; ++i) {
			const Instrument& ins = module_->instruments[i];
			char label[96];
			std::snprintf(label, sizeof(label), "%02d: %s", i + 1, ins.name.c_str());
			if (!ins.has_source()) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(170, 170, 170, 255));
			ImGui::PushID(i);
			if (ImGui::Selectable(label, ed.ins_cur == i, ImGuiSelectableFlags_AllowDoubleClick)) {
				ed.ins_cur = i;
				if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) play_note(2 + 12 * 5, i);
			}
			ImGui::PopID();
			if (!ins.has_source()) ImGui::PopStyleColor();
		}
		ImGui::EndListBox();
	}
	ImGui::PopFont();

	Instrument& ins = module_->instruments[ed.ins_cur];

	char name[64];
	std::snprintf(name, sizeof(name), "%s", ins.name.c_str());
	ImGui::SetNextItemWidth(300);
	if (ImGui::InputText("##name", name, 31)) ins.name = name;  // the original edit box held 30 characters

	if (ImGui::Button("Load")) show_file_dialog(FileDialog::LOAD_INSTRUMENT);
	ImGui::SameLine();
	if (ImGui::Button("Save")) show_file_dialog(FileDialog::SAVE_INSTRUMENT);
	ImGui::SameLine();
	if (ImGui::Button("Up") && ed.ins_cur > 0) {
		swap_instruments(ed.ins_cur, ed.ins_cur - 1);
		--ed.ins_cur;
	}
	ImGui::SameLine();
	if (ImGui::Button("Down") && ed.ins_cur < MAX_INSTRUMENTS - 1) {
		swap_instruments(ed.ins_cur, ed.ins_cur + 1);
		++ed.ins_cur;
	}
	ImGui::SameLine();
	if (ImGui::Button("Clear"))
		confirm("Clear all settings of current instrument, are you sure?", [this] { clear_instrument(editor_->ins_cur); });
	ImGui::EndGroup();

	ImGui::SameLine();

	// --- settings ---------------------------------------------------------------
	ImGui::BeginGroup();

	if (ImGui::Button("Import WAV...")) show_file_dialog(FileDialog::IMPORT_WAV);

	// sample info, as InsUpdateControls() showed it
	char wav[160], brr[160];
	if (!ins.has_source()) {
		std::snprintf(wav, sizeof(wav), "Source: ---");
		std::snprintf(brr, sizeof(brr), "BRR: ---");
	} else {
		const int div = ins.downsample_factor == 1 ? 2 : (ins.downsample_factor == 2 ? 4 : 1);
		const int len = brr_size_estimate(ins, false);
		std::snprintf(wav, sizeof(wav), "Source: %d Hz, %d samples", ins.source_rate, ins.source_length);
		int n = std::snprintf(brr, sizeof(brr), "BRR: %d Hz, %d bytes", ins.source_rate / div, len);
		if (ins.loop_enable) n += std::snprintf(brr + n, sizeof(brr) - n, " (%d looped)", brr_size_estimate(ins, true));
		std::snprintf(brr + n, sizeof(brr) - n, " ~%d%%", (int)(100.0f / 65536.0f * float(len)));
	}
	size_t wl = std::strlen(wav);
	if (ins.wav_loop_start >= 0 && (ins.wav_loop_start != 0 || ins.wav_loop_end != 0))
		std::snprintf(wav + wl, sizeof(wav) - wl, " (loop %d to %d)", ins.wav_loop_start, ins.wav_loop_end);
	else
		std::snprintf(wav + wl, sizeof(wav) - wl, " (no loop)");
	ImGui::TextUnformatted(wav);
	ImGui::TextUnformatted(brr);

	bool changed = false;
	const float slider_w = 220;

	ImGui::SeparatorText("Envelope");
	ImGui::SetNextItemWidth(slider_w);
	changed |= ImGui::SliderInt("AR", &ins.env_ar, 0, 15);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(slider_w);
	changed |= ImGui::SliderInt("DR", &ins.env_dr, 0, 7);
	ImGui::SetNextItemWidth(slider_w);
	changed |= ImGui::SliderInt("SL", &ins.env_sl, 0, 7);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(slider_w);
	changed |= ImGui::SliderInt("SR", &ins.env_sr, 0, 31);

	ImGui::SeparatorText("Length and loop");
	ImGui::SetNextItemWidth(140);
	if (ImGui::InputInt("Length", &ins.length)) {
		if (ins.length > ins.source_length) ins.length = ins.source_length;
		if (ins.length < 0) ins.length = 0;
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::Button("Max")) {
		ins.length = ins.source_length;
		changed = true;
	}

	changed |= ImGui::Checkbox("Loop", &ins.loop_enable);
	ImGui::SameLine();
	changed |= ImGui::Checkbox("Ramp", &ins.ramp_enable);
	ImGui::SameLine();
	changed |= ImGui::Checkbox("Unroll", &ins.loop_unroll);
	ImGui::SameLine();
	if (ImGui::Button("Loop from WAV")) {
		if (ins.wav_loop_start >= 0) {
			ins.loop_start = ins.wav_loop_start;
			ins.loop_end = ins.wav_loop_end;
		}
		changed = true;
	}

	ImGui::SetNextItemWidth(140);
	if (ImGui::InputInt("Start", &ins.loop_start)) {
		if (ins.loop_start > ins.source_length - 1) ins.loop_start = ins.source_length - 1;
		if (ins.loop_start < 0) ins.loop_start = 0;
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::Button("To begin")) {
		ins.loop_start = 0;
		changed = true;
	}
	ImGui::SetNextItemWidth(140);
	if (ImGui::InputInt("End", &ins.loop_end)) {
		if (ins.loop_end > ins.source_length - 1) ins.loop_end = ins.source_length - 1;
		if (ins.loop_end < 0) ins.loop_end = 0;
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::Button("To end")) {
		ins.loop_end = ins.length - 1;
		changed = true;
	}

	ImGui::SeparatorText("Downsampling");
	changed |= ImGui::RadioButton("1x", &ins.downsample_factor, 0);
	ImGui::SameLine();
	changed |= ImGui::RadioButton("2x", &ins.downsample_factor, 1);
	ImGui::SameLine();
	changed |= ImGui::RadioButton("4x", &ins.downsample_factor, 2);

	ImGui::SeparatorText("Resampling");
	static const char* const kinds[] = {"Nearest", "Linear", "Cubic", "Sine", "Band-limited"};
	for (int i = 0; i < 5; ++i) {
		if (i) ImGui::SameLine();
		changed |= ImGui::RadioButton(kinds[i], &ins.resample_type, i);
	}

	ImGui::SeparatorText("Volume and EQ");
	ImGui::SetNextItemWidth(slider_w);
	changed |= ImGui::SliderInt("Vol", &ins.source_volume, 0, 255);
	if (ins.source_volume > 128) {
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(0.7f, 0.3f, 0.0f, 1.0f), "above 128 boosts the sample and can click on hardware");
	}
	ImGui::SetNextItemWidth(100);
	changed |= ImGui::DragInt("Low", &ins.eq_low, 0.5f, -64, 64);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(100);
	changed |= ImGui::DragInt("Mid", &ins.eq_mid, 0.5f, -64, 64);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(100);
	changed |= ImGui::DragInt("High", &ins.eq_high, 0.5f, -64, 64);
	ImGui::SameLine();
	if (ImGui::Button("Reset EQ")) {
		ins.eq_low = ins.eq_mid = ins.eq_high = 0;
		changed = true;
	}

	if (changed) samples_changed();

	ImGui::Spacing();
	ImGui::TextDisabled("Note keys play the instrument. Double click the list to play C-5.");
	ImVec2 size = ImGui::GetContentRegionAvail();
	if (size.y < 80) size.y = 80;
	draw_preview(ins, size);

	ImGui::EndGroup();
}

}  // namespace gss
