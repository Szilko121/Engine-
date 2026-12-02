import tempfile
import unittest
from pathlib import Path
from PIL import Image
import ImportPBRMaterial as pbr


class ImportTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.proj = self.root / "Game project"
        (self.proj / "Assets").mkdir(parents=True)
        self.src = self.root / "Stone"
        self.src.mkdir()
        self.save("Stone_4K_BaseColor.png", (111, 130, 170, 127))

    def save(self, name, pixel, size=(2, 2)):
        mode = {4:"RGBA",3:"RGB"}.get(len(pixel),"L")
        path = self.src / name
        Image.new(mode, size, pixel if mode != "L" else pixel[0]).save(path)
        return path

    def run_import(self, *args):
        opts = pbr.parser().parse_args([str(self.src), "--project", str(self.proj), *map(str,args)])
        return pbr.process(opts)[0]

    def test_packed_hdrp_and_normal_dx(self):
        self.save("Stone_Normal_DX_4K.png", (122, 70, 235))
        mask = self.save("Stone_Mask.png", (210, 192, 7, 60))
        result = self.run_import("--layout", "unity-hdrp", "--packed-map", mask, "--alpha-cutoff", ".35")
        self.assertEqual(Image.open(result / "normal.png").getpixel((0,0)), (122,185,235))
        for kind, value in (("roughness",195),("metallic",210),("occlusion",192)):
            self.assertEqual(Image.open(result / (kind + ".png")).getpixel((0,0)), value)
        self.assertIn('0.35 0 2 1', (result / "Stone.mat").read_text())

    def test_orm_and_explicit_image_override(self):
        mask = self.save("Packed.png", (80, 120, 200))
        map_ = self.save("custom.png", (63,))
        result = self.run_import("--layout", "orm", "--packed-map", mask, "--roughness", map_)
        for kind, value in (("roughness",63),("metallic",200),("occlusion",80)):
            self.assertEqual(Image.open(result / (kind + ".png")).getpixel((0,0)), value)

    def test_no_overwrite(self):
        saved = self.run_import()
        with self.assertRaises(FileExistsError):
            self.run_import()
        self.assertTrue((saved / "Stone.mat").exists())

    def test_invalid_mask_rolls_back(self):
        mask = self.save("Stone_Mask.png", (210,192,7))
        with self.assertRaisesRegex(ValueError, "original A channel"):
            self.run_import("--layout", "unity-hdrp", "--packed-map", mask)
        self.assertFalse((self.proj / "Assets" / "Materials" / "Stone").exists())

    def test_ambiguous_names_rejected(self):
        self.save("Stone_Albedo.png", (1,2,3))
        with self.assertRaisesRegex(ValueError, "Multiple albedo"):
            self.run_import()

    def test_preserves_alpha_and_downsizes(self):
        albedo = self.save("big.png", (123,32,55,80), (1200,600))
        folder = self.run_import("--albedo", albedo, "--max-size", 1024, "--alpha-cutoff", ".2")
        out = Image.open(folder / "albedo.png")
        self.assertEqual(out.size, (1024,512))
        self.assertEqual(out.getpixel((0,0))[3], 80)
        self.assertTrue(all(abs(a-b) <= 1 for a,b in zip(out.getpixel((0,0))[:3], (123,32,55))))


if __name__ == "__main__":
    unittest.main()
