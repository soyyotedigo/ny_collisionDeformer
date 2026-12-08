"""Build the nyCollisionDeformer demo scene.

Run with mayapy (no Maya window needed), from the repository root:

    "C:/Program Files/Autodesk/Maya2027/bin/mayapy.exe" cpp/examples/build_demo.py

It writes cpp/examples/nyCollision_demo.ma: a soft sphere hit by an animated
ball (dent, bulge, slide, release with elastic recovery) and pressed by a box.
"""
import os
import sys

import maya.standalone

maya.standalone.initialize(name="python")

import maya.cmds as cmds  # noqa: E402  (needs maya.standalone first)
import maya.mel as mel  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
VERSION = cmds.about(version=True)
PLUGIN = os.path.join(HERE, "..", "maya%s" % VERSION, "plug-ins", "nyCollisionDeformer.mll")
OUTPUT = os.path.join(HERE, "nyCollision_demo.ma")


def key(node, attr, frames_values):
    for frame, value in frames_values:
        cmds.setKeyframe(node, attribute=attr, time=frame, value=value, inTangentType="auto",
                         outTangentType="auto")


def shader(name, color):
    material = cmds.shadingNode("lambert", asShader=True, name=name)
    cmds.setAttr(material + ".color", *color, type="double3")
    group = cmds.sets(renderable=True, noSurfaceShader=True, empty=True, name=name + "SG")
    cmds.connectAttr(material + ".outColor", group + ".surfaceShader")
    return group


def build():
    cmds.file(new=True, force=True)
    cmds.loadPlugin(os.path.normpath(PLUGIN))

    cmds.playbackOptions(minTime=1, maxTime=160, animationStartTime=1, animationEndTime=160)
    cmds.currentUnit(time="film")

    # The soft body: dense enough for a clean dent.
    soft = cmds.polySphere(name="softBody", radius=5, subdivisionsX=120, subdivisionsY=120,
                           constructionHistory=False)[0]

    # Ball: comes in from the right, sinks, slides up, leaves.
    ball = cmds.polySphere(name="colliderBall", radius=2, subdivisionsX=40, subdivisionsY=40,
                           constructionHistory=False)[0]
    key(ball, "translateX", [(1, 10.0), (30, 6.0), (60, 5.6), (95, 5.6), (120, 11.0)])
    key(ball, "translateY", [(1, -1.0), (60, -1.0), (95, 2.5)])

    # Box: presses down from the top in the middle of the shot.
    box = cmds.polyCube(name="colliderBox", width=3, height=1.5, depth=3,
                        constructionHistory=False)[0]
    cmds.setAttr(box + ".rotateY", 30)
    key(box, "translateY", [(1, 9.0), (50, 9.0), (80, 5.0), (110, 5.0), (140, 9.0)])

    # Deformer, through the same commands as the Deform menu.
    cmds.select(ball, soft, replace=True)
    deformer = mel.eval("nyCollision_create()")
    cmds.select(box, soft, replace=True)
    mel.eval("nyCollision_add()")
    deformer = cmds.rename(deformer, "softBody_collision")

    settings = {
        "bulgeDistance": 2.0,
        "bulgeStrength": 0.4,
        "preserveVolume": 1.0,
        "smoothMode": 1,          # Taubin, keeps volume
        "smoothIterations": 2,
        "collisionOffset": 0.05,
        "recovery": 0.12,         # dents ease back over ~20 frames
        "startFrame": 1,
    }
    for attr, value in settings.items():
        cmds.setAttr(deformer + "." + attr, value)

    cmds.sets(soft, edit=True, forceElement=shader("softBody_mat", (0.85, 0.45, 0.35)))
    cmds.sets(ball, edit=True, forceElement=shader("collider_mat", (0.25, 0.45, 0.85)))
    cmds.sets(box, edit=True, forceElement=shader("colliderBox_mat", (0.3, 0.75, 0.45)))
    # See the soft body through the colliders.
    for collider in (ball, box):
        cmds.setAttr(collider + ".overrideEnabled", 1)
        cmds.setAttr(collider + ".overrideShading", 0)

    cmds.setAttr("persp.translate", 22, 9, 22)
    cmds.setAttr("persp.rotate", -15, 45, 0)
    cmds.currentTime(1)
    cmds.select(clear=True)

    cmds.file(rename=OUTPUT)
    cmds.file(save=True, type="mayaAscii", force=True)
    return deformer


if __name__ == "__main__":
    try:
        node = build()
        print("saved %s (deformer %s, Maya %s)" % (OUTPUT, node, VERSION))
    finally:
        maya.standalone.uninitialize()
    sys.exit(0)
