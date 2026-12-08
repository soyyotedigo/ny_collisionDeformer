"""Open the demo scene in mayapy and report what the deformer does over time."""
import os

import maya.standalone

maya.standalone.initialize(name="python")

import maya.api.OpenMaya as om  # noqa: E402
import maya.cmds as cmds  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
PLUGIN = os.path.join(HERE, "..", "maya%s" % cmds.about(version=True), "plug-ins",
                      "nyCollisionDeformer.mll")


def mesh(shape):
    sel = om.MSelectionList()
    sel.add(shape)
    return om.MFnMesh(sel.getDagPath(0))


def volume(fn):
    points = fn.getPoints(om.MSpace.kObject)
    _, tris = fn.getTriangles()
    total = 0.0
    for t in range(0, len(tris), 3):
        a, b, c = (om.MVector(points[tris[t + i]]) for i in range(3))
        total += a * (b ^ c)
    return total / 6.0


try:
    cmds.loadPlugin(os.path.normpath(PLUGIN))
    cmds.file(os.path.join(HERE, "nyCollision_demo.ma"), open=True, force=True)
    shape = cmds.listRelatives("softBody", shapes=True, noIntermediate=True, fullPath=True)[0]
    orig = [s for s in cmds.listRelatives("softBody", shapes=True, fullPath=True)
            if cmds.getAttr(s + ".intermediateObject")][0]
    rest = mesh(orig).getPoints()
    rest_volume = volume(mesh(orig))
    print("deformer:", cmds.ls(type="nyCollisionDeformer"), "vertices:", len(rest))
    step = int(os.environ.get("DEMO_STEP", "1"))
    for frame in range(1, 161, step):
        cmds.currentTime(frame)
        fn = mesh(shape)
        out = fn.getPoints()  # evaluates the deformer at this frame, as playback does
        if frame % 10 and step == 1:
            continue
        move = max((o - r).length() for o, r in zip(out, rest))
        print("frame %3d  max move %.3f  volume %.2f%%" % (frame, move, 100.0 * volume(fn) / rest_volume))
finally:
    maya.standalone.uninitialize()
