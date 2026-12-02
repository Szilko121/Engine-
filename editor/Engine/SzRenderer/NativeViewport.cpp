#include "SzRenderer/SceneRenderer.h"
#include "Core/Application.hpp"
#include <glm/gtc/type_ptr.hpp>
#include <map>
#include <cstring>
#include <tuple>

namespace sz {
namespace {
const glm::mat4 MirrorX = glm::scale(glm::mat4(1), glm::vec3(-1,1,1));
MyEngine::DX12MeshData SimplifyVehicleMesh(const MyEngine::DX12MeshData& mesh, float spacing)
{
    using Cluster = std::tuple<int,int,int,int,int,int,int,int,uint32_t>;
    std::map<Cluster,uint32_t> clusters;
    MyEngine::DX12MeshData result;
    std::vector<uint32_t> remap;
    remap.reserve(mesh.vertices.size());
    const auto bin = [](float value, float step) { return static_cast<int>(std::floor(value/step+0.5f)); };
    for (const auto& v : mesh.vertices) {
        const Cluster key{bin(v.Position.x,spacing),bin(v.Position.y,spacing),bin(v.Position.z,spacing),
            bin(v.Normal.x,0.45f),bin(v.Normal.y,0.45f),bin(v.Normal.z,0.45f),
            bin(v.UV.x,0.045f),bin(v.UV.y,0.045f),v.Color};
        auto [it,inserted] = clusters.try_emplace(key,static_cast<uint32_t>(result.vertices.size()));
        if (inserted) result.vertices.push_back(v);
        remap.push_back(it->second);
    }
    for (size_t i=0;i<mesh.indices.size();i+=3) {
        const auto a=remap[mesh.indices[i]], b=remap[mesh.indices[i+1]], c=remap[mesh.indices[i+2]];
        if (a==b || b==c || a==c) continue;
        result.indices.insert(result.indices.end(),{a,b,c});
    }
    return result;
}
MyEngine::DX12MeshData FieldTile(const AgriculturalTerrain& field,int tx,int tz,int sampleCount,int step, const std::array<int,4>& edges, std::array<std::vector<uint32_t>,2>& ground) {
    MyEngine::DX12MeshData mesh;
    const int n=sampleCount/step;
    const float metres=sampleCount*field.spacing;
    mesh.vertices.reserve((n+1)*(n+1));
    unsigned seed=1;
    const auto reseed=[&](int gx,int gz,unsigned salt) {
        seed=unsigned(gx)*73856093u ^ unsigned(gz)*19349663u ^ salt;
        seed^=seed>>16; seed*=0x7feb352du; seed^=seed>>15; seed*=0x846ca68bu; seed^=seed>>16;
    };
    auto random=[&] { seed=1664525u*seed+1013904223u; return float(seed>>8)/16777216.f; };
    // Cache one halo of heights; normals no longer re-evaluate
    // the procedural profile five times per vertex.
    const int stride=n+3;
    std::vector<float> heights(stride*stride);
    const auto index=[&](int i,int j){return (j+1)*stride+i+1;};
    for(int j=-1;j<=n+1;++j) for(int i=-1;i<=n+1;++i)
        heights[index(i,j)]=field.height(tx*sampleCount+i*step,tz*sampleCount+j*step);
    const auto stitched=[&](int x,int z,int coarse,bool alongX){
        int v=alongX?x:z, a=(v/coarse)*coarse;
        float t=float(v-a)/coarse;
        return alongX?std::lerp(field.height(a,z),field.height(a+coarse,z),t)
                     :std::lerp(field.height(x,a),field.height(x,a+coarse),t);
    };
    for(int j=0;j<=n;++j) for(int i=0;i<=n;++i) {
        int x=tx*sampleCount+i*step,z=tz*sampleCount+j*step;
        float h=heights[index(i,j)];
        if(i==0 && edges[0]>step) h=stitched(x,z,edges[0],false);
        if(i==n && edges[1]>step) h=stitched(x,z,edges[1],false);
        if(j==0 && edges[2]>step) h=stitched(x,z,edges[2],true);
        if(j==n && edges[3]>step) h=stitched(x,z,edges[3],true);
        auto normal=glm::normalize(glm::vec3(heights[index(i+1,j)]-heights[index(i-1,j)],
            2*field.spacing*step,heights[index(i,j-1)]-heights[index(i,j+1)]));
        auto soil=field.soil(x,z);
        bool cut=soil.state!=AgriculturalTerrain::WheatStubble && soil.state!=AgriculturalTerrain::Harvested;
        float shade=(.975f+.025f*std::sin(x*.031f+z*.019f))*(1-.19f*(soil.water<0?field.moisture:soil.water));
        float turned=0.f;
        if(cut) turned=soil.state==field.Plowed
            ? std::clamp((1.f-soil.residue)*1.25f,0.f,1.f) : .62f;
        auto color=PackColor(shade,shade,shade,turned);
        mesh.vertices.push_back({{-x*field.spacing,h,z*field.spacing},normal,{x*field.spacing*.72f,z*field.spacing*.72f},color});
        if(i<n && j<n) {
            unsigned a=j*(n+1)+i,b=a+n+1;
            auto& indices=ground[0]; indices.insert(indices.end(),{a,a+1,b,a+1,b+1,b});
        }
    }
    // World-anchored jittered lattice: identical positions across patch splits,
    // and a subset survives each coarser LOD. Independent per-stalk RNG.
    const int stalkGrid=int(metres*8), stalkStride=step;
    if(step<16) for(int j=0;j<stalkGrid;j+=stalkStride) for(int i=0;i<stalkGrid;i+=stalkStride) {
        reseed(tx*stalkGrid+i,tz*stalkGrid+j,0x198a7u);
        if(random()>field.density) continue;
        float x=tx*metres+(i+.1f+.8f*random())*.125f;
        float z=tz*metres+(j+.1f+.8f*random())*.125f;
        const auto soil=field.soil(int(x/field.spacing),int(z/field.spacing));
        if(soil.state!=field.WheatStubble && (soil.residue<.32f || random()>soil.residue*.48f)) continue;
        float h=field.surface(x,z),top=h+field.minHeight+std::max(0.f,field.maxHeight-field.minHeight)*random(),lean=.065f*(random()-.5f);
        unsigned base=unsigned(mesh.vertices.size());
        float light=.68f+.27f*random();
        for(int ring=0;ring<2;++ring) for(int side=0;side<3;++side) {
            float angle=side*2.094395f,r=ring?.0016f:.0028f;
            mesh.vertices.push_back({{-x+std::cos(angle)*r+ring*lean,ring?top:h,z+std::sin(angle)*r},
                {std::cos(angle),.2f,std::sin(angle)},{0,0},PackColor(light,.73f*light,.37f*light)});
        }
        for(unsigned s=0;s<3;++s) {
            unsigned a=base+s,b=base+(s+1)%3;
            mesh.indices.insert(mesh.indices.end(),{a,a+3,b,b,a+3,b+3});
        }
    }
    // Low poly convex aggregates and buried straw share the ground's shadow pass.
    const int detailGrid=int(metres*4);
    if(step<8) for(int j=0;j<detailGrid;j+=step) for(int i=0;i<detailGrid;i+=step) {
        reseed(tx*detailGrid+i,tz*detailGrid+j,0x83d45u);
        float x=tx*metres+(i+.1f+.8f*random())*.25f;
        float z=tz*metres+(j+.1f+.8f*random())*.25f;
        bool plowed=field.soil(int(x/field.spacing),int(z/field.spacing)).state==field.Plowed;
        float chance=random(),h=field.surface(x,z);
        if(chance<field.strawAmount*(plowed?.28f:1.f)) {
            float angle=6.283f*random(),len=.06f+.17f*random();
            glm::vec3 start{-x,h+.012f,z},delta{len*std::cos(angle),.014f*random(),len*std::sin(angle)};
            glm::vec3 side{-.005f*std::sin(angle),.003f,.005f*std::cos(angle)};
            unsigned a=unsigned(mesh.vertices.size());
            for(auto v:{start-side,start+side,start+delta+side,start+delta-side})
                mesh.vertices.push_back({v,{0,1,0},{0,0},PackColor(.66f,.48f,.23f)});
            mesh.indices.insert(mesh.indices.end(),{a,a+1,a+2,a,a+2,a+3});
        } else if((plowed && random() < field.clodDensity) || chance>.98f) {
            float r=(plowed?.018f:.009f)+std::pow(random(),2.3f)*(plowed?.082f:.022f);
            const float peak=r*(.36f+.57f*random());
            float rotation=random()*6.28f,shade=.36f+.12f*random();
            auto color=plowed?PackColor(shade,.76f*shade,.57f*shade):PackColor(shade,shade*.92f,shade*.8f);
            constexpr unsigned sides=5;
            const unsigned base=static_cast<unsigned>(mesh.vertices.size());
            for(unsigned side=0;side<sides;++side) {
                const float angle=rotation+side*6.2831853f/sides;
                const glm::vec3 radial(std::cos(angle),0,std::sin(angle));
                const float extent=r*(.72f+.55f*random());
                const glm::vec3 center(-x,h,z);
                mesh.vertices.push_back({center+radial*extent-glm::vec3(0,.012f,0),
                    glm::normalize(radial+glm::vec3(0,.35f,0)),{0,0},color});
                mesh.vertices.push_back({center+radial*extent*(.45f+.22f*random())+glm::vec3(0,peak*(.63f+.22f*random()),0),
                    glm::normalize(radial*.42f+glm::vec3(0,1,0)),{0,0},color});
            }
            const unsigned crown=static_cast<unsigned>(mesh.vertices.size());
            mesh.vertices.push_back({{-x+r*.13f,h+peak,z},{0,1,0},{0,0},color});
            for(unsigned side=0;side<sides;++side) {
                const unsigned a=base+side*2, b=base+((side+1)%sides)*2;
                mesh.indices.insert(mesh.indices.end(),{a,a+1,b,b,a+1,b+1,a+1,crown,b+1});
            }
        }
    }
    return mesh;
}
glm::vec3 NativeVector(Vec3 v) { return {-v.x,v.y,v.z}; }
Vec3 EditorVector(glm::vec3 v) { return {-v.x,v.y,v.z}; }

Mat4 EditorMatrix(const glm::mat4& m) {
    Mat4 result{};
    std::copy_n(glm::value_ptr(m),16,result.m);
    return result;
}
}

void SceneRenderer::SpawnPlayer(const Scene& scene, Vec3 feet,const CharacterController* controller) {
    std::vector<MyEngine::FirstPersonCharacter::Bounds> boxes;
    scene.ForEach([&](GameObject& obj) {
        auto* mesh = obj.Get<MeshFilter>();
        if (!obj.ActiveInHierarchy() || !mesh || !mesh->enabled) return;
        static const auto bounds = [] {
            std::array<AABB, static_cast<size_t>(BuiltinMesh::Count)> result;
            for (size_t i=0; i<result.size(); ++i) result[i]=MakeBuiltinMesh(static_cast<BuiltinMesh>(i)).bounds;
            return result;
        }();
        AABB local = bounds[static_cast<size_t>(mesh->mesh)];
        if (auto* surface=obj.Get<NativeSurface>(); surface && surface->mesh==NativeMesh::BMW)
            local={{-0.98f,0,-2.2f},{0.98f,1.42f,2.2f}};
        auto b=TransformAABB(local,obj.GetTransform().WorldMatrix());
        b.min.y=std::min(b.min.y,b.max.y-0.01f);
        boxes.push_back({{b.min.x,b.min.y,b.min.z},{b.max.x,b.max.y,b.max.z}});
    });
    m_plowHeading.reset();
    m_player=std::make_shared<MyEngine::FirstPersonCharacter>();
    m_player->terrainHeight=[&scene](float x,float z) {
        float ground=-std::numeric_limits<float>::infinity();
        scene.ForEach([&](GameObject& object) {
            auto* field=object.Get<AgriculturalTerrain>();
            if(!field || !field->enabled || !object.ActiveInHierarchy()) return;
            auto p=object.GetTransform().WorldPosition();
            float u=x-p.x,v=z-p.z;
            if(u>=0 && v>=0 && u<=field->tiles*field->tileSize && v<=field->tiles*field->tileSize)
                ground=std::max(ground,p.y+field->surface(u,v));
        });
        return ground;
    };
    ConfigurePlayer(controller);
    m_player->Reset({feet.x,feet.y,feet.z},std::move(boxes));
}
void SceneRenderer::ConfigurePlayer(const CharacterController* controller) {
    if(controller && m_player) {
        m_player->settings.walk=controller->walk;
        m_player->settings.sprint=controller->sprint;
        m_player->settings.groundAccel=controller->groundAccel;
        m_player->settings.airAccel=controller->airAccel;
        m_player->settings.gravity=controller->gravity;
        m_player->settings.jumpSpeed=controller->jumpSpeed;
        m_player->settings.eye=controller->eye;
        m_player->settings.height=controller->height;
        m_player->settings.radius=controller->radius;
        m_player->settings.look=controller->look;
    }
}
Vec3 SceneRenderer::MovePlayer(Vec3 direction,bool sprint,bool jump,float dt) {
    m_player->Update({direction.x,0,direction.z},sprint,jump,dt);
    auto eye=m_player->GetEyePosition();
    return {eye.x,eye.y,eye.z};
}

void SceneRenderer::WorkPlow(const Scene& scene,const AgriculturalPlowComponent& plow,Vec3 previous) {
    if(!plow.enabled || !plow.lowered) { m_plowHeading.reset(); return; }
    auto feet=m_player->Feet();
    float dx=feet.x-previous.x,dz=feet.z-previous.z,len=std::hypot(dx,dz);
    if(len<.0001f) return;
    float heading=std::atan2(dz,dx);
    float previousHeading=m_plowHeading.value_or(heading);
    m_plowHeading.reset();
    scene.ForEach([&](GameObject& object) {
        auto* field=object.Get<AgriculturalTerrain>();
        if(!field || !field->enabled || !object.ActiveInHierarchy()) return;
        auto origin=object.GetTransform().WorldPosition();
        float x=feet.x-origin.x,z=feet.z-origin.z;
        const float extent=field->tiles*field->tileSize;
        if(x<0 || z<0 || x>extent || z>extent || feet.y-origin.y>field->surface(x,z)+.12f) return;
        for(float side:{-1.25f,1.25f}) {
            float ox=-dz/len*side,oz=dx/len*side;
            field->roll(x-dx+ox,z-dz+oz,x+ox,z+oz,1.f,std::clamp(len*3.f,.15f,1.f));
        }
        field->turnPlow(x-dx,z-dz,x,z,previousHeading,heading,plow.width,plow.depth);
        m_plowHeading=heading;
    });
}

void SceneRenderer::PrepareNativeBMW()
{
    if (!m_native) m_native=std::make_unique<MyEngine::Application>(m_dev.Get());
    if (!m_paintSlots.empty()) return;
    m_native->OpenBMWDaylight();
    for (const auto& entity : m_native->EditorScene().GetEntities())
        if (entity.Geometry == MyEngine::Entity::Mesh::BMW2002) m_paintSlots=entity.MaterialSlots;
}

const std::vector<SceneRenderer::BMWSlot>& SceneRenderer::BMWSlots()
{
    if (!m_bmwSlots.empty()) return m_bmwSlots;
    PrepareNativeBMW();
    const auto sourceSlots = m_native->EditorBMWSlots({});
    const auto slots = m_native->EditorBMWSlots(m_paintSlots);
    for (size_t i=0; i<slots.size(); ++i) {
        const auto& slot=slots[i];
        const auto relative = fs::path("Assets/Materials") / slot.relativeFile;
        const auto index = m_native->ResolveEditorMaterial(m_projectRoot / relative);
        const bool bodyPaint = i<sourceSlots.size() && sourceSlots[i].name.starts_with("body_paint_");
        m_bmwSlots.push_back({slot.parts,slot.name,PathToUtf8(relative),index,bodyPaint});
    }
    for (int part=0; part<8; ++part) {
        auto& edges = m_bmwPreview[part];
        edges.clear();
        for (const auto& v : m_native->BMWPreviewEdges(part)) edges.push_back({v.x,v.y,v.z});
    }
    return m_bmwSlots;
}

std::vector<SceneRenderer::BMWSlot> SceneRenderer::BMWSlotsFor(const std::string& sceneName, const std::string& paintOverride)
{
    return ApplyBMWPaintOverride(BMWSlots(),sceneName,paintOverride);
}

std::vector<SceneRenderer::BMWSlot> SceneRenderer::ApplyBMWPaintOverride(std::vector<BMWSlot> slots, const std::string& sceneName, const std::string& paintOverride)
{
    const bool showcase = sceneName=="BMW 2002 - Palm Showcase" || sceneName=="Cinematic Car Test";
    const std::string paint = !paintOverride.empty() ? paintOverride : showcase ?
        "Assets/Materials/BMW Palm Showcase/Ivory BMW Paint.mat" : "";
    for (auto& slot : slots) {
        if (slot.bodyPaint && !paint.empty() && paint != slot.path) {
            slot.path=paint;
            slot.name=PathToUtf8(PathFromUtf8(paint).stem());
            slot.material=-1; // resolve this asset, not the daylight override
        }
    }
    return slots;
}

void SceneRenderer::ReloadBMWMaterial(const std::string& path)
{
    m_projectMaterials.erase(path);
    for (auto& slot : m_bmwSlots) if (slot.path == path)
        slot.material = m_native->ResolveEditorMaterial(m_projectRoot / PathFromUtf8(path));
}

void SceneRenderer::PopulateBMW(Scene& scene)
{
    PrepareNativeBMW();
    m_native->OpenBMWDaylight();
    scene.Clear();
    scene.name="BMW Daylight";
    for (const auto& source : m_native->EditorScene().GetEntities()) {
        if (source.Geometry==MyEngine::Entity::Mesh::BMW2002) {
            auto* car=scene.Create(source.Name);
            car->active=source.Visible;
            car->GetTransform().SetWorldMatrix(EditorMatrix(MirrorX*source.ModelMatrix()*MirrorX));
            constexpr const char* sectionNames[]={"BMW_2002_Body","BMW_2002_Glass","BMW_2002_Lights","BMW_2002_Interior"};
            for (int part=0;part<4;++part) {
                auto* section=scene.Create(sectionNames[part],car);
                scene.AddComponent(section,"MeshFilter");
                auto* mesh=static_cast<MeshRenderer*>(scene.AddComponent(section,"MeshRenderer"));
                mesh->baseColor={source.Color.r,source.Color.g,source.Color.b,1};
                auto* surface=static_cast<NativeSurface*>(scene.AddComponent(section,"NativeSurface"));
                surface->mesh=NativeMesh::BMW;
                surface->carPart=part+1;
                surface->roughness=source.Roughness;
                surface->metallic=source.Metallic;
            }
            auto* wheels=scene.Create("Kerekek",car);
            constexpr const char* wheelNames[]={"FL","FR","RL","RR"};
            for (int wheel=0;wheel<4;++wheel) {
                auto* section=scene.Create(wheelNames[wheel],wheels);
                scene.AddComponent(section,"MeshFilter");
                auto* mesh=static_cast<MeshRenderer*>(scene.AddComponent(section,"MeshRenderer"));
                mesh->baseColor={source.Color.r,source.Color.g,source.Color.b,1};
                auto* surface=static_cast<NativeSurface*>(scene.AddComponent(section,"NativeSurface"));
                surface->mesh=NativeMesh::BMW;
                surface->carPart=wheel+5;
                surface->roughness=source.Roughness;
                surface->metallic=source.Metallic;
            }
            continue;
        }
        auto* object=scene.Create(source.Name);
        object->active=source.Visible;
        if (source.IsLight) {
            auto* light=static_cast<Light*>(scene.AddComponent(object,"Light"));
            light->sourceAngleDegrees=source.SourceAngleDegrees;
            light->intensity=source.LightIntensity;
            light->color={source.Color.r,source.Color.g,source.Color.b,1};
            auto& transform=object->GetTransform();
            transform.localPosition=EditorVector(source.Transform.Position);
            transform.localEuler={-source.Transform.Rotation.x,180-source.Transform.Rotation.y,0};
            continue;
        }
        object->GetTransform().SetWorldMatrix(EditorMatrix(MirrorX*source.ModelMatrix()*MirrorX));
        scene.AddComponent(object,"MeshFilter");
        auto* mesh=static_cast<MeshRenderer*>(scene.AddComponent(object,"MeshRenderer"));
        mesh->baseColor={source.Color.r,source.Color.g,source.Color.b,1};
        auto* properties=static_cast<NativeSurface*>(scene.AddComponent(object,"NativeSurface"));
        properties->mesh=source.Geometry==MyEngine::Entity::Mesh::BMW2002 ? NativeMesh::BMW : NativeMesh::Standard;
        properties->asphalt=source.Asphalt;
        properties->roughness=source.Roughness;
        properties->metallic=source.Metallic;
        properties->wetness=source.Wetness;
        properties->textureScale=source.TextureScale;
    }
}

void SceneRenderer::PopulateGTADemo(Scene& scene)
{
    PopulateBMW(scene);
    m_native->OpenGTADemo();
    scene.name = "GTA VI - Leonida Demo";
    // Napfény frissítése a Scene-ben is (meleg aranyóra)
    scene.ForEach([&](GameObject& object) {
        if (auto* light = object.Get<Light>(); light && light->type == LightType::Directional) {
            light->intensity = 5.2f;
            light->sourceAngleDegrees = 1.6f;
            light->color = {1.0f, 0.84f, 0.65f, 1.0f};
            object.GetTransform().localEuler = {6.0f, 180.0f + 38.0f, 0.0f};
        }
    });
    // Utcai lámpák és Miami neon pontfények hozzáadása az Editor Scene-be
    struct DemoLight { const char* name; Vec3 pos; float r, g, b, a; float intensity; float range; };
    const DemoLight lights[] = {
        { "Street Lamp Warm 1", {  12.0f, 5.2f,  10.0f }, 1.00f, 0.74f, 0.38f, 1.0f, 15.0f, 28.0f },
        { "Street Lamp Warm 2", { -12.0f, 5.2f, -10.0f }, 1.00f, 0.74f, 0.38f, 1.0f, 15.0f, 28.0f },
        { "Miami Neon Pink 1",  {  18.0f, 4.0f, -14.0f }, 1.00f, 0.22f, 0.65f, 1.0f, 11.0f, 22.0f },
        { "Miami Neon Cyan 1",  { -18.0f, 4.0f,  14.0f }, 0.14f, 0.88f, 1.00f, 1.0f, 11.0f, 22.0f },
        { "Miami Neon Pink 2",  { -28.0f, 4.5f, -14.0f }, 1.00f, 0.28f, 0.72f, 1.0f, 10.0f, 20.0f },
        { "Miami Neon Cyan 2",  {  28.0f, 4.5f,  14.0f }, 0.18f, 0.92f, 0.96f, 1.0f, 10.0f, 20.0f },
    };
    for (const auto& l : lights) {
        auto* go = scene.Create(l.name);
        go->GetTransform().localPosition = l.pos;
        auto* pt = static_cast<Light*>(scene.AddComponent(go, "Light"));
        pt->type = LightType::Point;
        pt->color = {l.r, l.g, l.b, l.a};
        pt->intensity = l.intensity;
        pt->range = l.range;
    }
}

void SceneRenderer::PopulateBMWPalmShowcase(Scene& scene)
{
    PopulateBMW(scene);
    scene.name = "BMW 2002 - Palm Showcase";
    const std::string asphaltPath = "Assets/Materials/BMW Palm Showcase/Asphalt.mat";
    const std::string concretePath = "Assets/Materials/BMW Palm Showcase/Concrete.mat";
    const std::string barkPath = "Assets/Materials/BMW Palm Showcase/Palm Bark.mat";
    const std::string leafPath = "Assets/Materials/BMW Palm Showcase/Palm Leaves.mat";

    scene.ForEach([&](GameObject& object) {
        if (auto* light=object.Get<Light>(); light && light->enabled && light->type==LightType::Directional) {
            light->color={1.0f,1.0f,1.0f,1.0f};
            light->physicalUnits=true; light->kelvin=6000.0f;
            light->intensity=105000.0f;
            light->sourceAngleDegrees=0.5357f;
            // Warm late-afternoon light arriving from camera left.
            object.GetTransform().localEuler={18.0f,95.0f,0.0f};
            return;
        }
        auto* surface=object.Get<NativeSurface>();
        auto* renderer=object.Get<MeshRenderer>();
        if (!surface || !renderer) return;
        if (surface->mesh==NativeMesh::BMW && surface->carPart==1) {
            renderer->materialAsset="Assets/Materials/BMW Palm Showcase/Ivory BMW Paint.mat";
        } else if (object.name == "Parking lot") {
            object.GetTransform().localScale={78.0f,0.1f,44.0f};
            object.GetTransform().localPosition={0.0f,-0.05f,-8.0f};
            renderer->baseColor={1.0f,1.0f,1.0f,1.0f};
            renderer->materialAsset=asphaltPath;
            surface->asphalt=true; surface->wetness=0.85f; surface->roughness=0.65f; surface->textureScale=1.0f;
        } else if (object.name == "Concrete perimeter" || object.name == "Concrete cap") {
            auto pos=object.GetTransform().localPosition;
            pos.z=13.8f;
            object.GetTransform().localPosition=pos;
            auto scale=object.GetTransform().localScale;
            scale.x=72.0f;
            object.GetTransform().localScale=scale;
            renderer->baseColor={0.62f,0.59f,0.52f,1.0f};
            renderer->materialAsset=concretePath;
            surface->roughness=0.86f;
        } else if (object.name.starts_with("Parking light")) {
            object.active=false;
        } else if (object.name.starts_with("Parking stripe")) {
            renderer->baseColor={0.78f,0.75f,0.66f,1.0f};
            surface->roughness=0.82f;
        }
    });

    const auto addMesh=[&](const std::string& name, BuiltinMesh type, Vec3 position, Vec3 scale,
                           Vec4 color, const std::string& material, float roughness, float metallic=0.0f) {
        auto* object=scene.Create(name);
        object->GetTransform().localPosition=position;
        object->GetTransform().localScale=scale;
        auto* filter=static_cast<MeshFilter*>(scene.AddComponent(object,"MeshFilter"));
        filter->mesh=type;
        auto* renderer=static_cast<MeshRenderer*>(scene.AddComponent(object,"MeshRenderer"));
        renderer->baseColor=color;
        renderer->materialAsset=material;
        auto* surface=static_cast<NativeSurface*>(scene.AddComponent(object,"NativeSurface"));
        surface->roughness=roughness; surface->metallic=metallic;
        return object;
    };

    // A single curved, tapered trunk and one detailed frond mesh per palm keeps
    // the silhouette rich while avoiding hundreds of leaf draw calls.
    struct Palm { Vec3 position; float height, spread, yaw; };
    const Palm palms[] = {
        {{-19.0f,0.0f,10.0f},10.4f,5.1f,-8.0f},
        {{-10.5f,0.0f,18.0f},9.4f,4.5f,5.0f},
        {{ -3.0f,0.0f,8.5f},8.9f,4.3f,-3.0f},
        {{  6.5f,0.0f,15.5f},9.8f,4.6f,14.0f},
        {{ 18.0f,0.0f,14.0f},9.6f,4.6f,11.0f},
        {{ 26.5f,0.0f,11.0f},8.4f,4.0f,-22.0f},
        {{ 30.0f,0.0f,20.0f},8.7f,4.1f,-14.0f},
        {{-27.5f,0.0f,16.5f},9.2f,4.4f,19.0f},
    };
    for (size_t i=0;i<std::size(palms);++i) {
        auto palm=palms[i];
        palm.position.z=std::min(palm.position.z,12.9f);
        if(i==3)palm.height=7.6f;
        addMesh("Palm Trunk "+std::to_string(i+1),BuiltinMesh::PalmTrunk,
            palm.position,{1.0f,palm.height,1.0f},{0.88f,0.82f,0.72f,1.0f},barkPath,0.91f);
        auto* crown=addMesh("Palm Fronds "+std::to_string(i+1),BuiltinMesh::PalmCrown,
            palm.position+Vec3{0,palm.height*0.99f,0},{palm.spread,i==3?2.4f:2.7f,palm.spread},
            {1.0f,1.0f,1.0f,1.0f},leafPath,0.78f);
        crown->GetTransform().localEuler.y=palm.yaw;
    }

    // Individual curved leaves form a continuous coastal hedge.
    for (int i=0;i<9;++i) {
        const float x=-32.0f+i*8.0f;
        addMesh("Coastal Hedge "+std::to_string(i+1),BuiltinMesh::Hedge,
            {x,0.06f,13.0f},{1.02f,0.90f,1.15f},{1.0f,1.0f,1.0f,1.0f},leafPath,0.91f);
    }

    // Warm vintage parking lamps along the coastal promenade.
    const Vec3 lamps[] = {{-3.2f, 0.0f, 7.2f}, {15.5f, 0.0f, 11.5f}};
    for (size_t i=0; i<std::size(lamps); ++i) {
        const Vec3 lamp = lamps[i];
        const std::string suffix = i == 0 ? "" : " " + std::to_string(i + 1);
        addMesh("Old Parking Lamp Post" + suffix, BuiltinMesh::Cylinder, lamp+Vec3{0,i==0?2.8f:3.55f,0},
            {0.09f,i==0?2.8f:3.55f,0.09f},{0.22f,0.23f,0.22f,1.0f},concretePath,0.74f,0.28f);
        addMesh("Old Parking Lamp Head" + suffix, BuiltinMesh::Cube, lamp+Vec3{0,i==0?5.65f:7.12f,0},
            {0.66f,0.20f,0.52f},{0.94f,0.79f,0.56f,1.0f},
            "Assets/Materials/BMW Palm Showcase/Lamp Glow.mat",0.32f);
        auto* lampLight=scene.Create("Warm Parking Lamp" + suffix);
        lampLight->GetTransform().localPosition=lamp+Vec3{0,i==0?5.55f:7.0f,0};
        auto* point=static_cast<Light*>(scene.AddComponent(lampLight,"Light"));
        point->type=LightType::Point; point->color={1.0f,0.77f,0.53f,1.0f};
        point->physicalUnits=true; point->kelvin=3000.0f; point->color={1,1,1,1};
        point->intensity=1800.0f; point->range=12.0f; point->enabled=true; // warm visible lamp in after-rain preset
    }

    // Coastal promenade bollards and parking wheel stops for foreground scale.
    for (int i=0;i<7;++i) {
        const float x=-24.0f+i*8.0f;
        addMesh("Promenade Bollard "+std::to_string(i+1),BuiltinMesh::Cylinder,
            {x,0.42f,13.2f},{0.11f,0.42f,0.11f},{0.52f,0.50f,0.45f,1.0f},concretePath,0.82f);
    }
    for (int i=0;i<5;++i) {
        const float x=-16.0f+i*8.0f;
        addMesh("Concrete Wheel Stop "+std::to_string(i+1),BuiltinMesh::Cube,
            {x,0.12f,4.4f},{2.15f,0.23f,0.36f},{0.58f,0.54f,0.46f,1.0f},concretePath,0.91f);
    }

    // Foreground parking bay markings (OceanRenderer provides the Gerstner-wave coastal water).
    addMesh("Foreground Parking Line",BuiltinMesh::Cube,
        {-4.6f,0.012f,-1.2f},{0.14f,0.018f,11.0f},{0.76f,0.73f,0.66f,1.0f},"",0.84f);
    addMesh("Foreground Parking Line Right",BuiltinMesh::Cube,
        {4.6f,0.012f,-1.2f},{0.14f,0.018f,11.0f},{0.76f,0.73f,0.66f,1.0f},"",0.84f);

    const struct Skyline { float x, z, width, height; bool lit; } buildings[] = {
        {50.0f,43.0f,1.35f,5.6f,false}, {52.5f,45.5f,1.05f,7.8f,true},  {55.0f,42.5f,1.15f,4.6f,false},
        {57.5f,46.0f,0.95f,9.2f,true},  {60.0f,43.5f,1.40f,6.2f,false}, {62.4f,47.0f,1.10f,7.1f,true},
        {64.8f,43.0f,1.20f,5.0f,false}, {67.2f,45.0f,0.88f,9.6f,true},  {69.5f,42.8f,1.35f,5.8f,false},
        {72.0f,46.5f,1.05f,7.9f,true},  {74.5f,43.5f,1.25f,4.8f,false}, {77.0f,45.5f,0.95f,6.7f,true},
    };
    for (size_t i=0;i<std::size(buildings);++i) {
        const auto& b=buildings[i];
        addMesh("Coastal Skyline "+std::to_string(i+1),BuiltinMesh::Cube,
            {b.x,b.height*0.5f-0.25f,b.z},{b.width,b.height,b.width},
            {0.31f,0.36f,0.40f,1.0f},concretePath,0.92f)->active=false;
        if (b.lit) {
            addMesh("Skyline Beacon "+std::to_string(i+1),BuiltinMesh::Cube,
                {b.x,b.height-0.12f,b.z},{b.width*0.55f,0.16f,b.width*0.55f},
                {0.98f,0.82f,0.56f,1.0f},"Assets/Materials/BMW Palm Showcase/Lamp Glow.mat",0.35f)->active=false;
        }
    }
    auto* showcaseCamera=scene.Create("Showcase Camera");
    showcaseCamera->GetTransform().localPosition={-3.22374f,1.24872f,-5.96543f};
    showcaseCamera->GetTransform().localEuler={-2.0f,34.0f,0.0f};
    auto* camera=static_cast<Camera*>(scene.AddComponent(showcaseCamera,"Camera"));
    camera->fov=42.0f; camera->nearClip=.05f; camera->farClip=3000.0f;
    camera->physicalExposure=true; camera->iso=100; camera->aperture=8;
    camera->shutterSeconds=.008f; camera->exposureCompensation=.55f;
    camera->whiteBalanceKelvin=6500; camera->environmentIntensity=1.15f;
    camera->ddgiEnabled=true; camera->ddgiRays=128; camera->ddgiSpacing=2.0f;
    camera->ddgiIntensity=1; camera->ddgiHysteresis=.96f;
    camera->ddgiRelocation=true; camera->ddgiClassification=true;
}

const MyEngine::DX12Mesh* SceneRenderer::NativePrimitive(BuiltinMesh mesh)
{
    auto& cached=m_nativePrimitives[static_cast<size_t>(mesh)];
    if (cached) return cached.get();
    auto data=MakeBuiltinMesh(mesh);
    std::vector<MyEngine::DX12Vertex> vertices;
    vertices.reserve(data.vertices.size());
    for (const auto& v : data.vertices)
        vertices.push_back({{-v.px,v.py,v.pz},{-v.nx,v.ny,v.nz},{v.u,v.v}});
    for (size_t i=0;i<data.indices.size();i+=3) std::swap(data.indices[i+1],data.indices[i+2]);
    auto created=std::make_unique<MyEngine::DX12Mesh>();
    if (!created->Create(m_dev.Get(),nullptr,vertices,data.indices))
        throw std::runtime_error("Could not create the native viewport primitive");
    cached=std::move(created);
    return cached.get();
}

const std::vector<Vec3>& SceneRenderer::MeshPreview(const MeshFilter& mesh) const
{
    if (!mesh.meshAsset.empty()) {
        const auto path = (m_projectRoot/PathFromUtf8(mesh.meshAsset)).lexically_normal().wstring();
        if (auto it = m_externalPreviews.find(path); it != m_externalPreviews.end()) return it->second;
    }
    static const auto primitives = [] {
        std::array<std::vector<Vec3>,static_cast<size_t>(BuiltinMesh::Count)> result;
        for (size_t i=0;i<result.size();++i) {
            const auto data = MakeBuiltinMesh(static_cast<BuiltinMesh>(i));
            for (const auto index : data.indices) {
                const auto& v = data.vertices[index];
                result[i].push_back({v.px,v.py,v.pz});
            }
        }
        return result;
    }();
    return primitives.at(static_cast<size_t>(mesh.mesh));
}

bool SceneRenderer::PickExternalMesh(const MeshFilter& mesh, const Ray& localRay, float& distance) const
{
    const auto path = (m_projectRoot/PathFromUtf8(mesh.meshAsset)).lexically_normal().wstring();
    const auto found = m_pickMeshes.find(path);
    if (found == m_pickMeshes.end()) return false;
    const auto& geometry = found->second;
    float hit;
    if (!RayAABB(localRay,geometry.bounds,hit) || hit >= distance) return false;
    bool foundHit = false;
    for (size_t i=0; i<geometry.triangles.size(); i+=3) {
        const auto& points = geometry.triangles;
        if (RayTriangle(localRay,points[i],points[i+1],points[i+2],hit) && hit < distance) {
            distance = hit;
            foundHit = true;
        }
    }
    return foundHit;
}

ViewTarget& SceneRenderer::RenderMaterialSphere(const MyEngine::MaterialAsset& material,float yaw,float pitch)
{
    if (!m_materialSphereNative) {
        m_materialSphereNative=std::make_unique<MyEngine::Application>(m_dev.Get());
        m_materialSphereNative->SetEditorSampleCount(4);
        // A 256px material preview is already multisampled and has no stable motion history.
        m_materialSphereNative->SetTAAEnabled(false);
    }
    auto& preview=*m_materialSphereNative;
    preview.SetMaterialPreviewLighting();
    auto& scene=preview.EditorScene();
    scene.GetEntities().clear();
    auto& sphere=scene.CreateEntity("Material preview");
    sphere.Geometry=MyEngine::Entity::Mesh::Sphere;
    sphere.Material=preview.TemporaryEditorMaterial(material);
    sphere.Transform.Scale=glm::vec3(2.0f);
    // DrawScene interprets the directional transform as a ray travelling
    // towards the surface; a negative pitch is a light above the sphere.
    auto& light=scene.CreateEntity("Studio key");
    light.IsLight=true;
    light.LightIntensity=3.5f;
    light.Transform.Rotation={-45,140,0};
    light.SourceAngleDegrees=5.0f;
    const auto addStudioFill=[&](const char* name,glm::vec3 position,float intensity) {
        auto& fill=scene.CreateEntity(name);
        fill.IsLight=true;
        fill.Geometry=MyEngine::Entity::Mesh::PointLight;
        fill.Transform.Position=position;
        fill.LightIntensity=intensity;
        fill.LightRange=12.0f;
    };
    addStudioFill("Studio fill",{-3,2,3},12.0f);
    addStudioFill("Studio rim",{3,2,-3},18.0f);
    const float radius=3.4f;
    const Vec3 position={radius*std::sin(yaw)*std::cos(pitch),radius*std::sin(pitch),-radius*std::cos(yaw)*std::cos(pitch)};
    const auto view=LookAtLH(position,{0,0,0},{0,1,0});
    const auto projection=PerspectiveLH(45*kDeg2Rad,1,.05f,100);
    const auto vp=glm::make_mat4(projection.m)*glm::make_mat4(view.m)*MirrorX;
    const auto forward=NativeVector(Normalize(-position));
    auto& target=AcquireTarget(3,256,256);
    target.color->Transition(m_dev.Cmd(),D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float clearPreview[4]={0,0,0,1};
    m_dev.Cmd()->ClearRenderTargetView(target.color->rtv.cpu,clearPreview,0,nullptr);
    preview.RenderEditorView(m_dev.Cmd(),m_dev.FrameIndex(),256,256,target.color->rtv.cpu,
        vp,NativeVector(position),forward,45,false,glm::vec4(0),3);
    target.color->Transition(m_dev.Cmd(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    target.rendered=true;
    return target;
}
void SceneRenderer::ResetTemporalHistory(){if(m_native)m_native->ResetTemporalHistory();}
std::string SceneRenderer::DDGIStatus() const { return m_native ? m_native->DDGIStatus() : "Waiting for native renderer"; }
void SceneRenderer::ResetDDGI() { if(m_native)m_native->ResetDDGI(); }

void SceneRenderer::RenderNative(const Scene& scene, const RenderView& view, ViewTarget& target)
{
    if (!m_native) m_native=std::make_unique<MyEngine::Application>(m_dev.Get());
    bool usesBMW=false;
    scene.ForEach([&](GameObject& object) {
        if (auto* p=object.Get<NativeSurface>(); p && p->enabled && p->mesh==NativeMesh::BMW)
            usesBMW=true;
    });
    if (usesBMW) BMWSlots();
    // Resolve materials by the actual scene/object slot path. The same paths
    // are exposed by BMWSlotsFor to the Inspector.
    const auto resolveBMWSlot = [&](const BMWSlot& slot, int fallback) {
        if (m_hasMaterialPreview && m_previewMaterial && slot.path == m_previewMaterialPath)
            return m_native->TemporaryEditorMaterial(*m_previewMaterial);
        if (slot.material >= 0) return slot.material;
        if (m_projectRoot.empty()) return fallback;
        const auto relative = PathFromUtf8(slot.path).lexically_normal();
        if (relative.has_root_path() || relative.begin()==relative.end() || *relative.begin()!="Assets")
            return fallback;
        auto& cached = m_projectMaterials[slot.path];
        const auto time = std::chrono::steady_clock::now();
        if (time >= cached.nextCheck) {
            cached.nextCheck = time + std::chrono::seconds(1);
            std::error_code error;
            const auto file = m_projectRoot/relative;
            const auto stamp=fs::last_write_time(file,error);
            if (error) cached.index=-1;
            else if (cached.index<0 || stamp!=cached.stamp) {
                cached.index=m_native->ResolveEditorMaterial(file);
                cached.stamp=stamp;
            }
        }
        return cached.index>=0 ? cached.index : fallback;
    };
    m_native->SetEditorEnvironment(usesBMW || scene.name=="PBR Material Laboratory" || scene.name=="Physical Lighting Test",
        scene.name=="BMW 2002 - Sunset Reference");
    m_native->SetGraphicsDemo(scene.name=="GraphicsFeaturesDemo" || scene.name=="GTA VI - Leonida Demo");
    m_native->SetPalmShowcaseMode((scene.name=="BMW 2002 - Palm Showcase" || scene.name=="Cinematic Car Test"));
    if(scene.name=="BMW 2002 - Palm Showcase")m_native->SetHeadlightsEnabled(true);
    auto& native=m_native->EditorScene();
    native.GetEntities().clear();
    const auto now = std::chrono::steady_clock::now();
    auto meshLoadDeadline = std::chrono::steady_clock::time_point::max();
    const auto submit = [&](GameObject& object, const Mat4& world) {
        if(auto* field=object.Get<AgriculturalTerrain>(); field && field->enabled) {
            auto origin=world.Column(3);
            const auto materialRoot=m_projectRoot/"Assets/Materials/Agriculture";
            const auto resolve=[&](const char* name) {
                auto [entry,inserted]=m_projectMaterials.try_emplace(name);
                if(inserted) entry->second.index=m_native->ResolveEditorMaterial(materialRoot/name);
                return entry->second.index;
            };
            const int materials[]={resolve(field->highResolutionTextures?"Reference Field High.mat":"Reference Field.mat"),-1,-1};
            std::vector<std::shared_ptr<MyEngine::DX12Mesh>> submitted;
            const auto tileStep=[&](int x,int z){
                float dist=std::hypot(origin.x+(x+.5f)*field->tileSize-view.cameraPos.x,origin.z+(z+.5f)*field->tileSize-view.cameraPos.z);
                return dist<22?1:dist<40?2:dist<78?4:dist<135?8:dist<200?16:32;
            };
            for(int z=0;z<field->tiles;++z) for(int x=0;x<field->tiles;++x) {
                int step=tileStep(x,z);
                int tile=z*field->tiles+x;
                const int split=step<=2?field->patchesPerTile:1;
                if(split==1) {
                    if(field->cache[tile].step==0) {
                        for(int pz=0;pz<field->patchesPerTile;++pz)
                            for(int px=0;px<field->patchesPerTile;++px)
                                field->patchCache.erase((z*field->patchesPerTile+pz)*field->patches+x*field->patchesPerTile+px);
                    }
                } else field->cache[tile]={};
                for(int pz=0;pz<split;++pz) for(int px=0;px<split;++px) {
                const int patch=(z*split+pz)*field->patches+x*split+px;
                auto& cache=split==1?field->cache[tile]:field->patchCache[patch];
                const auto revision=split==1?field->revisions[tile]:field->patchRevisions[patch];
                const std::array<int,4> edges={
                    px==0 && x>0?tileStep(x-1,z):step,
                    px==split-1 && x+1<field->tiles?tileStep(x+1,z):step,
                    pz==0 && z>0?tileStep(x,z-1):step,
                    pz==split-1 && z+1<field->tiles?tileStep(x,z+1):step};
                if((!cache.meshes[0] && !cache.meshes[1]) || cache.step!=step || cache.edges!=edges || cache.revision!=revision ||
                    cache.minHeight!=field->minHeight || cache.maxHeight!=field->maxHeight ||
                    cache.strawAmount!=field->strawAmount || cache.clodDensity!=field->clodDensity || cache.depth!=field->depth || cache.density!=field->density || cache.moisture!=field->moisture || cache.referencePass!=field->referencePass) {
                    std::array<std::vector<uint32_t>,2> ground;
                    auto data=FieldTile(*field,x*split+px,z*split+pz,field->samples/split,step,edges,ground);
                    const size_t groundVertices=static_cast<size_t>(field->samples/(split*step)+1)*(field->samples/(split*step)+1);
                    std::vector<MyEngine::DX12Vertex> groundData(data.vertices.begin(),data.vertices.begin()+groundVertices);
                    data.vertices.erase(data.vertices.begin(),data.vertices.begin()+groundVertices);
                    for(auto& index:data.indices) index-=static_cast<uint32_t>(groundVertices);
                    std::array<std::shared_ptr<MyEngine::DX12Mesh>,3> meshes;
                    for(int part=0;part<3;++part) {
                        const auto& indices=part<2?ground[part]:data.indices;
                        if(indices.empty()) continue;
                        auto mesh=std::make_shared<MyEngine::DX12Mesh>();
                        if(!mesh->Create(m_dev.Get(),nullptr,part<2?groundData:data.vertices,indices))
                            throw std::runtime_error("Agricultural terrain upload failed");
                        meshes[part]=std::move(mesh);
                    }
                    cache={std::move(meshes),revision,step,field->moisture,field->density,field->depth,field->minHeight,field->maxHeight,field->strawAmount,field->clodDensity,field->referencePass,edges};
                }
                for(int part=0;part<3;++part) {
                    const auto& mesh=cache.meshes[part];
                    if(!mesh) continue;
                    auto& entity=native.CreateEntity(object.name);
                    entity.RenderId=0; // generated geometry lacks stable submesh identity
                    entity.EditorWorld=MirrorX*glm::make_mat4(world.m)*MirrorX;
                    entity.VertexAlbedo=true;
                    entity.EditorMesh=mesh.get();
                    entity.Material=materials[part];
                    entity.Roughness=.93f-.48f*field->moisture;
                    submitted.push_back(mesh);
                }
            }
            }
            m_dev.DeferRelease([keep=std::move(submitted)]{});
            return;
        }
        const auto* light=object.Get<Light>();
        const auto* filter=object.Get<MeshFilter>();
        const auto* renderer=object.Get<MeshRenderer>();
        const auto* surface=object.Get<NativeSurface>();
        const bool isLight=light && light->enabled;
        if (!isLight && !(filter && filter->enabled && renderer && renderer->enabled)) return;

        auto& entity=native.CreateEntity(object.name);
        entity.RenderId=object.id;
        entity.Transform.Position=NativeVector(world.Column(3));
        if (isLight) {
            const auto direction=glm::normalize(NativeVector(world.Column(2)));
            entity.IsLight=true;
            entity.Geometry=light->type==LightType::Directional ? MyEngine::Entity::Mesh::Cube : MyEngine::Entity::Mesh::PointLight;
            entity.Transform.Rotation={glm::degrees(std::asin(glm::clamp(direction.y,-1.0f,1.0f))),
                glm::degrees(std::atan2(-direction.x,-direction.z)),0};
            entity.Color={light->color.x,light->color.y,light->color.z};
            entity.LightIntensity=light->intensity;
            entity.PhysicalUnits=light->physicalUnits;
            entity.Kelvin=light->kelvin;
            entity.Spot=light->type==LightType::Spot;
            entity.InnerSpotAngle=light->innerSpotAngle;
            entity.OuterSpotAngle=light->spotAngle;
            const auto rotation=object.GetTransform().localEuler;
            const float pitch=glm::radians(rotation.x), yaw=glm::radians(rotation.y);
            entity.LightDirection={-std::sin(yaw)*std::cos(pitch),std::sin(pitch),-std::cos(yaw)*std::cos(pitch)};
            entity.LightRange=light->range;
            entity.SourceAngleDegrees=Clamp(light->sourceAngleDegrees,0.0f,10.0f);
            return;
        }
        entity.EditorWorld=MirrorX*glm::make_mat4(world.m)*MirrorX;
        entity.Color={renderer->baseColor.x,renderer->baseColor.y,renderer->baseColor.z};
        entity.EditorMesh=NativePrimitive(filter->mesh);
        if (const auto found=m_projectMeshes.find(filter->meshAsset); found!=m_projectMeshes.end())
            entity.EditorMesh=found->second;
        else if (!filter->meshAsset.empty()) {
            const auto relative=PathFromUtf8(filter->meshAsset).lexically_normal();
            if (!relative.has_root_path() && relative.begin()!=relative.end() && *relative.begin()=="Assets" && relative.extension()==".szmesh") {
                const auto path=m_projectRoot/relative;
                auto& cached=m_externalMeshes[path.wstring()];
                if (!cached && meshLoadDeadline == std::chrono::steady_clock::time_point::max())
                    meshLoadDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(5);
                if (!cached && std::chrono::steady_clock::now() >= meshLoadDeadline) {
                    entity.Visible = false;
                    return;
                }
                if (!cached && fs::is_regular_file(path)) {
                    try {
                        std::vector<glm::vec3> preview, picking;
                        const bool vehicleMesh = filter->meshAsset.starts_with("Assets/BMW2002_Restorable/");
                        auto source = vehicleMesh ? std::make_shared<MyEngine::DX12MeshData>() : nullptr;
                        cached=std::make_unique<MyEngine::DX12Mesh>(MyEngine::LoadDemoMeshDX12(m_dev.Get(),path,&preview,&picking,source.get()));
                        if (source) m_batchSources.emplace(cached.get(),std::move(source));
                        auto& geometry = m_pickMeshes[path.wstring()];
                        geometry.triangles.reserve(picking.size());
                        for (const auto& vertex : picking) {
                            const Vec3 point{-vertex.x,vertex.y,vertex.z};
                            geometry.bounds.Encapsulate(point);
                            geometry.triangles.push_back(point);
                        }
                        auto& points = m_externalPreviews[path.wstring()];
                        for (const auto& v : preview) points.push_back({v.x,v.y,v.z});
                    }
                    catch (const std::runtime_error&) {}
                }
                if (cached) {
                    entity.EditorMesh=cached.get();
                    m_projectMeshes.emplace(filter->meshAsset,cached.get());
                }
            }
        }
        // BMW meshpack materials are selected per section below. Never set a
        // whole-mesh material override for these multi-material meshes.
        const bool multiMaterialBMW = surface && surface->enabled && surface->mesh==NativeMesh::BMW;
        if (!multiMaterialBMW && !renderer->materialAsset.empty() && !m_projectRoot.empty()) {
            const auto& key = renderer->materialAsset;
            auto& cached = m_projectMaterials[key];
            if (now >= cached.nextCheck) {
                cached.nextCheck = now + std::chrono::seconds(1);
                const auto relative = PathFromUtf8(key).lexically_normal();
                if (!relative.has_root_path() && relative.begin()!=relative.end() && *relative.begin()=="Assets") {
                    const auto file = m_projectRoot/relative;
                    std::error_code error;
                    const auto stamp = fs::last_write_time(file,error);
                    if (error) cached.index = -1;
                    else if (cached.index < 0 || stamp != cached.stamp) {
                        cached.index = m_native->ResolveEditorMaterial(file);
                        cached.stamp = stamp;
                    }
                }
            }
            entity.Material = m_hasMaterialPreview && key == m_previewMaterialPath ?
                m_native->TemporaryEditorMaterial(*m_previewMaterial) : cached.index;
        }
        if (surface && surface->enabled) {
            entity.Roughness=surface->roughness;
            entity.Metallic=surface->metallic;
            entity.Asphalt=surface->asphalt;
            entity.Wetness=surface->wetness;
            entity.TextureScale=surface->textureScale;
            if (surface->mesh==NativeMesh::BMW) {
                entity.Geometry=MyEngine::Entity::Mesh::BMW2002;
                entity.Material=-1;
                // An explicit body material is a paint override, not a replacement
                // for glass, rubber, chrome or the other original model slots.
                const bool body = surface->carPart==1 || surface->carPart==0;
                const auto slots=BMWSlotsFor(scene.name,body ? renderer->materialAsset : std::string{});
                entity.MaterialSlots=m_paintSlots;
                entity.MaterialSlots.resize(slots.size(),-1);
                for (size_t i=0; i<slots.size(); ++i)
                    entity.MaterialSlots[i]=resolveBMWSlot(slots[i],entity.MaterialSlots[i]);
                if (surface->carPart>0 && surface->carPart<=8)
                    entity.HiddenCarParts=0xffu & ~(1u << (surface->carPart-1));
            }
        }
    };
    auto& entities = native.GetEntities();
    const auto visit = [&](auto&& self, GameObject& object, const Mat4& parent) -> void {
        if (!object.active || object.editorHidden) return;
        const Mat4 world = parent*object.GetTransform().LocalMatrix();
        if (object.name == "BMW2002_Restorable" || object.name.starts_with("BMW2002_Restorable (")) {
            std::vector<BatchPart> parts;
            std::vector<size_t> submitted;
            std::vector<MyEngine::Entity> individual;
            bool selected = false;
            const auto gather = [&](auto&& gatherSelf, GameObject& node, const Mat4& local) -> void {
                if (!node.active || node.editorHidden) return;
                if (view.selected && !view.selected->empty())
                    selected |= std::find(view.selected->begin(),view.selected->end(),node.id) != view.selected->end();
                const auto before = entities.size();
                submit(node,world*local);
                if (entities.size() != before) {
                    const auto& entity = entities.back();
                    const auto* surface = node.Get<NativeSurface>();
                    if (entity.Visible && !(surface && surface->enabled) && m_batchSources.contains(entity.EditorMesh) &&
                        m_native->CanBatchEditorMaterial(entity.Material)) {
                        const auto matrix = glm::make_mat4(local.m);
                        if (std::abs(glm::determinant(glm::mat3(matrix))) > 1e-12f) {
                            parts.push_back({entity.EditorMesh,local,entity.Material});
                            submitted.push_back(before);
                        }
                    }
                }
                for (auto* child : node.children) gatherSelf(gatherSelf,*child,local*child->GetTransform().LocalMatrix());
            };
            const auto start = entities.size();
            gather(gather,object,Mat4::Identity());
            auto& batch = m_vehicleBatch;
            const bool allLoaded = std::all_of(entities.begin()+start,entities.end(),
                [](const MyEngine::Entity& entity) { return entity.Visible; });
            if (batch.parts.empty() && allLoaded && parts.size() <= 1) {
                static bool reported = false;
                if (!reported) {
                    SZ_INFO("Renderer", "BMW HLOD waiting: {} submitted, {} eligible, {} source meshes",
                            entities.size()-start,parts.size(),m_batchSources.size());
                    reported = true;
                }
            }
            if (batch.parts.empty() && allLoaded && parts.size() > 1) {
                std::map<int,MyEngine::DX12MeshData> groups;
                for (const auto& part : parts) {
                    const auto& source = *m_batchSources.at(part.mesh);
                    auto& dest = groups[part.material];
                    const auto local = MirrorX*glm::make_mat4(part.local.m)*MirrorX;
                    const auto normal = glm::transpose(glm::inverse(glm::mat3(local)));
                    const auto base = static_cast<uint32_t>(dest.vertices.size());
                    for (auto vertex : source.vertices) {
                        vertex.Position = glm::vec3(local*glm::vec4(vertex.Position,1));
                        vertex.Normal = glm::normalize(normal*vertex.Normal);
                        dest.vertices.push_back(vertex);
                    }
                    for (auto index : source.indices) dest.indices.push_back(base+index);
                }
                VehicleBatch candidate;
                candidate.parts = parts;
                for (const auto& [material,data] : groups) {
                    auto mesh = std::make_shared<MyEngine::DX12Mesh>();
                    if (!mesh->Create(m_dev.Get(),nullptr,data.vertices,data.indices)) break;
                    const auto buildProxy = [&](float spacing) {
                        auto simplified = SimplifyVehicleMesh(data,spacing);
                        if (simplified.indices.empty() || simplified.indices.size() >= data.indices.size()*0.95)
                            return mesh;
                        auto proxy = std::make_shared<MyEngine::DX12Mesh>();
                        if (!proxy->Create(m_dev.Get(),nullptr,simplified.vertices,simplified.indices)) return mesh;
                        return proxy;
                    };
                    candidate.meshes.push_back({material,mesh,buildProxy(0.045f),buildProxy(0.11f)});
                }
                if (candidate.meshes.size() == groups.size()) {
                    size_t full = 0, medium = 0, distant = 0;
                    for (const auto& level : candidate.meshes) {
                        full += level.full->GetIndexCount()/3;
                        medium += level.medium->GetIndexCount()/3;
                        distant += level.distant->GetIndexCount()/3;
                    }
                    SZ_INFO("Renderer", "BMW HLOD triangles: full {}, medium {}, far {}",full,medium,distant);
                    batch = std::move(candidate);
                }
            }
            const auto samePart = [](const BatchPart& a, const BatchPart& b) {
                return a.mesh == b.mesh && a.material == b.material &&
                    std::memcmp(a.local.m,b.local.m,sizeof(a.local.m)) == 0;
            };
            if (!batch.parts.empty() && parts.size() == batch.parts.size() &&
                std::equal(parts.begin(),parts.end(),batch.parts.begin(),samePart)) {
                for (auto index : submitted) entities[index].Visible = false;
                for (size_t index=start; index<entities.size(); ++index)
                    if (entities[index].Visible) individual.push_back(std::move(entities[index]));
                entities.resize(start);
                const Vec3 offset = world.Column(3)-view.cameraPos;
                const float scale = std::max({Length(world.Column(0)),Length(world.Column(1)),Length(world.Column(2))});
                const float relativeDistance = Length(offset)*std::min(1.0f,1.5f/std::max(0.001f,view.proj.at(1,1))) /
                    std::max(0.001f,scale);
                const bool perspective = std::abs(view.proj.at(3,3)) < 0.5f;
                auto& lod = m_vehicleLodLevels[target.id][object.id];
                if (selected || !perspective) lod = 0;
                else if (relativeDistance > (lod == 2 ? 85.0f : 95.0f)) lod = 2;
                else if (relativeDistance > (lod ? 37.0f : 42.0f)) lod = 1;
                else lod = 0;
                for (const auto& meshes : batch.meshes) {
                    auto& entity = native.CreateEntity(object.name);
                    entity.RenderId=0; // generated geometry lacks stable submesh identity
                    entity.EditorWorld = MirrorX*glm::make_mat4(world.m)*MirrorX;
                    entity.EditorMesh = lod == 2 ? meshes.distant.get() : lod == 1 ? meshes.medium.get() : meshes.full.get();
                    entity.Material = meshes.material;
                }
                for (auto& entity : individual) entities.push_back(std::move(entity));
            }
            return;
        }
        submit(object,world);
        for (auto* child : object.children) self(self,*child,world);
    };
    for (auto* root : scene.Roots()) visit(visit,*root,Mat4::Identity());

    const int width=target.color->Width(), height=target.color->Height();
    const int requestedMsaa = std::clamp(view.msaa, 1, 8);
    if (requestedMsaa != m_nativeMsaa) {
        m_dev.WaitIdle();                               // the previous frame may still reference the old targets
        m_native->SetEditorSampleCount(static_cast<UINT>(requestedMsaa));
        m_nativeMsaa = requestedMsaa;
    }
    m_native->SetPhysicalCamera(false,100,8,.008f,0,6500);
    m_native->SetEditorIBL(1,0);
    bool foundPhysicalCamera=false;
    scene.ForEach([&](GameObject& object) {
        if (foundPhysicalCamera || !object.active) return;
        if (auto* camera=object.Get<Camera>(); camera && camera->enabled) {
            m_native->SetEditorIBL(camera->environmentIntensity,camera->environmentRotation);
            if(!view.ddgi.overrideCamera)m_native->SetEditorDDGI(camera->ddgiEnabled,camera->ddgiSpacing,camera->ddgiIntensity,camera->ddgiHysteresis,
                camera->ddgiRelocation,camera->ddgiClassification,camera->ddgiRays,view.ddgi.debug);
            m_native->SetPhysicalCamera(camera->physicalExposure,camera->iso,camera->aperture,camera->shutterSeconds,
                camera->exposureCompensation,camera->whiteBalanceKelvin);
            foundPhysicalCamera=true;
        }
    });
    m_native->SetPhysicalAtmosphere(view.physicalAtmosphere);
    if(!foundPhysicalCamera&&!view.ddgi.overrideCamera)m_native->SetEditorDDGI(true,2,1,.95f,true,true,128,view.ddgi.debug);
    if(view.ddgi.overrideCamera) {
        const auto& gi=view.ddgi;
        m_native->SetEditorDDGI(gi.enabled,gi.spacing,gi.intensity,gi.hysteresis,gi.relocation,gi.classification,gi.rays,gi.debug);
    }
    m_native->SetAtmosphereMedium(view.atmosphereRayleigh,view.atmosphereMie,view.atmosphereOzone,view.atmosphereGround);
    m_native->SetSunElevationOverride(view.sunElevationOverride);
    m_native->SetEditorRenderTime(view.renderTime);
    m_native->SetToneMapping(view.toneMapping);
    m_native->SetShadowPassEnabled(view.shadows);
    m_native->SetSunContactShadows(view.sunContactShadows);
    m_native->SetTAAEnabled(view.taaEnabled);
    m_native->SetComparisonMode(view.legacySunProjection,view.comparisonFreeze);
    m_native->SetInstancingEnabled(view.instancing);
    m_native->SetMotionDebug(view.motionDebug);
    m_native->SetGBufferDebug(view.gBufferDebug);
    const auto vp=glm::make_mat4(view.proj.m)*glm::make_mat4(view.view.m)*MirrorX;
    const auto forward=NativeVector({view.view.at(2,0),view.view.at(2,1),view.view.at(2,2)});
    const float fov=glm::degrees(2.0f*std::atan(1.0f/view.proj.at(1,1)));
    const glm::vec4 editorGrid(view.grid.centerX, view.grid.centerZ, view.grid.spacing, view.grid.enabled ? 1.0f : 0.0f);
    m_native->SetExternalGpuProfiler([this](const std::string& name){return m_dev.BeginGpuPass(name);},
        [this](UINT token){m_dev.EndGpuPass(token);});
    m_native->RenderEditorView(m_dev.Cmd(),m_dev.FrameIndex(),width,height,target.color->rtv.cpu,
        vp,NativeVector(view.cameraPos),forward,fov,std::abs(view.proj.at(3,3))>0.5f,editorGrid,target.id);
    const auto& counters=m_native->LastRenderCounters();
    m_stats.objects=native.GetEntities().size();
    m_stats.drawCalls=counters.surfaceDraws;
    m_stats.triangles=counters.surfaceTriangles;
    m_stats.candidates=counters.candidates; m_stats.visible=counters.visible;
    m_stats.shadowDraws=counters.shadowDraws; m_stats.rayInstances=counters.rayInstances;
    m_stats.cullingNodes=counters.cullingNodes; m_stats.cullingTests=counters.cullingTests;
    m_stats.constantBytes=counters.constantBytes;
    m_stats.activeLights=counters.activeLights; m_stats.lightReferences=counters.lightReferences; m_stats.lightGridFullScan=counters.lightGridFullScan;
}
}
