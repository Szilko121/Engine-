#include "SzEditor/SceneViewPanel.h"
#include "SzEditor/EditorActions.h"
#include "SzEditor/Icons.h"
#include "SzCore/Log.h"
#include <array>
#include <cstdio>

namespace sz::editor {
namespace {
const MeshData& CachedMesh(BuiltinMesh m) {
    static const std::vector<MeshData> cache = [] { std::vector<MeshData> v; for (int i = 0; i < (int)BuiltinMesh::Count; ++i) v.push_back(MakeBuiltinMesh((BuiltinMesh)i)); return v; }();
    return cache[(int)m];
}
const AABB& BMWPartBounds(int part) {
    static const std::array<AABB,8> bounds{{
        {{-0.63f,0.25f,-2.12f},{0.63f,1.38f,2.08f}},
        {{-0.64f,0.86f,-1.52f},{0.64f,1.42f,1.48f}},
        {{-0.84f,0.36f,-2.18f},{0.84f,0.92f,-1.70f}},
        {{-0.58f,0.56f,-1.38f},{0.58f,1.12f,1.10f}},
        {{-0.98f,-0.02f,-1.76f},{-0.38f,0.78f,-1.10f}},
        {{0.38f,-0.02f,-1.76f},{0.98f,0.78f,-1.10f}},
        {{-0.98f,-0.02f,1.10f},{-0.38f,0.78f,1.76f}},
        {{0.38f,-0.02f,1.10f},{0.98f,0.78f,1.76f}}
    }};
    return bounds[std::clamp(part,0,7)];
}
Vec3 GizmoPivot(GameObject* object, const Mat4& world) {
    if (const auto* surface = object->Get<NativeSurface>(); surface && surface->mesh == NativeMesh::BMW && surface->carPart > 0 && surface->carPart <= 8)
        return TransformPoint(world, BMWPartBounds(surface->carPart - 1).Center());
    return {world.at(0, 3), world.at(1, 3), world.at(2, 3)};
}
bool InstantiatePrefabAsset(EditorContext& c, const std::string& path, Vec3 dropPosition) {
    const AssetEntry* asset = c.assets.FindByPath(path);
    if (!asset || asset->type != AssetType::Prefab) return false;
    auto text = ReadTextFile(c.assets.AbsPath(path));
    if (!text) { SZ_ERROR("Prefab", "Could not read '{}': {}", path, text.error()); return false; }
    auto parsed = Json::Parse(text.value());
    if (!parsed) { SZ_ERROR("Prefab", "Could not parse '{}': {}", path, parsed.error()); return false; }
    const Json& document = parsed.value();
    if (document.Get("format").AsString() != "szprefab" || document.Get("version").AsInt(0) != 1 || !document.Get("objects").IsArray()) {
        SZ_ERROR("Prefab", "'{}' is not a supported SzEngine prefab", path);
        return false;
    }
    std::vector<std::string> warnings;
    std::string error;
    auto roots = InstantiateObjects(*c.scene, document.Get("objects"), nullptr, -1, false, &warnings, &error);
    for (const auto& warning : warnings) SZ_WARN("Prefab", "{}", warning);
    if (!error.empty() || roots.empty()) { SZ_ERROR("Prefab", "Could not instantiate '{}': {}", path, error); return false; }
    Vec3 center{};
    for (auto* root : roots) center += root->GetTransform().WorldPosition();
    center = center / static_cast<float>(roots.size());
    const Vec3 offset = dropPosition - center;
    for (auto* root : roots) {
        root->prefabRoot = true;
        root->GetTransform().SetWorldPosition(root->GetTransform().WorldPosition() + offset);
    }
    c.undo.Push(MakeCreateCommand(*c.scene, CaptureSnapshots(*c.scene, roots), "Drop Prefab"));
    c.selection.Clear();
    for (auto* root : roots) c.selection.Add(root->id);
    c.selectedAssetPath.clear();
    return true;
}
void HandlePrefabDrop(EditorContext& c, const Ray& ray, const ImGuiPayload* payload) {
    if (!payload || payload->DataSize <= 0) return;
    float t = 0.0f;
    Vec3 location{ray.o.x + ray.d.x * 10.0f, 0.0f, ray.o.z + ray.d.z * 10.0f};
    if (std::abs(ray.d.y) > 1e-5f) {
        const float hit = -ray.o.y / ray.d.y;
        if (hit > 0.0f) { t = hit; location = ray.o + ray.d * t; location.y = 0.0f; }
    }
    const char* data = static_cast<const char*>(payload->Data);
    const size_t size = static_cast<size_t>(payload->DataSize);
    for (size_t i = 0; i < size;) {
        std::string path(data + i);
        i += path.size() + 1;
        if (!path.empty()) InstantiatePrefabAsset(c, path, location);
    }
}
void AddLine(std::vector<LineVertex>& l, Vec3 a, Vec3 b, u32 col) { l.push_back({a.x, a.y, a.z, col}); l.push_back({b.x, b.y, b.z, col}); }
void AddCircle(std::vector<LineVertex>& l, Vec3 c, Vec3 u, Vec3 v, float r, u32 col, int seg = 40) {
    for (int i = 0; i < seg; ++i) {
        float a0 = 2 * kPi * i / seg, a1 = 2 * kPi * (i + 1) / seg;
        AddLine(l, c + (u * std::cos(a0) + v * std::sin(a0)) * r, c + (u * std::cos(a1) + v * std::sin(a1)) * r, col);
    }
}
const ImU32 kAxisCol[3] = {IM_COL32(232, 72, 72, 255), IM_COL32(100, 205, 100, 255), IM_COL32(74, 124, 245, 255)};
const ImU32 kHot = IM_COL32(255, 222, 70, 255);
}

void SceneViewPanel::UseStressCamera(float span) {
    m_cam.yaw=0;m_cam.pitch=8;m_cam.fov=60;m_cam.dist=1;m_cam.ortho=false;
    m_cam.pivot=Vec3{0,12,-span*0.5f-24}+CamForward()*m_cam.dist;
}
void SceneViewPanel::UseGraphicsCamera() {
    m_cam.yaw=0; m_cam.pitch=12; m_cam.fov=60; m_cam.dist=1; m_cam.ortho=false;
    m_cam.pivot=Vec3{0,7,-30}+CamForward();
}
void SceneViewPanel::UseGITestCamera() {
    m_cam.yaw=0;m_cam.pitch=0;m_cam.fov=45;m_cam.dist=13;
    m_cam.ortho=false;
    m_cam.pivot=Vec3{0,2.0f,-10.0f}+CamForward()*m_cam.dist;
}
void SceneViewPanel::UseGIWindowRoomCamera() {
    m_cam.yaw=-33.0f; m_cam.pitch=6.0f; m_cam.fov=48.0f; m_cam.dist=1.0f;
    m_cam.ortho=false;
    m_cam.pivot=Vec3{2.43f,1.65f,-2.20f}+CamForward()*m_cam.dist;
}
void SceneViewPanel::UseReflectionRoomCamera() {
    m_cam.yaw=-33.0f; m_cam.pitch=9.4f; m_cam.fov=43.21f; m_cam.dist=1.0f;
    m_cam.ortho=false;
    m_cam.pivot=Vec3{2.0f,0.80901f,-3.6f}+CamForward()*m_cam.dist;
}
void SceneViewPanel::UseBMWCamera() {
    m_cam.yaw = -44;
    m_cam.pitch = 2.75f;
    m_cam.fov = 30;
    m_cam.dist = 5.5f;
    m_cam.ortho = false;
    m_cam.pivot = Vec3{3.54f,0.94f,-4.12f}+CamForward()*m_cam.dist;
}
void SceneViewPanel::UseBMWPaintCloseupCamera() {
    // Look along the side panel at a shallow angle, where bad reflection
    // seams and varnish microstructure are easiest to see.
    m_cam.yaw=-55.0f;m_cam.pitch=1.5f;m_cam.fov=38.0f;
    m_cam.dist=1.2f;m_cam.ortho=false;
    m_cam.pivot=Vec3{1.38f,.85f,-.85f}+CamForward()*m_cam.dist;
}
void SceneViewPanel::UseBMWSunsetReferenceCamera() {
    // Side profile: the car's -Z nose faces screen left. Camera is slightly
    // above wheel height, with a small upward tilt and a low horizon.
    m_cam.yaw=-90.0f;
    m_cam.pitch=-1.97f;
    m_cam.fov=30.0f;
    m_cam.dist=6.75f;
    m_cam.ortho=false;
    m_cam.pivot=Vec3{6.75f,0.65f,-0.20f}+CamForward()*m_cam.dist;
}
void SceneViewPanel::UsePBRLaboratoryCamera() {
    m_cam.yaw=0;
    m_cam.pitch=25;
    m_cam.fov=60;
    m_cam.dist=30;
    m_cam.ortho=false;
    m_cam.pivot={0,1,8};
}void SceneViewPanel::UsePalmShowcaseCamera() {
    // Reference framing: the ivory BMW fills the lower middle of the frame,
    // its nose points to the right, and the low sun remains at the far left.
    // The pivot is intentionally just right of the car so the vehicle sits a
    // little left of centre, matching the supplied photograph.
    m_cam.yaw = 34.0f;
    m_cam.pitch = -2.0f;
    m_cam.fov = 42.0f;
    m_cam.dist = 7.20f;
    m_cam.ortho = false;
    m_cam.pivot = Vec3{0.80f,1.50f,0.0f};
}
void SceneViewPanel::UseGTACamera() {
    // Third-person side/rear framing: keep the car prominent while showing
    // enough of the lot and horizon for the golden-hour lighting to read.
    m_cam.yaw = -34.0f;
    m_cam.pitch = 10.0f;
    m_cam.fov = 48.0f;
    m_cam.dist = 8.5f;
    m_cam.ortho = false;
    m_cam.pivot = Vec3{4.2f,2.35f,-6.0f}+CamForward()*m_cam.dist;
}

void SceneViewPanel::StartPlay(EditorContext& c) {
    if(c.renderer)c.renderer->ResetTemporalHistory();
    m_scripts.Start(c);
    c.runtimeScene = m_scripts.scene.get();
    c.playingCamera = 0;
    c.playState = PlayState::Playing;
    c.ResetGameFps();
    open = true;
    m_gameTab = true;
    c.gameCameraPosition = CamPos();
    c.gameCameraYaw = m_cam.yaw;
    c.gameCameraPitch = m_cam.pitch;
    c.gameCameraFov = m_cam.fov;
    c.gameCameraNear = 0.05f;
    c.gameCameraFar = 3000.0f;
    c.gameCameraOrthoSize = 5.0f;
    c.gameCameraOrthographic = m_cam.ortho;

    m_lookSensitivity=0.16f;
    m_playerActive = false;
    bool foundCamera = false;
    c.scene->ForEach([&](GameObject& object) {
        auto* controller=object.Get<CharacterController>();
        bool playable=controller ? controller->enabled : object.tag=="Player";
        if (m_playerActive || (foundCamera && !playable)) return;
        for (auto* parent = &object; parent; parent = parent->parent)
            if (!parent->active || parent->editorHidden) return;
        const Camera* camera = object.Get<Camera>();
        if (!camera || !camera->enabled) return;
        const Mat4 world = object.GetTransform().WorldMatrix();
        const Vec3 forward = Normalize(world.Column(2));
        c.gameCameraPosition = world.Column(3);
        c.gameCameraYaw = std::atan2(forward.x, forward.z) * kRad2Deg;
        // RotationEuler maps positive X pitch to negative world-space forward Y.
        c.gameCameraPitch = -std::asin(Clamp(forward.y, -1.0f, 1.0f)) * kRad2Deg;
        c.gameCameraFov = Clamp(camera->fov, 1.0f, 179.0f);
        c.gameCameraNear = std::max(camera->nearClip, 0.001f);
        c.gameCameraFar = std::max(camera->farClip, c.gameCameraNear + 0.01f);
        c.gameCameraOrthoSize = std::max(camera->orthoSize, 0.01f);
        c.gameCameraOrthographic = camera->orthographic;
        if (playable) {
            c.renderer->SpawnPlayer(c.runtimeScene?*c.runtimeScene:*c.scene,c.gameCameraPosition,controller);
            m_lookSensitivity=controller ? controller->look : 0.16f;
            c.gameCameraPosition=c.renderer->MovePlayer({},false,false,0);
            c.playingCharacter=object.id;
            m_playerActive=true;
        }
        c.playingCamera = object.id;
        foundCamera = true;
    });
}

namespace {
class SoilStamp final : public Command {
public:
    struct Edit { int i,j; std::optional<AgriculturalTerrain::Soil> before,after; };
    Scene& scene;
    u64 object;
    std::vector<Edit> edits;
    SoilStamp(Scene& s,u64 id):scene(s),object(id){}
    void Apply(bool redo) {
        auto* obj=scene.Find(object);
        auto* field=obj?obj->Get<AgriculturalTerrain>():nullptr;
        if(!field) return;
        for(auto& edit:edits) {
            auto tile=field->chunk(edit.i,edit.j),cell=field->cell(edit.i,edit.j);
            auto& group=field->changes[tile];
            auto& value=redo?edit.after:edit.before;
            if(value) group[cell]=*value;
            else {group.erase(cell); if(group.empty()) field->changes.erase(tile);}
            field->invalidate(edit.i,edit.j);
        }
    }
    void Undo() override {Apply(false);}
    void Redo() override {Apply(true);}
    std::string Name() const override {return "Paint agricultural soil";}
};
}
void SceneViewPanel::StopPlay(EditorContext& c) {
    if(c.renderer)c.renderer->ResetTemporalHistory();
    c.playingCharacter=0;
    if(c.runtimeScene) c.runtimeScene->ForEach([&](GameObject& played) {
        auto* field=played.Get<AgriculturalTerrain>();
        auto* original=c.scene->Find(played.id);
        auto* target=original?original->Get<AgriculturalTerrain>():nullptr;
        if(!field || !target) return;
        auto stamp=std::make_unique<SoilStamp>(*c.scene,played.id);
        for(auto& [tile,cells]:field->changes) for(auto& [id,value]:cells) {
            int i=(tile%field->tiles)*field->samples+id%(field->samples+1);
            int j=(tile/field->tiles)*field->samples+id/(field->samples+1);
            SoilStamp::Edit edit{i,j,{},value};
            auto group=target->changes.find(tile);
            if(group!=target->changes.end()) {
                auto old=group->second.find(id);
                if(old!=group->second.end()) {
                    edit.before=old->second;
                    if(old->second==value) continue;
                }
            }
            stamp->edits.push_back(edit);
        }
        if(!stamp->edits.empty()) { stamp->Redo(); c.undo.Push(std::move(stamp)); }
    });
    c.runtimeScene = nullptr;
    c.playingCamera = 0;
    m_scripts.Stop();
    c.playState = PlayState::Stopped;
    c.ResetGameFps();
    m_gameTab = false;
}

void SceneViewPanel::TogglePause(EditorContext& c) {
    if (c.playState == PlayState::Playing) c.playState = PlayState::Paused;
    else if (c.playState == PlayState::Paused) c.playState = PlayState::Playing;
}

Vec3 SceneViewPanel::CamForward() const { return TransformVector(RotationEuler({m_cam.pitch, m_cam.yaw, 0}), {0, 0, 1}); }
Vec3 SceneViewPanel::CamPos() const { return m_cam.pivot - CamForward() * m_cam.dist; }
Mat4 SceneViewPanel::CameraWorld() const { return Translation(CamPos()) * RotationEuler({m_cam.pitch, m_cam.yaw, 0}); }

void SceneViewPanel::FocusSelection(EditorContext& c) {
    AABB box;
    for (auto* o : SelectedObjects(c)) {
        Mat4 w = o->GetTransform().WorldMatrix();
        if (auto* mf = o->Get<MeshFilter>()) box.Merge(TransformAABB(CachedMesh(mf->mesh).bounds, w));
        else { Vec3 p{w.at(0, 3), w.at(1, 3), w.at(2, 3)}; box.Encapsulate(p - Vec3{0.5f, 0.5f, 0.5f}); box.Encapsulate(p + Vec3{0.5f, 0.5f, 0.5f}); }
    }
    if (!box.IsValid()) return;
    m_cam.pivot = box.Center();
    m_cam.dist = std::max(Length(box.Extents()) * 2.6f, 1.5f);
}

void SceneViewPanel::Navigate(EditorContext& c, bool hovered, bool active, Vec2 vp) {
    ImGuiIO& io = ImGui::GetIO();
    Vec3 fwd = CamForward(), right = Normalize(Cross({0, 1, 0}, fwd)), up = Cross(fwd, right);
    const bool alt = io.KeyAlt;
    if (hovered && io.MouseWheel != 0.0f && !io.MouseDown[1]) m_cam.dist = Clamp(m_cam.dist * std::pow(0.88f, io.MouseWheel), 0.05f, 20000.0f);
    if (!active || m_drag.active) return;
    float wpp = 2.0f * std::tan(m_cam.fov * 0.5f * kDeg2Rad) * m_cam.dist / vp.y;      // world units per pixel at the pivot
    if (io.MouseDown[1] && !alt) {                                                      // fly: look around the camera position + WASD/QE
        Vec3 pos = CamPos();
        m_cam.yaw += io.MouseDelta.x * 0.2f; m_cam.pitch = Clamp(m_cam.pitch + io.MouseDelta.y * 0.2f, -89.0f, 89.0f);
        if (io.MouseWheel != 0.0f) m_cam.flySpeed = Clamp(m_cam.flySpeed * std::pow(1.25f, io.MouseWheel), 0.2f, 500.0f);
        fwd = CamForward(); right = Normalize(Cross({0, 1, 0}, fwd)); up = Cross(fwd, right);
        float sp = m_cam.flySpeed * (io.KeyShift ? 3.0f : 1.0f) * io.DeltaTime;
        Vec3 mv{};
        if (ImGui::IsKeyDown(ImGuiKey_W)) mv += fwd; if (ImGui::IsKeyDown(ImGuiKey_S)) mv -= fwd;
        if (ImGui::IsKeyDown(ImGuiKey_D)) mv += right; if (ImGui::IsKeyDown(ImGuiKey_A)) mv -= right;
        if (ImGui::IsKeyDown(ImGuiKey_E)) mv += Vec3{0, 1, 0}; if (ImGui::IsKeyDown(ImGuiKey_Q)) mv -= Vec3{0, 1, 0};
        pos += mv * sp;
        m_cam.pivot = pos + fwd * m_cam.dist;
    } else if (io.MouseDown[2]) {                                                       // pan
        m_cam.pivot += (-right * io.MouseDelta.x + up * io.MouseDelta.y) * wpp;
    } else if (io.MouseDown[0] && alt) {                                                // orbit
        m_cam.yaw += io.MouseDelta.x * 0.3f; m_cam.pitch = Clamp(m_cam.pitch + io.MouseDelta.y * 0.3f, -89.0f, 89.0f);
    } else if (io.MouseDown[1] && alt) {                                                // zoom
        m_cam.dist = Clamp(m_cam.dist * std::exp(io.MouseDelta.y * 0.01f), 0.05f, 20000.0f);
    }
    (void)c;
}

GameObject* SceneViewPanel::Pick(EditorContext& c, Vec2 mouse, Vec2 vp, const Mat4& viewProj, const Ray& ray) {
    GameObject* bestMesh = nullptr; float bestT = 1e30f;
    GameObject* bestIcon = nullptr; float bestIconDepth = 1e30f, bestIconDist = 14.0f;
    std::function<void(GameObject*, const Mat4&)> visit = [&](GameObject* o, const Mat4& parentWorld) {
        if (!o->active || o->editorHidden) return;
        Mat4 w = parentWorld * o->GetTransform().LocalMatrix();
        if (!o->editorLocked) {
            if (const auto* surface=o->Get<NativeSurface>(); surface && surface->enabled && surface->mesh==NativeMesh::BMW) {
                Mat4 inverse;
                float hitDistance;
                const int part=surface->carPart>0 ? surface->carPart-1 : 0;
                const AABB& bounds=BMWPartBounds(part);
                if (Inverse(w,inverse) && RayAABB(TransformRay(ray,inverse),bounds,hitDistance) && hitDistance<bestT) {
                    bestT=hitDistance;
                    bestMesh=o;
                }
            } else if (auto* mf = o->Get<MeshFilter>(); mf && mf->enabled) {
                const auto* renderer = o->Get<MeshRenderer>();
                Mat4 inv;
                if (renderer && renderer->enabled && Inverse(w, inv)) {
                    if (!mf->meshAsset.empty()) {
                        if (c.renderer && c.renderer->PickExternalMesh(*mf,TransformRay(ray,inv),bestT)) bestMesh=o;
                    } else {
                    Ray lr = TransformRay(ray, inv); const MeshData& m = CachedMesh(mf->mesh); float t;
                    if (RayAABB(lr, m.bounds, t) && t < bestT) {
                        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
                            const Vertex &a = m.vertices[m.indices[i]], &b = m.vertices[m.indices[i + 1]], &d = m.vertices[m.indices[i + 2]];
                            if (RayTriangle(lr, {a.px, a.py, a.pz}, {b.px, b.py, b.pz}, {d.px, d.py, d.pz}, t) && t < bestT) { bestT = t; bestMesh = o; }
                        }
                    }
                    }
                }
            } else if (o->Get<Camera>() || o->Get<Light>()) {
                Vec3 p{w.at(0, 3), w.at(1, 3), w.at(2, 3)}; Vec2 s;
                if (WorldToScreen(viewProj, p, vp, s)) {
                    float d = std::sqrt((s.x - mouse.x) * (s.x - mouse.x) + (s.y - mouse.y) * (s.y - mouse.y));
                    if (d < bestIconDist) { bestIconDist = d; bestIcon = o; bestIconDepth = Dot(p - ray.o, ray.d); }
                }
            }
        }
        for (auto* k : o->children) visit(k, w);
    };
    for (auto* r : c.scene->Roots()) visit(r, Mat4::Identity());
    if (bestIcon && (!bestMesh || bestIconDepth < bestT)) return bestIcon;
    return bestMesh;
}

