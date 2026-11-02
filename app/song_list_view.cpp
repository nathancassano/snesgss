// Song list (F2): pick, rename, reorder songs and mark sound effects.
#include <cstdio>
#include <utility>

#include "app.h"
#include "imgui.h"
#include "song.h"

namespace gss {

void App::draw_song_list()
{
	SongEditor& ed = *editor_;

	ImGui::BeginGroup();
	ImGui::PushFont(pattern_font_, pattern_font_size_);
	if (ImGui::BeginListBox("##songs", ImVec2(ImGui::GetContentRegionAvail().x * 0.5f, ImGui::GetContentRegionAvail().y))) {
		for (int i = 0; i < MAX_SONGS; ++i) {
			const Song& s = module_->songs[i];
			char label[160];
			int n = std::snprintf(label, sizeof(label), "%02d: %s", i + 1, s.name.c_str());
			if (s.compiled_size > 1 && n > 0 && n < (int)sizeof(label))
				n += std::snprintf(label + n, sizeof(label) - n, " (%d)", s.compiled_size);
			if (s.effect && n > 0 && n < (int)sizeof(label)) std::snprintf(label + n, sizeof(label) - n, " *");

			const bool empty = song_is_empty(s);
			if (empty) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(160, 160, 160, 255));
			ImGui::PushID(i);
			if (ImGui::Selectable(label, ed.song_cur == i, ImGuiSelectableFlags_AllowDoubleClick)) {
				if (ed.song_cur != i) {
					stop();
					ed.change_song(i);
				}
				if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) play_song(ed.song(), 0, false, -1);
			}
			ImGui::PopID();
			if (empty) ImGui::PopStyleColor();
		}
		ImGui::EndListBox();
	}
	ImGui::PopFont();
	ImGui::EndGroup();

	ImGui::SameLine();
	ImGui::BeginGroup();

	Song& s = ed.song();
	char name[256];
	std::snprintf(name, sizeof(name), "%s", s.name.c_str());
	ImGui::SetNextItemWidth(300);
	if (ImGui::InputText("Name", name, sizeof(name))) s.name = name;

	ImGui::Checkbox("Sound effect", &s.effect);

	if (ImGui::Button("Move up") && ed.song_cur > 0) {
		std::swap(module_->songs[ed.song_cur - 1], module_->songs[ed.song_cur]);
		ed.change_song(ed.song_cur - 1);
	}
	ImGui::SameLine();
	if (ImGui::Button("Move down") && ed.song_cur < MAX_SONGS - 1) {
		std::swap(module_->songs[ed.song_cur + 1], module_->songs[ed.song_cur]);
		ed.change_song(ed.song_cur + 1);
	}

	ImGui::Spacing();
	ImGui::TextDisabled("Double click a song to play it.");
	ImGui::TextDisabled("Sizes are the compiled music data in bytes;");
	ImGui::TextDisabled("* marks sound effects.");

	ImGui::EndGroup();
}

}  // namespace gss
