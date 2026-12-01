# SzEngine Next – Renderer és Automotive Paint forráscsomag

Forrás: Szilko121/Engine-, feature/renderer2, 56a2cb92a75cd2e498a1093fef8136a6bf6d5b9a.
A csomag az eredeti Git blobokat és útvonalakat tartalmazza; a fejlesztési ág nincs módosítva.

Tartalom:
- shaders/ – natív HLSL/HLSLI, PBR, AgX, atmoszféra, GI, SSR, TAA, árnyék, víz.
- src/Renderer/ – DX12 pipeline, GPU erőforrások, RTXGI, geometria, render graph.
- src/Core/ és src/Scene/ – renderelés vezérlése, anyagok és jelenetek.
- editor/Engine/ – renderer, RHI, shaderfordítás, scene és kapcsolódó editor panelek.
- Projects/My Project/Assets/ – materialok, shaderforrások, BMW és világítási tesztjelenetek.
- assets/Materials/ – natív materialfájlok.
- Documentation/ és tools/ – fejlesztési leírások és validáció.

A csomag forráskód-áttekintéshez készült, nem önállóan fordítható teljes engine.
Nagy bináris textúrák, modellek, HDR környezetfájlok, build output, külső SDK-k és jelentések nem szerepelnek benne.
Az eredeti repository kell a teljes buildhez.
