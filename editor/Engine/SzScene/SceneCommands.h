#pragma once
#include "SzScene/Undo.h"
#include "SzScene/SceneSerializer.h"

namespace sz {
struct ObjectSnapshot { Json json; u64 parentId = 0; int index = 0; };

std::vector<GameObject*> FilterTopLevel(const std::vector<GameObject*>& objs);   // drops objects whose ancestor is also listed
std::vector<ObjectSnapshot> CaptureSnapshots(const Scene& scene, const std::vector<GameObject*>& topLevelRoots);

// Create/Delete: call AFTER the objects were created (snapshot taken post-creation) / BEFORE destroying them.
std::unique_ptr<Command> MakeCreateCommand(Scene& scene, std::vector<ObjectSnapshot> snaps, std::string name);
std::unique_ptr<Command> MakeDeleteCommand(Scene& scene, std::vector<ObjectSnapshot> snaps, std::string name);

// Performs the reparent (keepWorld) and returns the undo command, or nullptr if nothing valid moved.
std::unique_ptr<Command> ReparentObjects(Scene& scene, const std::vector<GameObject*>& objs, GameObject* newParent, int index, bool keepWorld);

struct PropChange { std::string prop; PropValue before, after; };
std::unique_ptr<Command> MakeSetPropertiesCommand(Scene& scene, u64 objectId, int componentIndex, std::vector<PropChange> changes, std::string name);

enum class ObjectField { Name, Active, Tag, Layer, Hidden, Locked };
void ApplyObjectField(GameObject& o, ObjectField f, const PropValue& v);
std::unique_ptr<Command> MakeSetObjectFieldCommand(Scene& scene, u64 objectId, ObjectField field, PropValue before, PropValue after);

// Add: call after adding. Remove: call with the component JSON captured before removal.
std::unique_ptr<Command> MakeComponentCommand(Scene& scene, u64 objectId, int index, Json componentJson, bool added);
std::unique_ptr<Command> MakeComponentEnabledCommand(Scene& scene, u64 objectId, int index, bool before, bool after);
std::unique_ptr<Command> MakeCompositeCommand(std::vector<std::unique_ptr<Command>> cmds, std::string name);
} // namespace sz
