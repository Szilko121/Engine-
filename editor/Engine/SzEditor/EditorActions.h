#pragma once
#include "SzEditor/EditorContext.h"

namespace sz::editor {
std::vector<GameObject*> SelectedObjects(EditorContext& c);
GameObject* CreateEmptyObject(EditorContext& c, GameObject* parent = nullptr);
GameObject* CreatePrimitiveObject(EditorContext& c, BuiltinMesh mesh);
GameObject* CreateLightObject(EditorContext& c, LightType type);
GameObject* CreateCameraObject(EditorContext& c);
void DeleteSelection(EditorContext& c);
void DuplicateSelection(EditorContext& c);
void CopySelection(EditorContext& c);
void PasteObjects(EditorContext& c, GameObject* parent);
void SelectAll(EditorContext& c);
bool AttachScriptAsset(EditorContext& c, GameObject* object, const char* data, size_t size);
bool AddComponentToObject(EditorContext& c, GameObject* o, const std::string& typeName);
void RemoveComponentFromObject(EditorContext& c, GameObject* o, int index);
void AlignSelectionWithView(EditorContext& c, const Mat4& cameraWorld);
// Unity-style default content for a new scene: Main Camera + Directional Light.
void BuildDefaultScene(Scene& s);
} // namespace sz::editor
