#pragma once
// .szscene format v1 (see docs/FORMATS.md):
// { "format":"szscene", "version":1, "name":..., "objects":[ {id,name,active,tag,layer,parent?,hidden?,locked?,components:[{type,enabled,props{}}]} ] }
#include "SzScene/Scene.h"
#include "SzCore/FileUtil.h"

namespace sz {
constexpr int kSceneFormatVersion = 1;

Json SerializeComponent(const Component& c);
// Applies "enabled" and "props" from JSON; unknown / invalid properties become warnings, never silent.
void ApplyComponentJson(Component& c, const Json& j, std::vector<std::string>* warnings);

// Serialize whole subtrees (pre-order; roots carry no "parent" key).
Json SerializeObjects(const std::vector<const GameObject*>& roots);
// Creates objects from an "objects" array under `parent` at `index`. keepIds=true restores saved ids
// (fails if one is taken), false allocates fresh ids. Returns the created subtree roots; on failure the
// scene is untouched, the result is empty and *error is set.
std::vector<GameObject*> InstantiateObjects(Scene& scene, const Json& objects, GameObject* parent, int index,
                                            bool keepIds, std::vector<std::string>* warnings, std::string* error);

Json SceneToJson(const Scene& scene);
Result<void> SceneFromJson(Scene& emptyScene, const Json& json, std::vector<std::string>* warnings);
Result<void> SaveSceneFile(const Scene& scene, const fs::path& path);
Result<void> LoadSceneFile(Scene& emptyScene, const fs::path& path, std::vector<std::string>* warnings);
} // namespace sz
