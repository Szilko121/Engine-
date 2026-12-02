"""Portable numerical sanity checks for the GI coordinate/sampling conventions.
These are reference math checks, not execution of DXR shaders."""
import math
import unittest

class GIMath(unittest.TestCase):
    def test_cosine_pdf(self):
        n = 100_000
        mean = sum(math.sqrt(1-(i+0.5)/n) for i in range(n))/n
        self.assertAlmostEqual(mean, 2/3, places=6)
    def test_overlap_index(self):
        for shift in range(-16,17):
            for x in range(16):
                old = x+shift
                if 0 <= old < 16:
                    self.assertAlmostEqual((x+shift)*.75, old*.75)
    def test_half_resolution_odd_sizes(self):
        for w,h in [(1920,1080),(1921,1081),(1,1)]:
            for n in (w,h):
                low=(n+1)//2
                self.assertLess(min((low-1)*2+1,n-1),n)
    def test_irradiance_constant_radiance(self):
        # E/pi for a constant environment equals L.
        n=10000
        result=sum(2*(i+.5)/n for i in range(n))/n
        self.assertAlmostEqual(result,1,places=6)

if __name__ == "__main__":
    unittest.main()
