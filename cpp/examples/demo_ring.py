"""Ring demo: a torus slides down a soft tube and squeezes it.

Shows Precise collision mode (a concave collider) and Preserve Volume. Run it
in a Maya session with the plug-in loaded (Script Editor, Python tab):

    exec(open("C:/repos/ny_collisionDeformer/cpp/examples/demo_ring.py").read())
    build()
    playblast("C:/temp/ring")   # optional: PNG frames for docs/

build() replaces the current scene.
"""
import maya.cmds as cmds
import maya.mel as mel

START, END = 1, 120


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

    tube = cmds.polyCylinder(name="softTube", radius=1, height=8, subdivisionsX=64,
                             subdivisionsY=80, subdivisionsZ=4)[0]
    ring = cmds.polyTorus(name="ring", radius=1.25, sectionRadius=0.45, subdivisionsX=64,
                          subdivisionsY=24)[0]
    cmds.sets(tube, edit=True, forceElement=_shader("tubeMat", (0.85, 0.45, 0.35)))
    cmds.sets(ring, edit=True, forceElement=_shader("ringMat", (0.25, 0.3, 0.38)))

    # Down the tube, tightening as it goes, then loosening at the bottom.
    for frame, y, scale in ((START, 4.8, 1.05), (20, 2.5, 1.0), (60, 0.0, 0.82),
                            (100, -2.5, 0.82), (END, -4.8, 1.05)):
        cmds.setKeyframe(ring, attribute="translateY", time=frame, value=y)
        for axis in "XYZ":
            cmds.setKeyframe(ring, attribute="scale" + axis, time=frame, value=scale)

    cmds.select(ring, tube)
    deformer = mel.eval("nyCollision_create()")
    cmds.setAttr(deformer + ".collisionMode", 1)       # Precise: the ring is concave
    cmds.setAttr(deformer + ".collisionOffset", 0.05)
    cmds.setAttr(deformer + ".bulgeStrength", 0.4)
    cmds.setAttr(deformer + ".bulgeDistance", 0.7)
    cmds.setAttr(deformer + ".preserveVolume", 0.3)
    cmds.currentTime(60)
    cmds.select(clear=True)
    return deformer


def playblast(path, width=480, height=600):
    """Frames path.####.png from a side camera."""
    cam = cmds.camera(name="demoCam", focalLength=50)[0]
    cmds.setAttr(cam + ".filmFit", 2)  # vertical: the tube fills the height
    cmds.xform(cam, worldSpace=True, translation=(12.5, 6.0, 21.5))
    cmds.viewLookAt(cam, position=(0, 0, 0))
    panel = cmds.getPanel(withFocus=True)
    if cmds.getPanel(typeOf=panel) != "modelPanel":
        panel = cmds.getPanel(type="modelPanel")[0]
    cmds.modelPanel(panel, edit=True, camera=cam)
    cmds.modelEditor(panel, edit=True, grid=False, displayAppearance="smoothShaded",
                     displayLights="default", headsUpDisplay=False, selectionHiliteDisplay=False,
                     manipulators=False)
    cmds.setAttr(cam + ".displayGateMask", False)
    return cmds.playblast(filename=path, format="image", compression="png", startTime=START,
                          endTime=END, widthHeight=(width, height), percent=100, viewer=False,
                          showOrnaments=False, offScreen=True, forceOverwrite=True)
