"""Paint demo for Aztek: a box presses a sphere whose left half has its bulge
painted to 0, so only the right half bulges.

Run it in Aztek (or Maya) with the plug-in loaded (Script Editor, Python tab):

    exec(open("C:/repos/ny_collisionDeformer/cpp/examples/demo_paint_aztek.py").read())
    build()
    playblast("C:/temp/paint")   # optional: PNG frames for docs/

build() replaces the current scene. The bulge map is set per vertex here, as
painting it with Collision Deformer > Paint Bulge Weights would.
"""
import maya.cmds as cmds
import maya.mel as mel

START, END = 1, 100


def _shader(name, color):
    sh = cmds.shadingNode("lambert", asShader=True, name=name)
    cmds.setAttr(sh + ".color", *color, type="double3")
    sg = cmds.sets(renderable=True, noSurfaceShader=True, empty=True, name=name + "SG")
    cmds.connectAttr(sh + ".outColor", sg + ".surfaceShader")
    return sg


def build():
    cmds.file(new=True, force=True)
    if not cmds.pluginInfo("nyCollisionDeformer", q=True, loaded=True):
        cmds.loadPlugin("nyCollisionDeformer")
    if not mel.eval("exists nyCollision_create"):
        mel.eval('source "nyCollision_procs.mel"')
    cmds.playbackOptions(minTime=START, maxTime=END, animationStartTime=START, animationEndTime=END)

    ball = cmds.polySphere(name="softBall", radius=1, subdivisionsX=48, subdivisionsY=48)[0]
    # Low-poly collider: Aztek tests every triangle of it.
    # Thick, so points pressed in stay nearer its bottom than its top.
    box = cmds.polyCube(name="press", width=3.2, height=2.0, depth=3.2)[0]
    cmds.sets(ball, edit=True, forceElement=_shader("ballMat", (0.45, 0.7, 0.45)))
    cmds.sets(box, edit=True, forceElement=_shader("pressMat", (0.3, 0.3, 0.36)))

    for frame, y in ((START, 2.3), (35, 1.45), (65, 1.45), (END, 2.3)):
        cmds.setKeyframe(box, attribute="translateY", time=frame, value=y)

    cmds.select(box, ball)
    deformer = mel.eval("nyCollision_create()")
    cmds.setAttr(deformer + ".bulgeStrength", 0.6)
    cmds.setAttr(deformer + ".bulgeDistance", 1.2)
    cmds.setAttr(deformer + ".bulgeAlongCollider", 0.3)  # partly sideways, not into the press
    cmds.setAttr(deformer + ".preserveVolume", 0.5)
    cmds.setAttr(deformer + ".smoothIterations", 3)
    cmds.setAttr(deformer + ".smoothMode", 1)            # Taubin

    # The painted map: no bulge on the left half, blended across the middle as
    # a soft brush would leave it.
    points = cmds.xform(ball + ".vtx[*]", q=True, objectSpace=True, translation=True)
    for v in range(len(points) // 3):
        weight = min(1.0, max(0.0, (points[v * 3] + 0.4) / 0.8))
        cmds.setAttr("%s.bulgeWeightList[0].bulgeWeights[%d]" % (deformer, v), weight)

    cmds.currentTime(50)
    cmds.select(clear=True)
    return deformer


def playblast(path):
    """Frames path.####.png from a front camera, at the viewport's size: Aztek
    stretches a playblast to a size of another shape instead of reframing it."""
    cam = cmds.camera(name="demoCam", focalLength=50)[0]
    cmds.xform(cam, worldSpace=True, translation=(0.0, 1.0, 9.0))
    cmds.viewLookAt(cam, position=(0, 0.45, 0))
    panel = cmds.getPanel(withFocus=True)
    if cmds.getPanel(typeOf=panel) != "modelPanel":
        panel = cmds.getPanel(type="modelPanel")[0]
    cmds.modelPanel(panel, edit=True, camera=cam)
    cmds.modelEditor(panel, edit=True, grid=False, displayAppearance="smoothShaded",
                     displayLights="default", headsUpDisplay=False, selectionHiliteDisplay=False,
                     manipulators=False)
    if cmds.about(application=True) == "aztek":
        cmds.viewManip(visible=False)  # Aztek draws its view cube in playblasts
    return cmds.playblast(filename=path, format="image", compression="png", startTime=START,
                          endTime=END, percent=100, viewer=False,
                          showOrnaments=False, offScreen=True, forceOverwrite=True)
