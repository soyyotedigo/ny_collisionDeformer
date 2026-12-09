"""Regression test for nyCollisionDeformer, run with mayapy or Aztek.

    mayapy cpp/tests/regression.py <plug-in file> [--write]
    NYCOL_PLUGIN=<plug-in file> aztek --batch --script cpp/tests/regression.py

Builds a few small scenes, measures the deformed meshes and compares the
numbers with cpp/tests/regression_expected.json (regression_expected_aztek.json
in Aztek, whose numbers differ slightly: it deforms with face normals).
--write, or NYCOL_WRITE=1, stores the current numbers there instead: run it
once with a build known to be right. Aztek hands a script no arguments, so
there the plug-in comes from NYCOL_PLUGIN, and this folder from NYCOL_TESTS
(or cpp/tests below the current folder). Exits 1 when a number differs by
more than TOLERANCE (relative to its size, for the sums) or a scene fails.
"""
import json
import os
import sys

import maya.standalone

maya.standalone.initialize(name="python")

import maya.cmds as cmds  # noqa: E402  (needs maya.standalone first)
import maya.mel as mel  # noqa: E402

try:
    HERE = os.path.dirname(os.path.abspath(__file__))
except NameError:  # Aztek's --script runs it without __file__
    HERE = os.environ.get("NYCOL_TESTS") or os.path.join(os.getcwd(), "cpp", "tests")
HOST = cmds.about(application=True) if hasattr(cmds, "about") else "maya"
EXPECTED = os.path.join(HERE, "regression_expected_aztek.json" if HOST == "aztek"
                        else "regression_expected.json")
MEL = os.path.join(HERE, "..", "scripts", "nyCollision_procs.mel")
TOLERANCE = 1e-3
SKIPPED = "skipped"


def points(mesh):
    p = cmds.xform(mesh + ".vtx[*]", q=True, worldSpace=True, translation=True)
    return [(p[i], p[i + 1], p[i + 2]) for i in range(0, len(p), 3)]


def shape_of(mesh, below=None):
    """Highest and lowest point, widest radius around Y, and the mean radius
    and height: enough to see a change anywhere on the mesh. Means, not sums,
    so rounding on another processor stays below the tolerance."""
    pts = points(mesh)
    radii = [(x * x + z * z) ** 0.5 for x, y, z in pts if below is None or y < below]
    return {
        "maxY": max(y for _, y, _ in pts),
        "minY": min(y for _, y, _ in pts),
        "maxR": max(radii),
        "meanR": sum(radii) / len(radii),
        "meanY": sum(y for _, y, _ in pts) / len(pts),
    }


def weights_settable(deformer, index):
    """Whether this host applies a weightList value set on a plug-in deformer
    (Aztek 2.2994 does not: its weights reach only built-in deformers)."""
    plug = "%s.weightList[0].weights[%d]" % (deformer, index)
    try:
        cmds.setAttr(plug, 0.25)
        applied = abs(cmds.getAttr(plug) - 0.25) < 1e-6
        cmds.setAttr(plug, 1.0)
        return applied
    except Exception:
        return False


def new_scene():
    cmds.file(new=True, force=True)


def create(collider, target):
    cmds.select(collider, target)
    return mel.eval("nyCollision_create()")


def scene_box_on_sphere():
    """A box pressing a sphere, then each setting turned on in turn."""
    new_scene()
    ball = cmds.polySphere(name="ball", radius=1, subdivisionsX=40, subdivisionsY=40)[0]
    box = cmds.polyCube(name="wall", width=2, height=2, depth=2)[0]
    cmds.move(0, 1.8, 0, box)
    d = create(box, ball)
    out = {"plain": shape_of(ball)}
    for label, attr, value in (
            ("bulge", "bulgeStrength", 2.0),
            ("bulgeDistance", "bulgeDistance", 0.6),
            ("bulgeAlong", "bulgeAlongCollider", 1.0),
            ("volume", "preserveVolume", 1.0),
            ("precise", "collisionMode", 1),
            ("offset", "collisionOffset", 0.1),
            ("smooth", "smoothIterations", 3),
            ("taubin", "smoothMode", 1)):
        cmds.setAttr(d + "." + attr, value)
        out[label] = shape_of(ball)
    # The bulge ramp: a new curve must be picked up.
    ids = cmds.getAttr(d + ".bulgeRamp", multiIndices=True)
    cmds.setAttr("%s.bulgeRamp[%d].bulgeRamp_FloatValue" % (d, ids[1]), 0.2)
    out["rampValue"] = shape_of(ball)
    cmds.setAttr("%s.bulgeRamp[%d].bulgeRamp_Position" % (d, ids[1]), 0.7)
    out["rampPosition"] = shape_of(ball)
    cmds.setAttr(box + ".translateY", 1.6)
    out["moved"] = shape_of(ball)
    cmds.setAttr(d + ".envelope", 0.5)
    out["envelope"] = shape_of(ball)
    return out