RenderView::Grid SceneViewPanel::BuildGrid(Vec2 viewportSize) const {
    RenderView::Grid grid;
    if (!m_grid || m_wireframe) return grid;
    const float worldPerPixel = 2.0f * std::tan(m_cam.fov * 0.5f * kDeg2Rad) * std::max(m_cam.dist, 0.1f)
        / std::max(viewportSize.y, 1.0f);
    const float desired = std::max(worldPerPixel * 64.0f, 1e-4f);
    const float decade = std::pow(10.0f, std::floor(std::log10(desired)));
    const float ratio = desired / decade;
    grid.spacing = (ratio < 1.6f ? 1.0f : ratio < 3.5f ? 2.0f : ratio < 7.5f ? 5.0f : 10.0f) * decade;
    grid.centerX = std::floor(m_cam.pivot.x / grid.spacing + 0.5f) * grid.spacing;
    grid.centerZ = std::floor(m_cam.pivot.z / grid.spacing + 0.5f) * grid.spacing;
    grid.enabled = true;
    return grid;
}

void SceneViewPanel::BuildOverlayLines(EditorContext& c, std::vector<LineVertex>& L) {
    if (!m_gizmos) return;
    std::function<void(GameObject*, const Mat4&)> visit = [&](GameObject* o, const Mat4& parentWorld) {
        if (!o->active || o->editorHidden) return;
        Mat4 w = parentWorld * o->GetTransform().LocalMatrix();
        bool sel = c.selection.Contains(o->id); Vec3 p{w.at(0, 3), w.at(1, 3), w.at(2, 3)};
        u32 col = sel ? PackColor(1.0f, 0.65f, 0.15f) : PackColor(0.62f, 0.62f, 0.66f);
        if (auto* cam = o->Get<Camera>()) {
            float d = 1.5f, hh = cam->orthographic ? cam->orthoSize * 0.3f : d * std::tan(cam->fov * 0.5f * kDeg2Rad) * 0.5f, hw = hh * (16.0f / 9.0f);
            Vec3 k[4] = {TransformPoint(w, {-hw, -hh, d}), TransformPoint(w, {hw, -hh, d}), TransformPoint(w, {hw, hh, d}), TransformPoint(w, {-hw, hh, d})};
            for (int i = 0; i < 4; ++i) { AddLine(L, p, k[i], col); AddLine(L, k[i], k[(i + 1) % 4], col); }
        }
        if (auto* l = o->Get<Light>()) {
            Vec3 fwd = Normalize(TransformVector(w, {0, 0, 1})), u = Normalize(TransformVector(w, {1, 0, 0})), v = Normalize(TransformVector(w, {0, 1, 0}));
            u32 lc = sel ? PackColor(1.0f, 0.85f, 0.3f) : PackColor(0.75f, 0.68f, 0.35f);
            if (sel && l->type == LightType::Directional) { AddLine(L, p, p + fwd * 2.0f, lc); AddCircle(L, p, u, v, 0.35f, lc, 24); }
            else if (sel && l->type == LightType::Point) { Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}; AddCircle(L, p, x, y, l->range, lc); AddCircle(L, p, y, z, l->range, lc); AddCircle(L, p, x, z, l->range, lc); }
            else if (sel && l->type == LightType::Spot) {
                float r = l->range * std::tan(l->spotAngle * 0.5f * kDeg2Rad); Vec3 e = p + fwd * l->range;
                AddCircle(L, e, u, v, r, lc); for (int i = 0; i < 4; ++i) AddLine(L, p, e + (u * std::cos(i * kPi / 2) + v * std::sin(i * kPi / 2)) * r, lc);
            }
        }
        for (auto* k : o->children) visit(k, w);
    };
    for (auto* r : c.scene->Roots()) visit(r, Mat4::Identity());
}

