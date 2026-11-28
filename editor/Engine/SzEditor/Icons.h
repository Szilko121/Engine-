#pragma once
#include "SzEditor/ImGuiInclude.h"

namespace sz::editor {
// Vector icons drawn with ImDrawList (no image assets, no third-party artwork).
enum class Icon { Cube, Camera, Light, Empty, Folder, File, Eye, EyeOff, Lock, Unlock, Hand, Move, Rotate, Scale, Play, Stop, Pause, Step, ScriptCSharp, ScriptCpp, ScriptController, Material };
void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 color);
// Square icon button; returns true when clicked. `active` draws the pressed/selected background.
bool IconButton(const char* id, Icon icon, float size, bool active, const char* tooltip, bool enabled = true);
} // namespace sz::editor
