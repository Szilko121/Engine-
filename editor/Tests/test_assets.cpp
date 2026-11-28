#include "TestFramework.h"
#include "SzAssets/AssetDatabase.h"
#include "SzAssets/Project.h"
#include "SzScene/SceneSerializer.h"
#include <fstream>
using namespace sz;

namespace {
struct TempProject {
    fs::path dir;
    TempProject() { dir = fs::current_path() / ".sz_test_project"; fs::remove_all(dir); }
    ~TempProject() { std::error_code ec; fs::remove_all(dir, ec); }
};
void Touch(const fs::path& p, const char* text = "x") { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << text; }
}

SZ_TEST(Project_CreateLoad) {
    TempProject t;
    std::printf("    Temp path: %s\n", t.dir.generic_string().c_str());
    auto p = CreateProject(t.dir, "Próba");
    if (!p) std::printf("    CreateProject error: %s\n", p.error().c_str());
    CHECK(p.ok()); CHECK(fs::exists(t.dir / "Assets") && fs::exists(t.dir / PathFromUtf8("Próba.szproj")));
    auto l = LoadProject(t.dir);
    if (!l) std::printf("    LoadProject error: %s\n", l.error().c_str());
    CHECK(l.ok());
    if (l) CHECK(l.value().name == "Próba");
    CHECK(!CreateProject(t.dir, "bad/name").ok());
    Touch(t.dir / "Broken.szproj", "{not json"); CHECK(!LoadProject(t.dir).ok());        // two project files / corrupt
}

SZ_TEST(AssetDb_RecognizesNativeEngineFormats) {
    CHECK(AssetTypeFromExtension(".mat") == AssetType::Material);
    CHECK(AssetTypeFromExtension(".meshpack") == AssetType::Model);
    CHECK(AssetTypeFromExtension(".bgra") == AssetType::Texture);
    CHECK(AssetTypeFromExtension(".mips") == AssetType::Texture);
    CHECK(AssetTypeFromExtension(".rgbe") == AssetType::Texture);
    CHECK(AssetTypeFromExtension(".hlsli") == AssetType::Shader);
}

SZ_TEST(AssetDb_GuidSurvivesRenameMove) {
    TempProject t; CreateProject(t.dir, "P");
    Touch(t.dir / "Assets/Textures/wall.png"); Touch(t.dir / "Assets/model.glb");
    AssetDatabase db; CHECK(db.Open(t.dir).ok());
    const AssetEntry* e = db.FindByPath("Assets/Textures/wall.png");
    CHECK(e && e->type == AssetType::Texture && e->guid.IsValid());
    Guid g = e->guid;
    CHECK(fs::exists(t.dir / "Assets/Textures/wall.png.meta"));
    auto r = db.Rename("Assets/Textures/wall.png", "brick"); CHECK(r.ok() && r.value() == "Assets/Textures/brick.png");   // extension kept
    CHECK(db.FindByGuid(g) && db.FindByGuid(g)->path == "Assets/Textures/brick.png");
    auto m = db.Move("Assets/Textures/brick.png", "Assets"); CHECK(m.ok());
    CHECK(db.FindByGuid(g)->path == "Assets/brick.png" && !db.FindByPath("Assets/Textures/brick.png"));
    // folder rename keeps child GUIDs
    Touch(t.dir / "Assets/Dir/a.wav"); db.Refresh(); Guid ga = db.FindByPath("Assets/Dir/a.wav")->guid;
    CHECK(db.Rename("Assets/Dir", "Hangok").ok()); CHECK(db.FindByGuid(ga)->path == "Assets/Hangok/a.wav");
    CHECK(!db.Move("Assets/Hangok", "Assets/Hangok").ok());                                  // into itself
    CHECK(!db.Rename("Assets/Hangok", "a/b").ok() && !db.Rename("Assets", "X").ok());
    // GUIDs are persistent across a fresh database instance
    AssetDatabase db2; db2.Open(t.dir); CHECK(db2.FindByGuid(g) != nullptr && db2.FindByGuid(ga) != nullptr);
}

SZ_TEST(AssetDb_RepairAndMissing) {
    TempProject t; CreateProject(t.dir, "P");
    Touch(t.dir / "Assets/a.png"); Touch(t.dir / "Assets/b.png");
    AssetDatabase db; db.Open(t.dir);
    Guid ga = db.FindByPath("Assets/a.png")->guid;
    fs::copy_file(t.dir / "Assets/a.png", t.dir / "Assets/c.png"); fs::copy_file(t.dir / "Assets/a.png.meta", t.dir / "Assets/c.png.meta");   // Explorer copy incl. meta
    Touch(t.dir / "Assets/b.png.meta", "{garbage");                                                                                          // corrupt meta
    std::vector<std::string> warn; db.Refresh(&warn);
    CHECK(warn.size() == 2);
    Guid c = db.FindByPath("Assets/c.png")->guid, a = db.FindByPath("Assets/a.png")->guid;
    CHECK(a != c && (a == ga || c == ga));
    fs::remove(t.dir / "Assets/b.png");                                                                                                      // asset deleted, meta left behind
    db.Refresh(); CHECK(db.OrphanMetas().size() == 1 && db.OrphanMetas()[0] == "Assets/b.png.meta");
}

SZ_TEST(AssetDb_OperationsAndSearch) {
    TempProject t; CreateProject(t.dir, "P"); AssetDatabase db; db.Open(t.dir);
    auto f1 = db.CreateFolder("Assets", "New Folder"), f2 = db.CreateFolder("Assets", "New Folder");
    CHECK(f1.ok() && f2.ok() && f1.value() != f2.value());                                    // unique names
    auto mat = db.CreateMaterial("Assets/Materials");
    CHECK(mat.ok() && db.FindByPath(mat.value()) && db.FindByPath(mat.value())->type == AssetType::Material);
    std::ifstream materialFile(t.dir / PathFromUtf8(mat.value()));
    std::string materialHeader; std::getline(materialFile, materialHeader);
    CHECK(materialHeader == "MYENGINE_MATERIAL_1");
    auto s = db.CreateTextAsset("Assets/Scenes", "Main", ".szscene", "{}"); CHECK(s.ok() && db.FindByPath(s.value())->type == AssetType::Scene);
    auto d = db.Duplicate(s.value()); CHECK(d.ok() && db.FindByPath(d.value())->guid != db.FindByPath(s.value())->guid);
    Touch(t.dir.parent_path() / "sz_external.png"); auto im = db.Import(t.dir.parent_path() / "sz_external.png", "Assets/New Folder"); CHECK(im.ok());
    fs::remove(t.dir.parent_path() / "sz_external.png");
    CHECK(db.Search("main").size() == 2 && db.Search("EXTERNAL").size() == 1);
    CHECK(db.ListFolder("Assets")[0]->isFolder);                                              // folders first
    CHECK(db.Delete(d.value()).ok() && !db.FindByPath(d.value()) && !fs::exists(t.dir / PathFromUtf8(d.value() + ".meta")));
    CHECK(!db.Delete("Assets").ok() && !db.CreateFolder("Assets/Nope", "x").ok());
    AssetDatabase none; CHECK(!none.Open(t.dir / "missing").ok());
}