void SceneViewPanel::BeginDrag(EditorContext& c, int axis, const Ray& ray, Vec2 mouse) {
    GameObject* act = c.Active(); if (!act) return;
    Mat4 W = act->GetTransform().WorldMatrix();
    Drag d; d.active = true; d.axis = axis; d.mode = c.tool; d.origin = GizmoPivot(act, W);
    Vec3 ax[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    bool local = c.localSpace || c.tool == GizmoTool::Scale;
    if (local) for (int i = 0; i < 3; ++i) ax[i] = Normalize(W.Column(i));
    d.axisDir = axis < 3 ? ax[axis] : Vec3{0, 1, 0};
    d.gizmoLen = m_drag.gizmoLen; d.startMouseY = mouse.y;
    if (c.tool == GizmoTool::Move || (c.tool == GizmoTool::Scale && axis < 3)) { float t = 0; if (!ClosestLineParamToRay(d.origin, d.axisDir, ray, t)) return; d.startT = t; }
    if (c.tool == GizmoTool::Rotate) { float t; if (!RayPlane(ray, d.origin, d.axisDir, t)) return; d.startVec = Normalize(ray.o + ray.d * t - d.origin); }
    for (auto* o : FilterTopLevel(SelectedObjects(c))) {
        auto& tr = o->GetTransform();
        d.targets.push_back({o->id, tr.WorldMatrix(), tr.localPosition, tr.localEuler, tr.localScale});
    }
    m_drag = std::move(d);
}

void SceneViewPanel::UpdateDrag(EditorContext& c, const Ray& ray, Vec2 mouse) {
    const bool snap = c.snapEnabled != ImGui::GetIO().KeyCtrl;
    switch (m_drag.mode) {
    case GizmoTool::Move: {
        float t; if (!ClosestLineParamToRay(m_drag.origin, m_drag.axisDir, ray, t)) return;
        float d = t - m_drag.startT; if (snap) d = std::round(d);
        for (auto& tg : m_drag.targets) if (auto* o = c.scene->Find(tg.id)) o->GetTransform().SetWorldPosition(Vec3{tg.startWorld.at(0, 3), tg.startWorld.at(1, 3), tg.startWorld.at(2, 3)} + m_drag.axisDir * d);
        break; }
    case GizmoTool::Rotate: {
        float t; if (!RayPlane(ray, m_drag.origin, m_drag.axisDir, t)) return;
        Vec3 v = Normalize(ray.o + ray.d * t - m_drag.origin);
        float ang = std::atan2(Dot(Cross(m_drag.startVec, v), m_drag.axisDir), Dot(m_drag.startVec, v));
        if (snap) { float step = 15.0f * kDeg2Rad; ang = std::round(ang / step) * step; }
        Mat4 pm = Translation(m_drag.origin) * RotationAxisAngle(m_drag.axisDir, ang) * Translation(-m_drag.origin);
        for (auto& tg : m_drag.targets) if (auto* o = c.scene->Find(tg.id)) o->GetTransform().SetWorldMatrix(pm * tg.startWorld);
        break; }
    case GizmoTool::Scale: {
        float f = 1.0f;
        if (m_drag.axis < 3) { float t; if (!ClosestLineParamToRay(m_drag.origin, m_drag.axisDir, ray, t)) return; f = 1.0f + (t - m_drag.startT) / std::max(m_drag.gizmoLen, 1e-4f); }
        else f = 1.0f + (m_drag.startMouseY - mouse.y) * 0.01f;
        if (snap) f = std::round(f * 10.0f) / 10.0f;
        f = std::max(f, 0.001f);
        for (auto& tg : m_drag.targets) if (auto* o = c.scene->Find(tg.id)) {
            Vec3 s = tg.scale;
            if (m_drag.axis < 3) s[m_drag.axis] *= f; else s = s * f;
            o->GetTransform().localScale = s;
        }
        break; }
    default: break;
    }
}

void SceneViewPanel::EndDrag(EditorContext& c) {
    std::vector<std::unique_ptr<Command>> cmds;
    for (auto& tg : m_drag.targets) {
        auto* o = c.scene->Find(tg.id); if (!o) continue;
        auto& t = o->GetTransform(); std::vector<PropChange> ch;
        if (!(t.localPosition == tg.pos)) ch.push_back({"position", PropValue(tg.pos), PropValue(t.localPosition)});
        if (!(t.localEuler == tg.euler)) ch.push_back({"rotation", PropValue(tg.euler), PropValue(t.localEuler)});
        if (!(t.localScale == tg.scale)) ch.push_back({"scale", PropValue(tg.scale), PropValue(t.localScale)});
        if (!ch.empty()) cmds.push_back(MakeSetPropertiesCommand(*c.scene, tg.id, 0, std::move(ch), "Transform"));
    }
    if (!cmds.empty()) { const char* n = m_drag.mode == GizmoTool::Move ? "Move" : m_drag.mode == GizmoTool::Rotate ? "Rotate" : "Scale"; c.undo.SealTop(); c.undo.Push(MakeCompositeCommand(std::move(cmds), n)); c.undo.SealTop(); }
    m_drag = Drag();
}

void SceneViewPanel::Gizmo(EditorContext& c, ImVec2 imgMin, Vec2 vp, const Mat4& viewProj, const Mat4& invVP, bool hovered, bool navigating) {
    GameObject* act = c.Active();
    if (!m_gizmos || !act || c.tool == GizmoTool::View) { if (m_drag.active) EndDrag(c); m_hoverAxis = -1; return; }
    ImGuiIO& io = ImGui::GetIO();
    Vec2 mouse{io.MousePos.x - imgMin.x, io.MousePos.y - imgMin.y};
    Ray ray = ScreenToRay(mouse, vp, invVP);
    Mat4 W = act->GetTransform().WorldMatrix();
    Vec3 o = GizmoPivot(act, W);
    Vec3 ax[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    if (c.localSpace || c.tool == GizmoTool::Scale) for (int i = 0; i < 3; ++i) ax[i] = Normalize(W.Column(i));
    float wpp;
    if (m_cam.ortho) wpp = 2.0f * m_cam.dist * std::tan(m_cam.fov * 0.5f * kDeg2Rad) / vp.y;
    else wpp = 2.0f * std::tan(m_cam.fov * 0.5f * kDeg2Rad) * std::max(Dot(o - CamPos(), CamForward()), 0.01f) / vp.y;
    float len = m_gizmoPixelLen * ImGui::GetFontSize() / 15.0f * wpp;
    m_drag.gizmoLen = m_drag.active ? m_drag.gizmoLen : len;
    auto proj = [&](Vec3 p, Vec2& out) { return WorldToScreen(viewProj, p, vp, out); };
    Vec2 so; if (!proj(o, so)) { m_hoverAxis = -1; return; }

    // Hover test
    if (!m_drag.active) {
        m_hoverAxis = -1; float best = 1e9f;
        if (hovered && !navigating) {
            for (int i = 0; i < 3; ++i) {
                float d = 1e9f;
                if (c.tool == GizmoTool::Rotate) {
                    Vec3 u = ax[(i + 1) % 3], v = ax[(i + 2) % 3]; Vec2 prev; bool hp = false;
                    for (int k = 0; k <= 48; ++k) {
                        float a = 2 * kPi * k / 48; Vec2 s; bool ok = proj(o + (u * std::cos(a) + v * std::sin(a)) * len * 0.9f, s);
                        if (ok && hp) d = std::min(d, DistancePointSegment2D(mouse, prev, s));
                        prev = s; hp = ok;
                    }
                } else { Vec2 e; if (proj(o + ax[i] * len, e)) d = DistancePointSegment2D(mouse, so, e); }
                if (d < 9.0f && d < best) { best = d; m_hoverAxis = i; }
            }
            if (c.tool == GizmoTool::Scale) { float dc = std::sqrt((mouse.x - so.x) * (mouse.x - so.x) + (mouse.y - so.y) * (mouse.y - so.y)); if (dc < 11.0f) m_hoverAxis = 3; }
        }
        if (m_hoverAxis >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) { BeginDrag(c, m_hoverAxis, ray, mouse); m_clickPending = false; }
    }
    if (m_drag.active) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) UpdateDrag(c, ray, mouse); else EndDrag(c);
    }

    // Draw
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto P = [&](Vec2 s) { return ImVec2(imgMin.x + s.x, imgMin.y + s.y); };
    auto colOf = [&](int i) { return (m_hoverAxis == i || (m_drag.active && m_drag.axis == i)) ? kHot : kAxisCol[i]; };
    for (int i = 0; i < 3; ++i) {
        float th = (m_hoverAxis == i || (m_drag.active && m_drag.axis == i)) ? 3.5f : 2.5f;
        if (c.tool == GizmoTool::Rotate) {
            Vec3 u = ax[(i + 1) % 3], v = ax[(i + 2) % 3]; std::vector<ImVec2> pts;
            for (int k = 0; k <= 48; ++k) { float a = 2 * kPi * k / 48; Vec2 s; if (proj(o + (u * std::cos(a) + v * std::sin(a)) * len * 0.9f, s)) pts.push_back(P(s)); }
            if (pts.size() > 1) dl->AddPolyline(pts.data(), (int)pts.size(), colOf(i), 0, th);
        } else {
            Vec2 e; if (!proj(o + ax[i] * len, e)) continue;
            dl->AddLine(P(so), P(e), colOf(i), th);
            if (c.tool == GizmoTool::Move) {
                ImVec2 d = ImVec2(e.x - so.x, e.y - so.y); float l = std::sqrt(d.x * d.x + d.y * d.y); if (l < 1) continue; d = d / l; ImVec2 n(-d.y, d.x);
                dl->AddTriangleFilled(P(e) + d * 14.0f, P(e) + n * 6.0f, P(e) - n * 6.0f, colOf(i));
            } else dl->AddRectFilled(P(e) - ImVec2(5, 5), P(e) + ImVec2(5, 5), colOf(i));
        }
    }
    if (c.tool == GizmoTool::Scale) dl->AddRectFilled(P(so) - ImVec2(6, 6), P(so) + ImVec2(6, 6), colOf(3));
    else dl->AddCircleFilled(P(so), 3.0f, IM_COL32(230, 230, 230, 255));
}

