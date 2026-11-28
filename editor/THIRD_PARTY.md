# Harmadik féltől származó komponensek

| Komponens | Verzió (rögzítve) | Licenc | Hol |
|---|---|---|---|
| Dear ImGui (docking branch) | `v1.91.9-docking` (`cmake/SzDependencies.cmake`) | MIT | CMake FetchContent, csak a Windows editorhoz |
| D3D12 Memory Allocator | `v2.0.1` | MIT | CMake FetchContent, `SzRHI` |
| DirectX Shader Compiler | a `SZ_DXC_DIR` mappában lévő `dxcompiler.dll` + `dxil.dll` (ajánlott: Microsoft DXC release) | LLVM/NCSA (Apache-2.0 w/ LLVM exceptions a legújabb kiadásoknál) | futásidőben betöltve, nem linkelve |
| Windows SDK (d3d12.h, dxgi, DirectXMath nem használt) | VS 2022 / SDK ≥ 10.0.19041 | Microsoft SDK feltételek | rendszer |

* A licenceket **az első konfigurálás után ellenőrizd** a letöltött forrásfákban (`build/vs2022/_deps/*/LICENSE*`); ez a lista a fejlesztéskor ismert állapotot rögzíti, jogi tanács nem.
* A címkék (tag) konvenció szerint változatlanok; szigorúbb reprodukálhatósághoz cseréld a `GIT_TAG` értékét a letöltött commit SHA-ra (`git -C build/vs2022/_deps/imgui-src rev-parse HEAD`).
* Nem használunk Unity/Unreal kódot, ikont, grafikát; az ikonok vektoros rajzok (`SzEditor/Icons.cpp`).
* A DX12 Agility SDK **még nincs integrálva** (a Windows SDK-s `d3d12.h`-t használjuk) – F-későbbi feladat.
