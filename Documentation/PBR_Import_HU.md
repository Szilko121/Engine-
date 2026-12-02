# PBR-anyag importálása a SzEngine-be

A parancssori importáló egy textúrázott PBR-anyagot hoz létre egy SzEngine-projektben. A már meglévő anyagokat nem írja felül. A motor saját, szerkeszthető .mat fájlja belső formátum marad: a külső textúrák átalakítását a segéd végzi.

## Használat Windows alatt

A projekt munkakönyvtárából, Python 3.10+ és Pillow használatával:

    py -m pip install Pillow
    py tools/ImportPBRMaterial.py "D:\Letöltések\Vakolat_4K" --project "Projects/My Project" --name "Fab Vakolat"

Az eredmény: Assets/Materials/Fab Vakolat/Fab Vakolat.mat és a hozzá tartozó PNG-k. Nyisd meg vagy frissítsd a projektet, keresd meg az új anyagot, és rendeld a Mesh Rendererhez. Ez nem új editor-menüpont.

A BaseColor/Albedo kötelező. Az eszköz a fájlnév végén keresi az Albedo, Normal, Roughness, Smoothness, Metallic és AO neveket (a 4K/8K jelöléseket átugorja). Ha két map illeszkedik, megáll: válassz a megfelelő kapcsolóval, például --normal vagy --albedo. A DirectX-ként megjelölt normálnál megfordítja a zöld csatornát; a névtől függetlenül --normal-convention dx vagy gl adható meg. A szín sRGB, a normál, roughness, metallic és AO adatmap. Az átlátszó kivágáshoz RGBA albedót és --alpha-cutoff 0.5 értéket adj meg. A --double-sided külön engedélyezi a kétoldali megjelenítést.

A csomagolt textúrát egyértelműen kell megjelölni:

    py tools/ImportPBRMaterial.py "D:\Letöltések\Vakolat_4K" --project "Projects/My Project" --packed-map "D:\Letöltések\Vakolat_4K\Vakolat_ORM.png" --layout orm

- **orm:** R = AO, G = roughness, B = metallic (tipikus glTF/Megascans elrendezés, csak ha a csomag ezt használja).
- **unity-hdrp:** R = metallic, G = AO, A = smoothness, amit a segéd roughnessre fordít. A B részletmaszk nem kerül át.
- **unity-metallic-gloss:** R = metallic, A = smoothness. Külön AO fájl adható meg.

A különálló map elsőbbséget élvez a csomagolt map csatornájával szemben. Ellenőrizd az eredeti asset csatornakiosztását a készítőnél.

## Határok

- Az importáló textúrákat fogad, nem Unity .mat/Shader Graph, Blender .blend, Unreal .uasset, GLB/glTF vagy FBX fájlokat. A külső anyag hálóját előbb képtérképekre kell kiexportálni vagy sütni.
- 8K bemenetet a segéd 4K-ra méretez: ezen a motorágon a különálló anyagtextúrák feldolgozása 4096-nál áll meg. Magát a forrásfájlt nem módosítja. Az eredmény 8 bit/csatorna.
- Normál-, roughness-, metallic- és AO-mappal az alapszín mellé metal/rough PBR-anyag készül. Tetszőleges shader, height/displacement, emissive map és transzmissziós gráf nem fordítható ezzel.
- A Fab/Unity/Blender anyag csak akkor használható tovább, ha a konkrét forrás licence ezt engedi.
- Ellenőrzés: szintetikus képekkel futtatott automatizált tesztek; a Windowsos DX12 szerkesztő végigpróbálása külön szükséges.