void SceneViewPanel::OnGui(EditorContext& c) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    bool visible = ImGui::Begin(m_gameTab ? "Game" : m_title, c.standaloneGame ? nullptr : &open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | (c.standaloneGame ? ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings : 0));
    ImGui::PopStyleVar();
    if (!open && m_gameTab) { StopPlay(c); open = true; ImGui::End(); return; }
    if (!visible) { c.scenePreviewTarget = nullptr; ImGui::End(); return; }

    if (!m_gameTab) {
        ImGui::SetNextItemWidth(96); int shade = m_wireframe ? 1 : 0;
        if (ImGui::Combo("##shade", &shade, "Shaded\0Wireframe\0")) m_wireframe = shade == 1;
        ImGui::SameLine(); if (ImGui::Button(m_cam.ortho ? "Ortho" : "Persp")) m_cam.ortho = !m_cam.ortho;
        ImGui::SameLine(); ImGui::Checkbox("Grid", &m_grid);
        ImGui::SameLine(); ImGui::Checkbox("Gizmos", &m_gizmos);
        if(c.Active() && c.Active()->Get<AgriculturalTerrain>()) {
            const char* brushes[]={"Select","Stubble","Plow","Moisture","Soil state","Direction","Reset"};
            ImGui::SameLine(); ImGui::SetNextItemWidth(105);
            ImGui::Combo("Brush",&m_soilBrush,brushes,7);
            if(m_soilBrush) {
                ImGui::SameLine(); ImGui::SetNextItemWidth(65);
                ImGui::SliderFloat("Radius",&m_brushRadius,.3f,8.f,"%.1f m");
                if(m_soilBrush==2 || m_soilBrush==5) { ImGui::SameLine(); ImGui::SetNextItemWidth(70); ImGui::SliderFloat("Angle",&m_brushAngle,-180.f,180.f); }
                if(m_soilBrush==3) { ImGui::SameLine(); ImGui::SetNextItemWidth(70); ImGui::SliderFloat("Water",&m_brushWater,0.f,1.f); }
                if(m_soilBrush==4) {
                    const char* states[]={"Untouched","WheatStubble","Plowed","Cultivated","Seeded","Growing","Harvested","Compacted","Muddy","Grass"};
                    ImGui::SameLine(); ImGui::SetNextItemWidth(100); ImGui::Combo("State",&m_soilState,states,10);
                }
            }
        } else m_soilBrush=0;
    }
    if (!m_gameTab) ImGui::Spacing();

    ImVec2 avail = ImGui::GetContentRegionAvail();
    UINT w = (UINT)std::max(avail.x, 16.0f), h = (UINT)std::max(avail.y, 16.0f);
    ImVec2 pos = ImGui::GetCursorScreenPos(), size((float)w, (float)h);
    UINT renderWidth=w,renderHeight=h;
    if(c.renderWidth>0 && c.renderHeight>0) {
        renderWidth=static_cast<UINT>(c.renderWidth);
        renderHeight=static_cast<UINT>(c.renderHeight);
        float ratio=float(renderWidth)/renderHeight;
        size.x=std::min(avail.x,avail.y*ratio);
        size.y=size.x/ratio;
    }
    ViewTarget& target = c.renderer->AcquireTarget(m_gameTab ? 1u : 0u, renderWidth, renderHeight);
    c.scenePreviewTarget = &target;
    ImGui::Image((ImTextureID)target.color->srv.gpu.ptr, size);
    char performance[96];
    if (m_gameTab && c.playState != PlayState::Stopped) {
        const double fps = c.gameFps;
        std::snprintf(performance, sizeof(performance), "GAME  %.0f FPS   %.2f ms", fps, fps > 0.0 ? 1000.0 / fps : 0.0);
    } else if (m_gameTab) std::snprintf(performance, sizeof(performance), "GAME  STOPPED");
    else {
        const float fps = ImGui::GetIO().Framerate;
        std::snprintf(performance, sizeof(performance), "EDITOR  %.0f FPS   %.2f ms", fps, fps > 0.0f ? 1000.0f / fps : 0.0f);
    }
    ImDrawList* hud = ImGui::GetWindowDrawList();
    const ImVec2 badgeMin(pos.x + 9.0f, pos.y + 9.0f);
    const ImVec2 badgeSize(ImGui::CalcTextSize(performance).x + 18.0f, ImGui::GetTextLineHeight() + 10.0f);
    hud->AddRectFilled(badgeMin, badgeMin + badgeSize, IM_COL32(11, 17, 25, 220), 4.0f);
    hud->AddText(badgeMin + ImVec2(9.0f, 5.0f), IM_COL32(222, 232, 245, 255), performance);
    ImGui::SetCursorScreenPos(pos);
    ImGui::InvisibleButton("##sceneinput", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    ImGuiIO& io = ImGui::GetIO();
    const Vec2 vp{size.x, size.y}; const Vec2 mouse{io.MousePos.x - pos.x, io.MousePos.y - pos.y};

    if (m_gameTab) {
        if (auto* object = c.scene->Find(c.playingCamera)) {
            if (const auto* camera = object->Get<Camera>(); camera && camera->enabled) {
                c.gameCameraFov = Clamp(camera->fov, 1.0f, 179.0f);
                c.gameCameraNear = std::max(camera->nearClip, 0.001f);
                c.gameCameraFar = std::max(camera->farClip, c.gameCameraNear + 0.01f);
                c.gameCameraOrthoSize = std::max(camera->orthoSize, 0.01f);
                c.gameCameraOrthographic = camera->orthographic;
            }
        }
        auto* player=c.scene->Find(c.playingCharacter);
        auto* settings=player ? player->Get<CharacterController>() : nullptr;
        if (settings) {
            c.renderer->ConfigurePlayer(settings);
            m_lookSensitivity=settings->look;
            c.gameCameraPosition=c.renderer->MovePlayer({},false,false,0);
        }
        const bool fixedReference = c.scene && c.scene->name == "Reflection Room Reference";
        if (!fixedReference && (!m_playerActive || (player && (!settings || settings->enabled))) && c.playState == PlayState::Playing && hovered && !io.WantTextInput) {
            const float dt = Clamp(io.DeltaTime, 0.0f, 0.05f);
            if (m_playerActive || ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
                c.gameCameraYaw += io.MouseDelta.x * m_lookSensitivity;
                c.gameCameraPitch = Clamp(c.gameCameraPitch + io.MouseDelta.y * m_lookSensitivity, -89.0f, 89.0f);
            }
            Vec3 forward{std::sin(c.gameCameraYaw * kDeg2Rad), 0.0f, std::cos(c.gameCameraYaw * kDeg2Rad)};
            Vec3 right{std::cos(c.gameCameraYaw * kDeg2Rad), 0.0f, -std::sin(c.gameCameraYaw * kDeg2Rad)};
            Vec3 movement{};
            if (ImGui::IsKeyDown(ImGuiKey_W)) movement += forward;
            if (ImGui::IsKeyDown(ImGuiKey_S)) movement -= forward;
            if (ImGui::IsKeyDown(ImGuiKey_D)) movement += right;
            if (ImGui::IsKeyDown(ImGuiKey_A)) movement -= right;
            if (ImGui::IsKeyDown(ImGuiKey_E) || ImGui::IsKeyDown(ImGuiKey_Space)) movement.y += 1.0f;
            if (ImGui::IsKeyDown(ImGuiKey_Q) || ImGui::IsKeyDown(ImGuiKey_LeftCtrl)) movement.y -= 1.0f;
            const float speed = (io.KeyShift ? 20.0f : 5.0f) * dt;
            Vec3 previous=c.gameCameraPosition;
            if (m_playerActive)
                c.gameCameraPosition=c.renderer->MovePlayer({movement.x,0,movement.z},io.KeyShift,ImGui::IsKeyPressed(ImGuiKey_Space,false),dt);
            else c.gameCameraPosition += Normalize(movement) * speed;
            if(m_playerActive && c.runtimeScene && c.runtimeScene->Find(c.playingCharacter)) if(auto* plow=c.runtimeScene->Find(c.playingCharacter)->Get<AgriculturalPlowComponent>()) {
                if(ImGui::IsKeyPressed(ImGuiKey_P,false)) plow->lowered=!plow->lowered;
                c.renderer->WorkPlow(*c.runtimeScene,*plow,previous);
            }
        }

        const Mat4 cameraWorld = Translation(c.gameCameraPosition) * RotationEuler({c.gameCameraPitch, c.gameCameraYaw, 0.0f});
        Mat4 gameView; Inverse(cameraWorld, gameView);
        const float aspect = size.x / size.y;
        const Mat4 gameProj = c.gameCameraOrthographic
            ? OrthoLH(2.0f * c.gameCameraOrthoSize * aspect, 2.0f * c.gameCameraOrthoSize, c.gameCameraNear, c.gameCameraFar)
            : PerspectiveLH(c.gameCameraFov * kDeg2Rad, aspect, c.gameCameraNear, c.gameCameraFar);
        if (c.playState == PlayState::Playing) m_scripts.Tick(io.DeltaTime);
        ViewRequest req; req.scene=m_scripts.scene.get(); req.target = &target; req.gameView = c.playState != PlayState::Stopped; req.useSelection = false;
        req.view.view = gameView; req.view.proj = gameProj; req.view.cameraPos = c.gameCameraPosition;
        req.view.msaa = c.nativeMsaa; req.view.shadows = c.nativeShadows; req.view.instancing=c.nativeInstancing; req.view.motionDebug=c.nativeMotionDebug; req.view.gBufferDebug=c.nativeGBufferDebug;
        c.viewRequests.push_back(std::move(req));
        ImGui::End();
        return;
    }

    Navigate(c, hovered, active, vp);
    const bool navigating = active && (io.MouseDown[1] || io.MouseDown[2] || (io.KeyAlt && io.MouseDown[0]));

    if ((hovered || active) && !io.MouseDown[1] && !io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) c.tool = GizmoTool::View;
        if (ImGui::IsKeyPressed(ImGuiKey_W, false)) c.tool = GizmoTool::Move;
        if (ImGui::IsKeyPressed(ImGuiKey_E, false)) c.tool = GizmoTool::Rotate;
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) c.tool = GizmoTool::Scale;
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) c.focusSelectionRequested = true;
    }
    if (c.focusSelectionRequested) { FocusSelection(c); c.focusSelectionRequested = false; }

    // --- matrices ---
    float aspect = size.x / size.y;
    Mat4 view; Inverse(CameraWorld(), view);
    Mat4 proj = m_cam.ortho ? OrthoLH(2.0f * aspect * m_cam.dist * std::tan(m_cam.fov * 0.5f * kDeg2Rad), 2.0f * m_cam.dist * std::tan(m_cam.fov * 0.5f * kDeg2Rad), 0.01f, 5000.0f)
                            : PerspectiveLH(m_cam.fov * kDeg2Rad, aspect, 0.05f, 3000.0f);
    Mat4 vpm = proj * view, inv; Inverse(vpm, inv);
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload("SZ_ATTACH_ASSET")) {
            auto* hit = Pick(c, mouse, vp, vpm, ScreenToRay(mouse, vp, inv));
            AttachScriptAsset(c, hit, static_cast<const char*>(payload->Data), payload->DataSize);
        }
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SZ_ASSETS"))
            HandlePrefabDrop(c, ScreenToRay(mouse, vp, inv), payload);
        ImGui::EndDragDropTarget();
    }
    c.selection.Prune(*c.scene);

    // --- gizmo interaction (before picking so it can claim the click) ---
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(pos, pos + size, true);
    if(!m_soilBrush) Gizmo(c, pos, vp, vpm, inv, hovered, navigating);
    else if(hovered && !navigating && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && c.Active()) {
        auto* field=c.Active()->Get<AgriculturalTerrain>();
        Mat4 local;
        if(field && field->enabled && Inverse(c.Active()->GetTransform().WorldMatrix(),local)) {
            Ray ray=TransformRay(ScreenToRay(mouse,vp,inv),local);
            float t;
            if(RayAABB(ray,{{0,-1,0},{256,1,256}},t)) {
                for(t=std::max(t,0.f);t<4500;t+=.1f) {
                    Vec3 hit=ray.o+ray.d*t;
                    if(hit.x<-.01f || hit.z<-.01f || hit.x>256.01f || hit.z>256.01f || hit.y < -1.1f) break;
                    if(hit.y>field->surface(hit.x,hit.z)) continue;
                    auto stamp=std::make_unique<SoilStamp>(*c.scene,c.Active()->id);
                    for(int j=std::max(0,int((hit.z-m_brushRadius)/field->spacing)); j<=field->samples*field->tiles && j*field->spacing<=hit.z+m_brushRadius;++j)
                    for(int i=std::max(0,int((hit.x-m_brushRadius)/field->spacing)); i<=field->samples*field->tiles && i*field->spacing<=hit.x+m_brushRadius;++i) {
                        float x=i*field->spacing,z=j*field->spacing;
                        if(std::hypot(x-hit.x,z-hit.z)>m_brushRadius) continue;
                        SoilStamp::Edit edit{i,j};
                        auto group=field->changes.find(field->chunk(i,j));
                        if(group!=field->changes.end()) {
                            auto old=group->second.find(field->cell(i,j));
                            if(old!=group->second.end()) edit.before=old->second;
                        }
                        auto soil=field->soil(i,j);
                        if(m_soilBrush==1) {soil.state=field->WheatStubble; soil.displacement=0;}
                        if(m_soilBrush==2 || m_soilBrush==5) {
                            soil.direction=m_brushAngle*kDeg2Rad;
                            if(m_soilBrush==2) soil.state=field->Plowed;
                            if(soil.state==field->Plowed) soil.displacement=-field->depth*(.35f+.65f*std::cos((x*std::cos(soil.direction)-z*std::sin(soil.direction))*7.1f));
                        }
                        if(m_soilBrush==3) soil.water=m_brushWater;
                        if(m_soilBrush==4) soil.state=AgriculturalTerrain::State(m_soilState);
                        if(m_soilBrush!=6) edit.after=soil;
                        if(edit.before || edit.after) stamp->edits.push_back(edit);
                    }
                    if(!stamp->edits.empty()) {stamp->Redo(); c.undo.Push(std::move(stamp));}
                    break;
                }
            }
        }
    }

    // --- picking: click without dragging, not on the gizmo ---
    if (!m_soilBrush && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt && !m_drag.active && m_hoverAxis < 0) { m_clickPending = true; m_clickStart = mouse; }
    if (m_clickPending && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        m_clickPending = false;
        if (std::fabs(mouse.x - m_clickStart.x) < 4.0f && std::fabs(mouse.y - m_clickStart.y) < 4.0f && !m_drag.active) {
            GameObject* hit = Pick(c, mouse, vp, vpm, ScreenToRay(mouse, vp, inv));
            if (hit && !io.KeyShift) {
                for (auto* parent=hit->parent; parent; parent=parent->parent) {
                    if (parent->editorLocked) continue;
                    if (parent->prefabRoot || parent->name == "BMW2002_Restorable" || parent->name == "BMW 2002 Turbo") {
                        if (c.Active() != parent) hit=parent;
                        break;
                    }
                }
            }
            c.selectedAssetPath.clear();
            if (hit) { if (io.KeyCtrl) c.selection.Toggle(hit->id); else c.selection.Set(hit->id); } else if (!io.KeyCtrl) c.selection.Clear();
        }
    }

    // --- icons for cameras/lights ---
    if (m_gizmos) {
        std::function<void(GameObject*, const Mat4&)> icons = [&](GameObject* o, const Mat4& pw) {
            if (!o->active || o->editorHidden) return;
            Mat4 w = pw * o->GetTransform().LocalMatrix(); bool cam = o->Get<Camera>() != nullptr, lit = o->Get<Light>() != nullptr;
            if (cam || lit) {
                Vec2 s;
                if (WorldToScreen(vpm, {w.at(0, 3), w.at(1, 3), w.at(2, 3)}, vp, s)) {
                    bool sel = c.selection.Contains(o->id);
                    DrawIcon(dl, cam ? Icon::Camera : Icon::Light, ImVec2(pos.x + s.x, pos.y + s.y), 18.0f, sel ? IM_COL32(255, 170, 40, 255) : (cam ? IM_COL32(210, 210, 215, 255) : IM_COL32(245, 215, 100, 255)));
                }
            }
            for (auto* k : o->children) icons(k, w);
        };
        for (auto* r : c.scene->Roots()) icons(r, Mat4::Identity());
    }
    dl->PopClipRect();

    // --- request the render for this frame ---
    ViewRequest req; req.target = &target;
    req.view.view = view; req.view.proj = proj; req.view.cameraPos = CamPos(); req.view.wireframe = m_wireframe;
    req.view.msaa = c.nativeMsaa; req.view.shadows = c.nativeShadows; req.view.instancing=c.nativeInstancing; req.view.motionDebug=c.nativeMotionDebug; req.view.gBufferDebug=c.nativeGBufferDebug;
    BuildOverlayLines(c, req.lines);
    req.view.grid = BuildGrid(vp);
    c.viewRequests.push_back(std::move(req));
    ImGui::End();
}
} // namespace sz::editor