def scene_painted_maps():
    """Weights, bulge and smooth maps set per point, as painting would."""
    new_scene()
    ball = cmds.polySphere(name="ball", radius=1, subdivisionsX=32, subdivisionsY=32)[0]
    box = cmds.polyCube(name="press", width=3, height=2, depth=3)[0]
    cmds.move(0, 1.5, 0, box)
    d = create(box, ball)
    cmds.setAttr(d + ".bulgeStrength", 1.0)
    cmds.setAttr(d + ".bulgeDistance", 0.8)
    cmds.setAttr(d + ".smoothIterations", 2)
    rest = cmds.xform(ball + ".vtx[*]", q=True, objectSpace=True, translation=True)
    out = {"unpainted": shape_of(ball)}
    for label, attr in (("bulgeMap", "bulgeWeightList[0].bulgeWeights"),
                        ("smoothMap", "smoothWeightList[0].smoothWeights"),
                        ("weightsMap", "weightList[0].weights")):
        if label == "weightsMap" and not weights_settable(d, 0):
            out[label] = {SKIPPED: "%s %s does not apply weightList values to a plug-in deformer"
                                   % (HOST, cmds.about(version=True))}
            continue
        for v in range(len(rest) // 3):
            cmds.setAttr("%s.%s[%d]" % (d, attr, v), 0.0 if rest[v * 3] < 0 else 1.0)
        out[label] = shape_of(ball)
    return out


def scene_ring_on_tube():
    """A torus squeezing a tube: a concave collider, in both modes."""
    new_scene()
    tube = cmds.polyCylinder(name="tube", radius=1, height=6, subdivisionsX=48,
                             subdivisionsY=48)[0]
    ring = cmds.polyTorus(name="ring", radius=1.25, sectionRadius=0.45, subdivisionsX=48,
                          subdivisionsY=16)[0]
    cmds.scale(0.82, 0.82, 0.82, ring)
    d = create(ring, tube)
    cmds.setAttr(d + ".preserveVolume", 0.5)
    out = {"fast": shape_of(tube, below=2.9)}
    cmds.setAttr(d + ".collisionMode", 1)
    out["precise"] = shape_of(tube, below=2.9)
    return out


def scene_two_colliders():
    """Two colliders, one disabled, then one at half strength."""
    new_scene()
    ball = cmds.polySphere(name="ball", radius=1, subdivisionsX=32, subdivisionsY=32)[0]
    top = cmds.polyCube(name="top", width=2, height=2, depth=2)[0]
    side = cmds.polyCube(name="side", width=2, height=2, depth=2)[0]
    cmds.move(0, 1.7, 0, top)
    cmds.move(1.7, 0, 0, side)
    d = create(top, ball)
    cmds.select(side, ball)
    mel.eval("nyCollision_add()")
    out = {"both": shape_of(ball)}
    cmds.setAttr(d + ".colliderEnable[1]", False)
    out["sideOff"] = shape_of(ball)
    cmds.setAttr(d + ".colliderEnable[1]", True)
    cmds.setAttr(d + ".colliderStrength[1]", 0.5)
    out["sideHalf"] = shape_of(ball)
    return out


def scene_recovery():
    """Elasticity: a dent eases back over frames after the collider leaves."""
    new_scene()
    ball = cmds.polySphere(name="ball", radius=1, subdivisionsX=32, subdivisionsY=32)[0]
    box = cmds.polyCube(name="press", width=2, height=2, depth=2)[0]
    for frame, y in ((1, 1.7), (5, 1.7), (6, 3.0)):
        cmds.setKeyframe(box, attribute="translateY", time=frame, value=y)
    d = create(box, ball)
    cmds.setAttr(d + ".recovery", 0.3)
    out = {}
    for frame in range(1, 11):
        cmds.currentTime(frame)
        out["frame%02d" % frame] = shape_of(ball)
    return out


SCENES = (scene_box_on_sphere, scene_painted_maps, scene_ring_on_tube, scene_two_colliders,
          scene_recovery)


def run(plugin):
    cmds.loadPlugin(plugin)
    if not mel.eval("exists nyCollision_create"):
        mel.eval('source "%s"' % MEL.replace("\\", "/"))
    results = {"version": cmds.pluginInfo("nyCollisionDeformer", q=True, version=True)}
    for scene in SCENES:
        results[scene.__name__] = scene()
    return results


def compare(expected, got, path=""):
    problems = []
    if isinstance(got, dict) and SKIPPED in got:
        print("SKIP %s: %s" % (path[:-1], got[SKIPPED]))
    elif isinstance(expected, dict):
        for key, value in expected.items():
            if key not in got:
                problems.append("%s%s: missing" % (path, key))
            else:
                problems += compare(value, got[key], path + key + ".")
    elif isinstance(expected, float):
        if abs(expected - got) > TOLERANCE * max(1.0, abs(expected)):
            problems.append("%s %.5f, expected %.5f" % (path[:-1], got, expected))
    return problems


def main():
    args = [a for a in sys.argv[1:] if a and not a.startswith("--")]
    plugin = args[0] if args else os.environ.get("NYCOL_PLUGIN")
    if not plugin:
        print(__doc__)
        return 2
    results = run(plugin)
    if "--write" in sys.argv or os.environ.get("NYCOL_WRITE") == "1":
        with open(EXPECTED, "w") as f:
            json.dump(results, f, indent=1, sort_keys=True)
            f.write("\n")
        print("wrote %s" % EXPECTED)
        return 0
    with open(EXPECTED) as f:
        expected = json.load(f)
    expected.pop("version", None)
    problems = compare(expected, results)
    print("nyCollisionDeformer %s, %s %s: %d values checked"
          % (results["version"], HOST, cmds.about(version=True), count(expected)))
    for p in problems:
        print("DIFF " + p)
    print("FAILED" if problems else "OK")
    return 1 if problems else 0


def count(tree):
    if isinstance(tree, dict):
        return sum(count(v) for v in tree.values())
    return 1


if __name__ == "__main__":
    code = 1
    try:
        code = main()
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        maya.standalone.uninitialize()
    sys.stdout.flush()
    os._exit(code)
