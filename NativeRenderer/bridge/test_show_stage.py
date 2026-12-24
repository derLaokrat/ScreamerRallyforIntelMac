"""The stage of the menus: a camera the app accepts and poses for everything on it."""
import math
import unittest

import show_stage


class Stage(unittest.TestCase):
    def test_the_camera_looks_at_the_car(self):
        for low in (False, True):
            view = show_stage.camera(low)
            rows = [view["rotation"][n:n+3] for n in (0, 3, 6)]
            for a in range(3):
                for b in range(3):
                    self.assertAlmostEqual(sum(x*y for x, y in zip(rows[a], rows[b])), a == b)
            # The app negates the matrix and wants a proper rotation then.
            (a, b, c), (d, e, f), (g, h, i) = rows
            self.assertAlmostEqual(-(a*(e*i-f*h)-b*(d*i-f*g)+c*(d*h-e*g)), 1)
            # What it looks at lies ahead, right of the middle, and nothing of the car is cut off.
            to = [0-view["position"][0], show_stage.TARGET-view["position"][1], 0-view["position"][2]]
            self.assertAlmostEqual(sum(x*y for x, y in zip(rows[2], to)), math.hypot(*to), places=3)
            self.assertTrue(320 < view["projection"]["cx"] < 480 and 240 < view["projection"]["cy"] < 300)

    def test_only_the_chosen_car_turns(self):
        still = [float(n) for n in range(9)]
        roster = [dict(id=name, model=n, position=[0, 0, 0], rotation=still, parts=[], address=5) for n, name in
                  enumerate(("show:0", "show:1", "table:0", "shadow:0"))]
        poses = {pose["id"]: pose for pose in show_stage.poses(roster, 1, 2.)}
        self.assertEqual(set(poses), {"show:1", "table:0", "shadow:0"})
        self.assertEqual(poses["table:0"]["rotation"], still)
        self.assertEqual(poses["show:1"]["rotation"], poses["shadow:0"]["rotation"])
        self.assertNotIn("address", poses["show:1"])
        turn = poses["show:1"]["rotation"]
        self.assertAlmostEqual(turn[0]**2+turn[2]**2, 1)


if __name__ == "__main__":
    unittest.main()
