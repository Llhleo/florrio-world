import math
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.mobs.hitbox_calibration import collision_changes, read_mobs, ray_reach


class CalibrationTest(unittest.TestCase):
    def test_exact_axis_aligned_capsule_ray(self):
        capsule = [[-.25, 0, .25, 0, .5]]
        self.assertAlmostEqual(ray_reach(capsule, 0, .125), .875)
        self.assertAlmostEqual(ray_reach(capsule, math.pi / 2, .125), .625)

    def test_ray_hits_outside_tip_but_misses_angular_gaps(self):
        parts = read_mobs()
        leafbug = parts[43]["parts"]
        self.assertGreater(ray_reach(leafbug, 0, 0), 1.35)
        self.assertLess(ray_reach(leafbug, math.pi / 2, 0), .8)
        starfish = parts[29]["parts"]
        self.assertGreater(ray_reach(starfish, 0, 0), 1.67)
        self.assertLess(ray_reach(starfish, math.pi / 5, 0), .65)

    def test_new_square_and_assembler_have_different_calibration(self):
        parts = read_mobs()
        square, assembler = parts[18]["parts"], parts[75]["parts"]
        self.assertAlmostEqual(ray_reach(square, 0, 0), .91334, places=5)
        self.assertAlmostEqual(ray_reach(assembler, 0, 0), .90002, places=5)
        self.assertGreater(ray_reach(square, math.pi / 4, 0), 1.19)
        self.assertGreater(ray_reach(assembler, math.pi / 4, 0), 1.18)

    def test_tileset_art_and_geometry_changes_are_separate(self):
        tile = {"id": 1, "image": "old.svg", "objectgroup": {"objects": [{"x": 0}]}}
        new_art = dict(tile, image="new.svg")
        new_collision = dict(new_art, objectgroup={"objects": [{"x": 1}]})
        wrap = lambda value: {"tiles": [value]}
        self.assertEqual(collision_changes(wrap(tile), wrap(new_art)),
                         {"imageOnlyIds": [1], "nonImageChangedIds": [],
                          "collisionObjectChangedIds": [], "otherKeys": []})
        self.assertEqual(collision_changes(wrap(tile), wrap(new_collision)),
                         {"imageOnlyIds": [], "nonImageChangedIds": [1],
                          "collisionObjectChangedIds": [1], "otherKeys": []})


if __name__ == "__main__":
    unittest.main()
