# Állapot – F0 + F1 (őszinte összefoglaló)

Jelölések: **kész** = megírva ÉS ellenőrizve; **írva, nem ellenőrzött** = a kód megvan, de ebben a környezetben nem fordítható/futtatható (Windows/DX12/ImGui); **részben**; **nincs**.

## Mit ellenőriztünk ténylegesen
| Ellenőrzés | Eredmény |
|---|---|
| `g++ 13.3 -std=c++20 -Wall -Wextra` – SzCore, SzScene, SzAssets, EditorActions | tisztán fordul, figyelmeztetés nélkül |
| 22 egységteszt (`Scripts/run_tests_linux.sh`) | **22/22 zöld**; AddressSanitizer + UBSan alatt is futtatva |
| Windows/DX12 build (SzPlatform, SzRHI, SzShader, SzRenderer, SzEditor, appok) | **NEM ellenőrzött** – nincs Windows/MSVC/DX12 ebben a környezetben |
| GPU-futás, ImGui UI, gizmo-kezelés, DXC shaderfordítás | **NEM ellenőrzött** |
| FPS / teljesítmény | **nincs mérés, nem állítunk semmit** |

A tesztek lefedik: JSON (kerekítés, hibák, mélység-védelem), matek (Euler↔mátrix, TRS-bontás, inverz, vetítés, sugarak, háromszög-metszés), primitívek (kifelé néző körüljárás), jelenet (hierarchia, világtranszform-megtartás, kör-tiltás), mentés/betöltés **bájtazonos körút**, sérült fájlok felismerése (11 eset), undo/redo (létrehozás/törlés/átszülőzés/komponensek/mező, összefésülés, dirty-állapot), asset-adatbázis (GUID átnevezés/mozgatás után, javítás, árva `.meta`), szerkesztői műveletek (létrehozás, duplikálás, másolás/beillesztés, törlés, Align With View) és az **F1 elfogadás logikai része** (létrehozás → mozgatás → property-szerkesztés → mentés → újratöltés).

## F0 – Projektalapok
| Elem | Állapot |
|---|---|
| CMake projekt (VS2022 + preset + Linux teszt preset), C++20 | írva, nem ellenőrzött (a portable rész a g++-szal igen) |
| C++20 alapkönyvtár (napló, hibakezelés `Result`, matek, JSON, GUID, fájl) | **kész** |
| Windows ablak (DPI, átméretezés, fájl-drop, bezárás-kérés) | írva, nem ellenőrzött |
| DX12 init, adapterválasztás, debug layer/GPU-validation opció, info queue | írva, nem ellenőrzött |
| Command queue/allocator/list, descriptor heapek, D3D12MA, fence, frame-in-flight, deferred release, swapchain+resize, device-removed kezelés, upload ring, textúra/buffer feltöltés | írva, nem ellenőrzött |
| DXC futásidejű shaderfordítás, hibák fájl:sor:oszlop-pal a naplóba | írva, nem ellenőrzött |
| Egyszerű renderelés (`SzSandbox`: forgó, megvilágított jelenet) | írva, nem ellenőrzött |
| **F0 elfogadás** („tisztán fordul, elindul, hibamentesen megjelenít egy DX12 képet”) | **lokálisan futtatandó**: `Scripts\build_windows.ps1` |

## F1 – Unity-szerű editor
| Elem | Állapot |
|---|---|
| Docking shell, alapelrendezés, panelek átméretezhetők/dockolhatók/lebegtethetők/bezárhatók, Window menüből újranyithatók | írva, nem ellenőrzött |
| Layout mentés/betöltés névvel, „Default (reset)”, automatikus mentés kilépéskor | írva, nem ellenőrzött |
| Menürendszer (File/Edit/Assets/GameObject/Component/Window/Help): a működő pontok valódi műveletet hívnak, a hiányzók **letiltva** és a szakasz nevét viselik | írva, nem ellenőrzött |
| Hierarchy: fa, szülő-gyerek, átnevezés (F2), drag&drop átrendezés/átszülőzés, duplikálás, többes kijelölés (Ctrl/Shift), aktív/inaktív, keresés név és `t:Típus` szerint, kontextusmenü, ikonok, láthatóság/kijelölhetőség kapcsoló, dinamikus (korlát nélküli) méret | írva, nem ellenőrzött (a mögöttes műveletek tesztelve) |
| Inspector: név, aktív, tag, layer, Transform, komponensek reflectionből (bool/int/float/string/vec3/szín/enum), összecsukás, reset, másolás/beillesztés, eltávolítás, Add Component, undo-kompatibilis | írva, nem ellenőrzött (a reflection/undo tesztelve) |
| Project panel: mappafa (Favorites/Assets/Packages/Search Results), rács- és listanézet, ikonméret-csúszka, keresés, típus-szűrő, átnevezés, mozgatás drag&dropra, duplikálás, törlés megerősítéssel, Intéző-drop import, Show in Explorer, scene megnyitása dupla kattintással | írva, nem ellenőrzött (az asset-adatbázis tesztelve) |
| GUID-os asset-adatbázis, `.meta`, GUID megmarad átnevezéskor/mozgatáskor, hiányzó/duplikált/sérült meta kezelése | **kész** (tesztelt) |
| Scene nézet: a valódi rendererrel, perspektív/ortografikus, szabad kamera, orbit/pan/zoom, F fókusz, Move/Rotate/Scale gizmo (W/E/R/Q), Local/Global, snap, rács, picking (háromszög-pontos az alap-primitíveknél), kamera/fény gizmók, Shaded/Wireframe | írva, nem ellenőrzött (gizmo/pick matek tesztelt) |
| Console: szűrés, keresés, törlés, részletek, másolás; shader-hibák fájl:sor-ral | írva, nem ellenőrzött |
| Undo/Redo, mentés/betöltés, dirty-állapot, „Mentetlen változások” kérdés | **kész** (logika tesztelt), a UI írva, nem ellenőrzött |
| **F1 elfogadás** (létrehoz → mozgat Scene-ben → Inspector → mentés → visszatölt) | logikai rész **tesztelt**; a GUI-s menet **lokálisan futtatandó** (lásd `README.md`) |

