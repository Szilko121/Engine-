#include "Scene/Scene.hpp"

namespace MyEngine
{

Scene::Scene(const std::string& name)
    : m_Name(name)
{
}

Entity& Scene::CreateEntity(const std::string& name)
{
    m_Entities.push_back({});
    m_Entities.back().Name = name;
    m_Entities.back().RenderId=m_nextRenderId++;
    return m_Entities.back();
}

void Scene::Clear()
{
    m_Entities.clear();
}

Scene Scene::CreateFromTemplate(SceneTemplate type)
{
    Scene scene;

    switch (type)
    {
    case SceneTemplate::BMWSunset:
    case SceneTemplate::BMWDaylight:
    {
        const bool daylight = type == SceneTemplate::BMWDaylight;
        scene.SetName(daylight ? "BMW 2002 - Daylight Reference" : "BMW 2002 - Sunset");
        scene.m_SunsetLook = true;
        scene.m_DaylightLook = daylight;
        scene.m_PlayerSpawn = {3.4f, 0.0f, -5.0f};
        scene.m_PlayerForward = {-0.48f, 0.0f, 0.87f};
        auto& sun = scene.CreateEntity("Sun");
        sun.IsLight = true;
        sun.Transform.Rotation = {-4.8f, -17.5f, 0.0f};
        sun.Color = {1.0f, 0.95f, 0.89f};
        sun.LightIntensity = 7.0f;
        sun.SourceAngleDegrees = 1.1f;

        auto& lot = scene.CreateEntity("Parking lot");
        lot.Transform.Position.y = -0.05f;
        lot.Transform.Scale = {500.0f, 0.1f, 500.0f};
        lot.Color = {0.34f, 0.35f, 0.37f};
        lot.Roughness = 0.83f;
        lot.Asphalt = true;
        lot.Wetness = 0.0f;
        lot.TextureScale = 1.35f;

        auto& car = scene.CreateEntity("BMW 2002 Turbo");
        car.Geometry = Entity::Mesh::BMW2002;
        // Front and rear tire meshes have a measured 10 mm height difference over 2.499 m.
        car.Transform.Position.y = -0.00527f;
        car.Transform.Rotation.x = 0.2293f;
        for (int i = -4; i <= 4; ++i) {
            auto& line = scene.CreateEntity("Parking stripe " + std::to_string(i + 5));
            line.Transform.Position = {1.42f + i * 2.84f, 0.0025f, 0.35f};
            line.Transform.Scale = {0.09f, 0.005f, 5.5f};
            line.Color = {0.72f, 0.70f, 0.64f};
            line.Roughness = 0.75f;
        }
        if (daylight) {
            auto box = [&](const char* name, glm::vec3 position, glm::vec3 size, glm::vec3 color) {
                auto& entity = scene.CreateEntity(name);
                entity.Transform.Position = position;
                entity.Transform.Scale = size;
                entity.Color = color;
                entity.Roughness = 0.78f;
            };
            box("Concrete perimeter", {0, 0.32f, 15.0f}, {100, 0.64f, 0.42f}, {0.51f, 0.49f, 0.45f});
            box("Concrete cap", {0, 0.65f, 15.0f}, {100, 0.07f, 0.49f}, {0.57f, 0.55f, 0.51f});
            for (const auto position : {glm::vec3(3.4f, 0, 11.0f), glm::vec3(19.5f, 0, 15.2f),
                    glm::vec3(13.0f, 0, 25.0f), glm::vec3(30.0f, 0, 29.0f)}) {
                const glm::vec3 steel{0.26f, 0.28f, 0.29f};
                box("Parking light post", position + glm::vec3(0, 3.45f, 0), {0.105f, 6.9f, 0.105f}, steel);
                box("Parking light arm", position + glm::vec3(0, 6.88f, 0), {1.12f, 0.065f, 0.08f}, steel);
                for (float offset : {-0.51f, 0.51f})
                    box("Parking light fixture", position + glm::vec3(offset, 6.9f, 0), {0.36f, 0.095f, 0.24f}, steel);
            }
        }
        break;
    }
    case SceneTemplate::TimeOfDay:
    {
        scene.SetName("Time of Day");
        // Unreal's Planet Top at Component Transform is 75,000 cm below scene zero.
        scene.m_AtmosphereAltitudeKm = 0.75f;
        scene.m_PlayerSpawn = {-0.04f, 0.2f, -3.51f};
        scene.m_PlayerForward = {0.0f, 0.0f, 1.0f};
        auto& sun = scene.CreateEntity("DirectionalLight");
        sun.IsLight = true;
        sun.Transform.Position = {-3.0f, 1.1f, 3.0f};
        sun.Transform.Rotation = {-33.24197f, 104.46394f, 0.0f};
        sun.LightIntensity = 1.0f;

        auto& ground = scene.CreateEntity("Floor");
        ground.Geometry = Entity::Mesh::TimeOfDayFloor;
        ground.Transform.Position.y = 0.2f;
        ground.Color = {0.52f, 0.52f, 0.52f};
        ground.Roughness = 0.92f;

        auto& preview = scene.CreateEntity("SM_MatPreviewMesh_01");
        preview.Geometry = Entity::Mesh::TimeOfDayMaterialPreview;
        preview.Transform.Position = {0.0f, 0.18f, 3.0f};
        preview.Transform.Rotation.y = 90.0f;
        preview.Color = {0.70f, 0.70f, 0.70f};
        preview.Roughness = 0.32f;
        preview.Metallic = 0.85f;
        break;
    }
    case SceneTemplate::Empty:
    {
        scene.SetName("Empty Scene");
        auto& light = scene.CreateEntity("Directional Light");
        light.IsLight = true;
        light.Transform.Rotation = glm::vec3(-45.0f, 45.0f, 0.0f);
        light.Color = glm::vec3(1.0f, 0.98f, 0.95f);
        break;
    }
    case SceneTemplate::Basic:
    {
        scene.SetName("Basic Scene");
        auto& light = scene.CreateEntity("Directional Light");
        light.IsLight = true;
        light.Transform.Rotation = glm::vec3(-50.0f, 30.0f, 0.0f);
        light.Color = glm::vec3(1.0f);

        auto& floor = scene.CreateEntity("Floor");
        floor.Transform.Position = glm::vec3(0.0f, -0.05f, 0.0f);
        floor.Transform.Scale = glm::vec3(10.0f, 0.1f, 10.0f);
        floor.Color = glm::vec3(0.35f, 0.35f, 0.38f);
        break;
    }
    case SceneTemplate::Demo:
    {
        scene.SetName("Demo Scene");

        auto& light = scene.CreateEntity("Directional Light");
        light.IsLight = true;
        light.Transform.Rotation = glm::vec3(-4.5f, -155.0f, 0.0f);
        light.Color = glm::vec3(1.0f, 0.76f, 0.46f);
        light.SourceAngleDegrees = 1.1f;

        auto& floor = scene.CreateEntity("Floor");
        floor.Transform.Position = glm::vec3(0.0f, -0.05f, 0.0f);
        floor.Transform.Scale = glm::vec3(160.0f, 0.1f, 160.0f);
        floor.Color = glm::vec3(0.13f, 0.12f, 0.11f);
        floor.Roughness = 0.9f;

        {
            auto& ceramic = scene.CreateEntity("Glazed Ceramic");
            ceramic.Geometry = Entity::Mesh::Sphere;
            ceramic.Transform.Position = glm::vec3(-1.6f, 0.75f, 0.0f);
            ceramic.Transform.Scale = glm::vec3(1.5f);
            ceramic.Color = glm::vec3(0.17f, 0.58f, 0.66f);
            ceramic.Roughness = 0.19f;
        }
        {
            auto& copper = scene.CreateEntity("Satin Copper");
            copper.Geometry = Entity::Mesh::Sphere;
            copper.Transform.Position = glm::vec3(1.6f, 0.75f, 0.0f);
            copper.Transform.Scale = glm::vec3(1.5f);
            copper.Color = glm::vec3(0.95f, 0.62f, 0.42f);
            copper.Metallic = 1.0f;
            copper.Roughness = 0.32f;
        }
        {
            auto& stone = scene.CreateEntity("Matte Stone");
            stone.Transform.Position = glm::vec3(0.0f, 0.8f, -1.25f);
            stone.Transform.Scale = glm::vec3(1.1f, 1.6f, 1.1f);
            stone.Transform.Rotation.y = 25.0f;
            stone.Color = glm::vec3(0.77f, 0.72f, 0.63f);
            stone.Roughness = 0.92f;
        }
        break;
    }
    }

    return scene;
}

} // namespace MyEngine
