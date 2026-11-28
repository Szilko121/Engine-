#include "SzEditor/ConsolePanel.h"
#include "SzEditor/ImGuiInclude.h"

namespace sz::editor {
void ConsolePanel::OnGui(EditorContext&) {
    if (!ImGui::Begin(m_title, &open)) { ImGui::End(); return; }
    Logger& log = Logger::Get();
    if (log.Revision() != m_revision) { m_entries = log.Snapshot(); m_revision = log.Revision(); }

    if (ImGui::Button("Clear")) { if (!m_entries.empty()) m_clearedUpTo = m_entries.back().id; m_selected = -1; }
    ImGui::SameLine(); ImGui::Checkbox("Info", &m_showInfo);
    ImGui::SameLine(); ImGui::Checkbox("Warnings", &m_showWarn);
    ImGui::SameLine(); ImGui::Checkbox("Errors", &m_showError);
    ImGui::SameLine(); ImGui::Checkbox("Auto-scroll", &m_autoScroll);
    ImGui::SameLine(); ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##cfilter", "Filter", m_filter, sizeof(m_filter));
    ImGui::Separator();

    std::vector<int> visible; std::string q = ToLowerAscii(m_filter);
    for (int i = 0; i < (int)m_entries.size(); ++i) {
        const LogEntry& e = m_entries[i];
        if (e.id <= m_clearedUpTo || e.level == LogLevel::Trace) continue;
        if ((e.level == LogLevel::Info && !m_showInfo) || (e.level == LogLevel::Warn && !m_showWarn) || (e.level == LogLevel::Error && !m_showError)) continue;
        if (!q.empty() && ToLowerAscii(e.message).find(q) == std::string::npos && ToLowerAscii(e.category).find(q) == std::string::npos) continue;
        visible.push_back(i);
    }
    float detailH = m_selected >= 0 ? ImGui::GetTextLineHeightWithSpacing() * 4 : 0;
    ImGui::BeginChild("##clist", ImVec2(0, -detailH), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    ImGuiListClipper clip; clip.Begin((int)visible.size());
    while (clip.Step()) for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
        int idx = visible[r]; const LogEntry& e = m_entries[idx];
        ImVec4 col = e.level == LogLevel::Error ? ImVec4(1.0f, 0.45f, 0.4f, 1) : e.level == LogLevel::Warn ? ImVec4(1.0f, 0.82f, 0.35f, 1) : ImGui::GetStyleColorVec4(ImGuiCol_Text);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        std::string line = "[" + e.category + "] " + e.message;
        if (ImGui::Selectable((line + "##" + std::to_string(e.id)).c_str(), m_selected == idx)) m_selected = idx;
        ImGui::PopStyleColor();
        if (ImGui::BeginPopupContextItem()) { if (ImGui::MenuItem("Copy")) ImGui::SetClipboardText(line.c_str()); ImGui::EndPopup(); }
    }
    if (m_autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
    if (m_selected >= 0 && m_selected < (int)m_entries.size()) {
        const LogEntry& e = m_entries[m_selected];
        ImGui::Separator();
        ImGui::TextWrapped("%s", e.message.c_str());
        if (!e.file.empty()) ImGui::TextDisabled("%s:%d  (t=%.2fs)", e.file.c_str(), e.line, e.time);
    }
    ImGui::End();
}
} // namespace sz::editor