## Szándékosan NINCS meg (nem F0/F1, vagy nem lett kész) – nincs hamis jelzés
* **Play/Pause/Step, Game nézet** (F7): a gombok le vannak tiltva, a Game panel nincs.
* **Prefab-rendszer és prefab-felismerés** a Hierarchyban, **többes jelenetkezelés** (F2+); az Inspector csak jelenetobjektumot mutat (asset-inspector nincs), csak az aktív objektumot szerkeszti (többes szerkesztés nincs).
* **Thumbnailek**, importerek (glTF/textúra), anyagszerkesztő, kép-/modell-előnézet (F2): a Project panel típus-ikonokat rajzol; az „Import állapot” helykitöltő szöveg.
* **Kijelölés-körvonal**: wireframe-overlay (narancs), nem képtér-alapú outline (F3 után).
* **Debug nézetek** (Lit/Normal/Roughness/Shadow/Overdraw/LOD): csak Shaded/Wireframe. Vertex snapping nincs.
* **Második monitorra húzható ablak**: az ImGui multi-viewport szándékosan ki van kapcsolva (kockázatcsökkentés); az ablakok a főablakon belül lebeghetnek/dokkolhatók.
* **Preferences / Project Settings ablak**, kedvencek (Favorites) tartós mentése, layout projektenként (most felhasználónként globális).
* **A renderelés nem PBR, nincs GI/árnyék/égbolt/utófeldolgozás** (F3–F6). A jelenlegi shader Lambert + félgömb-ambiens – ezt nem nevezzük másnak. Render Graph (F3) nincs.
* Komponensek: Transform, MeshFilter, MeshRenderer, Camera, Light. Rigidbody/Collider/Audio/Animation/Script/Terrain/ReflectionProbe későbbi szakasz. Típusonként 1 komponens/objektum.
* Job system, aszinkron betöltés, PIX/RenderDoc-specifikus jelölők (az erőforrásokon/PSO-kon vannak debug nevek), DX12 Agility SDK, rögzített DXC-letöltés a CMake-ben (a DXC-t a `SZ_DXC_DIR` adja; lásd `THIRD_PARTY.md`).

## Ismert kockázatok az első Windows-fordításnál
1. **Dear ImGui verzió**: a kód a `v1.91.9-docking` API-ra készült (`ImGui_ImplDX12_Init` régi, 6 paraméteres alak; `ImTextureID` = 64 bit; `ImGuiCol_TabSelected`). Más verziónál apró API-eltérések lehetnek.
2. **DXC**: a Windows SDK-s DXC régebbi lehet; ha a `6_6` célprofil nem fordul, használj újabb DXC-t (`-DSZ_DXC_DIR`) vagy indítsd `--sm 6_0`-val. A `dxil.dll` nélkül a shader aláíratlan → a D3D12 elutasítja.
3. **D3D12MA 2.0.1** API-használat (`CreateAllocator`, `CreateResource`) a dokumentáció alapján íródott.
4. Ha a CMake nem éri el a GitHubot: `-DFETCHCONTENT_SOURCE_DIR_IMGUI=<helyi mappa>` és `-DFETCHCONTENT_SOURCE_DIR_D3D12MA=<helyi mappa>`.
5. Ha fordítási hibát látsz, küldd el a pontos üzenetet – ezek a hibák várhatóan lokálisak és gyorsan javíthatók, de **nem állítom, hogy nincsenek**.

## Következő szükséges fejlesztések
1. Az F0/F1 lokális ellenőrzése és a fordítási/futási hibák javítása (ez a legfontosabb következő lépés).
2. **F2**: glTF/textúra import, thumbnailek, `.szmat`/`.szprefab`, Material Editor, drag&drop modell → Scene, asset-hivatkozás mezők az Inspectorban.
3. **F3**: Render Graph, G-buffer, PBR BRDF + IBL, tone mapping – az F1 renderer lecserélése.
