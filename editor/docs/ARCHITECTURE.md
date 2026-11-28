# Architektúra (F0 + F1)

## Modulfüggőségek
```
SzCore  <- SzScene <- (SzRenderer, SzEditor)
SzCore  <- SzAssets <- SzEditor
SzCore  <- SzPlatform <- SzRHI <- SzRenderer <- SzEditor <- Apps/SzEditor
                      SzShader <-'
```
A SzCore/SzScene/SzAssets **nem** függ Windowstól: Linuxon is fordul és tesztelhető. A függőségek csak lefelé mutatnak; globális állapot csak a naplózó (`Logger::Get()`).

## Konvenciók
* **Koordináta-rendszer:** balkezes, Y fel, +Z előre (mint Unity). Oszlopvektoros matek (`M * v`), oszlopmajor tárolás → a `Mat4` közvetlenül feltölthető HLSL `float4x4`-be.
* **Euler-szögek:** fokban, sorrend Z → X → Y (`R = Ry·Rx·Rz`), mint Unityben. A `Transform` az Euler-szöget tárolja forrásként (nincs kvaternió↔Euler átbillenés szerkesztés közben).
* **Háromszög-körüljárás:** kívülről nézve óramutató járásával megegyező (D3D alap előlap). Egységteszt ellenőrzi.
* **Útvonalak:** belül UTF-8 `std::string`, `fs::path`-ra csak a `PathFromUtf8/PathToUtf8` alakít (ékezetes fájlnevek Windowson is épek).

## Jelenet és reflection
`Scene` birtokolja a `GameObject`-eket (id → objektum), a hierarchia `parent/children`. Minden objektum `components[0]` eleme a `Transform`.
A komponensek **reflection leíróval** (`ComponentTypeInfo` + `PropertyInfo`: név, típus, getter/setter, enum-nevek, tartomány) regisztrálódnak.
Az Inspector, a szerializáló és az undo mind ebből dolgozik → új komponenshez nem kell kézzel UI- vagy mentőkód: elég egy `ComponentBuilder<T>` bejegyzés a `RegisterBuiltinComponents`-ben.

## Undo / Redo
Parancs-alapú (`Command`: Undo/Redo/Name/TryMerge). Parancsok: objektumok létrehozása/törlése (JSON pillanatkép, azonos id-kkal), átszülőzés (világtranszform megtartásával), property-változás (összefésülhető húzás közben), objektummező, komponens hozzáadás/eltávolítás/engedélyezés, összetett. A „dirty” állapot sorszám-alapú (`MarkSaved`), ezért a mentés után tett Undo is helyesen jelzi a módosítottságot.

## Asset-adatbázis
Minden fájl/mappa mellett `<név>.meta` (JSON, GUID). Átnevezés/áthelyezés a `.meta`-t is viszi → a GUID (és a rá épülő hivatkozások) megmarad. Hibás `.meta` → új GUID + figyelmeztetés; duplikált GUID (Intéző-másolás) → új GUID; árva `.meta` → „missing” lista.

## DX12 réteg (SzRHI)
* `Device`: adapterválasztás (nagy teljesítményű hardver), debug layer/GPU validation opció, SM/RT/mesh-shader képességek naplózása, D3D12MA allokátor, 2 frame-in-flight, fence-alapú szinkron, **késleltetett felszabadítás** (`DeferRelease`) – a `Texture`/`Buffer` destruktora biztonságosan hívható futó frame mellett, per-frame upload ring (16 MB), RTV/DSV/SRV descriptor allokátorok (SRV: shader-visible).
* Frame-protokoll: `BeginFrame() → rögzítés → Submit() → SwapChain::Present() → EndFrame()`. Device-removed → `DeviceRemovedError` (a szerkesztő megpróbálja menteni a jelenetet `Library/Recovery.szscene`-be).
* `SwapChain`: flip-model, 3 buffer, tearing, átméretezés, állapotkövetés.
* Erőforrás-állapotot a `Texture` maga követi (`Transition`). Valódi Render Graph: **F3** (nincs még, nem is hívjuk annak).

## Renderer (F0/F1)
Előre-renderelő (forward) Lambert + félgömb-ambiens, vonalrajzoló (rács, gizmók), kijelölés: wireframe-overlay. Ez **nem PBR** és nem GI – az F3 cseréli. A Scene nézet ugyanezt a renderert használja (nincs külön „preview renderer”).

## Szerkesztő
`EditorApp` (főhurok, menük, eszköztár, státuszsor, modálisok, layoutok) + panelek: `HierarchyPanel`, `InspectorPanel`, `ProjectPanel`, `ConsolePanel`, `SceneViewPanel` (kamera, picking, gizmo). A panelek az `EditorContext`-en át osztoznak az állapoton; minden jelenet-módosítás az undo-vermen át megy. A Scene nézet a `ViewRequest`-tel kéri a render-t, a render a UI felépítése után, ugyanabban a command listben fut.
Layoutok: ImGui ini-k a `%APPDATA%\SzEngineNext\Layouts` mappában; „Default (reset)” a DockBuilderrel építi újra az alapelrendezést.
