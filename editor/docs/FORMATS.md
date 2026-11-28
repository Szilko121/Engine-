# Fájlformátumok (F1)

Minden formátum UTF-8 JSON, és tartalmaz `format` + `version` mezőt. Írás: atomikus (`<fájl>.tmp` → átnevezés). Olvasás: szigorú validáció, érthető hibaüzenet sor:oszlop pozícióval (JSON-hiba) vagy objektum-azonosítóval.
Kompatibilitási stratégia: **régebbi verziót olvasunk, újabbat elutasítunk** („a jelenet újabb a támogatottnál”), hiányzó property → alapérték, ismeretlen property/komponens → **figyelmeztetés** (a Console-on), nem néma elvesztés. *Megjegyzés:* ismeretlen komponens a betöltéskor eldobódik (a következő mentés ezt véglegesíti) – ezért a figyelmeztetés fontos.

## `.szproj` (v1)
```json
{ "format": "szproj", "version": 1, "name": "My Project", "engineVersion": "0.1.0" }
```
Projektmappa: `Assets/`, `Packages/`, `ProjectSettings/`, `Library/` (gyorsítótár, törölhető), `<Név>.szproj`.

## `.szscene` (v1)
```json
{ "format": "szscene", "version": 1, "name": "SampleScene",
  "objects": [
    { "id": 1, "name": "Main Camera", "active": true, "tag": "MainCamera", "layer": 0,
      "components": [ { "type": "Transform", "enabled": true, "props": { "position": [0,1,-10], "rotation": [0,0,0], "scale": [1,1,1] } },
                      { "type": "Camera", "enabled": true, "props": { "fov": 60, "nearClip": 0.1, "farClip": 1000, "orthographic": false, "orthoSize": 5 } } ] },
    { "id": 2, "parent": 1, "name": "Child", "hidden": true, "locked": true, "components": [ ... ] } ] }
```
* Az objektumok **előrendben** (szülő előbb) szerepelnek; a testvérek sorrendje a lista sorrendje. `parent` hiányzik a gyökereknél.
* `id` ≥ 1, egyedi; a betöltés ellenőrzi: duplikált id, hiányzó szülő, szülői kör, érvénytelen szerkezet → a **teljes betöltés elutasítva**, az éppen nyitott jelenet érintetlen marad.
* Enum-ok névvel mentődnek (átrendezés-biztos), `Color` = `[r,g,b,a]`, sRGB szerkesztő-szín (a shader alakítja lineárissá), vektorok tömbök.
* `hidden`/`locked` csak szerkesztői jelölő (Scene nézet láthatóság / kijelölhetőség), csak ha igaz.
* Ismert korlát: az id-k JSON számként (double) tárolódnak → 2^53 fölött nem pontosak (a számláló 1-ről indul, gyakorlatilag nem érhető el).

## `<asset>.meta` (v1)
```json
{ "format": "szmeta", "version": 1, "guid": "32 hexa karakter", "type": "Texture" }
```
A GUID az asset azonossága. Hibás vagy hiányzó `.meta` → újragenerálás (naplózva); duplikált GUID → az újabb példány új GUID-ot kap.

## Még nincs (későbbi szakaszok)
`.szprefab`, `.szmat`, `.szmesh`, `.sztex`, `.szshader`, `.szpak`, `.szmanifest` – F2/F8. Nincs hozzájuk üres „kiterjesztés-átnevezés”: amíg nincs feldolgozó, nem is hozunk létre ilyen fájlt.
