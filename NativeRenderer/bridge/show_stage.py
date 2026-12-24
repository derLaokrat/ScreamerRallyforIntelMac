"""Where the car of a menu stands, how it turns and who looks at it."""
import math

DISTANCE, HEIGHT, TARGET = 2450., 560., 130.
LENS = 1.36*480         # longer than in the race, which makes the car look like a photograph
START, TURN = math.radians(215), .42            # from the front, a little from the side; radians a second


def camera(low=False):
    """The car stands right of the middle, and higher where the page needs the bottom of the screen."""
    pitch = -math.atan2(HEIGHT-TARGET, DISTANCE)
    forward, right = (0., math.sin(pitch), -math.cos(pitch)), (1., 0., 0.)
    up = (right[1]*forward[2]-right[2]*forward[1], right[2]*forward[0]-right[0]*forward[2], right[0]*forward[1]-right[1]*forward[0])
    # The app keeps the height and extends 4:3 to the sides, so this is a share of 16:9.
    across, down = .63, .535 if low else .585
    return {"position": [0., HEIGHT, DISTANCE], "rotation": [*[-v for v in right], *[-v for v in up], *forward],
            "projection": {"width": 640, "height": 480, "fx": LENS, "fy": LENS, "cx": 320+(across-.5)*480*16/9, "cy": down*480, "near": 128.}}


def poses(roster, car, seconds):
    """The chosen car with its shadow, and the turntable, which does not turn."""
    angle = START + TURN*seconds
    turned = [math.cos(angle), 0., math.sin(angle), 0., 1., 0., -math.sin(angle), 0., math.cos(angle)]
    keys = ("id", "name", "model", "position", "parts", "animation", "effect")
    return [{**{key: item[key] for key in keys if key in item}, "rotation": item["rotation"] if item["id"] == "table:0" else turned}
            for item in roster if item["id"] in (f"show:{car}", "table:0", "shadow:0")]
