// Small widget helpers shared by the views.
#pragma once

#include "imgui.h"

namespace gss {

// A hover hint for the last item, like the original editor's control hints:
// shown after the usual tooltip delay, long text wrapped.
inline void hover_tip(const char* text)
{
	if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
	ImGui::BeginTooltip();
	ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
	ImGui::TextUnformatted(text);
	ImGui::PopTextWrapPos();
	ImGui::EndTooltip();
}

}  // namespace gss
