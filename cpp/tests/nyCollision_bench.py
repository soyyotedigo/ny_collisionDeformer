"""Benchmark and sanity checks for nyCollisionDeformer.

Run inside Maya (it only creates and deletes nodes prefixed with ``nyBench_``):

    exec(open(r"<repo>/cpp/tests/nyCollision_bench.py").read())
    print(run(r"<repo>/cpp/maya2027/plug-ins/nyCollisionDeformer.mll"))

Set NYCOL_REPORT_DIR to an existing folder to also save each report there as JSON.
"""
import json
import os
import time

import maya.cmds as cmds
import maya.api.OpenMaya as om

PLUGIN = "nyCollisionDeformer"
PREFIX = "nyBench_"
REPORT_DIR = os.environ.get("NYCOL_REPORT_DIR", "")


def _cleanup():
    nodes = cmds.ls(PREFIX + "*")
    if nodes:
        cmds.delete(nodes)


def _points(shape):
    sel = om.MSelectionList()
    sel.add(shape)
    return om.MFnMesh(sel.getDagPath(0)).getPoints(om.MSpace.kObject)


COLLIDER_RADIUS = 2.0


def _build(subdiv, collider_subdiv):
    soft = cmds.polySphere(name=PREFIX + "soft", r=5, sx=subdiv, sy=subdiv, ch=False)[0]
    col = cmds.polySphere(name=PREFIX + "col", r=COLLIDER_RADIUS, sx=collider_subdiv,
                          sy=collider_subdiv, ch=False)[0]
    cmds.setAttr(col + ".translate", 6, 0.5, 0.3)
    soft_shape = cmds.listRelatives(soft, shapes=True, fullPath=True)[0]
    rest = _points(soft_shape)  # before the deformer exists
    deformer = cmds.deformer(soft, type=PLUGIN, name=PREFIX + "def")[0]
    col_shape = cmds.listRelatives(col, shapes=True, fullPath=True)[0]
    cmds.connectAttr(col_shape + ".worldMesh[0]", deformer + ".colliderList[0]")
    cmds.connectAttr(col + ".boundingBoxMin", deformer + ".boundingBoxList[0].boundingBoxMin")
    cmds.connectAttr(col + ".boundingBoxMax", deformer + ".boundingBoxList[0].boundingBoxMax")
    cmds.setAttr(deformer + ".bulgeDistance", 1.5)
    cmds.setAttr(deformer + ".bulgeStrength", 1.0)
    cmds.setAttr(deformer + ".smoothIterations", 2)
    soft_shape = cmds.listRelatives(soft, shapes=True, fullPath=True)[0]
    return soft_shape, col, deformer, rest


def _inside(points, center, margin):
    """Indices of points deeper than ``margin`` inside the (spherical) collider."""
    c = om.MPoint(center)
    return [i for i, p in enumerate(points) if p.distanceTo(c) < COLLIDER_RADIUS - margin]


def _evaluate(shape):
    # Querying a vertex forces the deformer chain to compute.
    cmds.xform(shape + ".vtx[0]", q=True, t=True, os=True)


def run(plugin_path=None, subdiv=200, collider_subdiv=60, frames=20, settings=None):
    # Maya can keep serving a previously loaded build of the same plugin, so
    # the version is reported to show which build actually ran.
    if not cmds.pluginInfo(PLUGIN, q=True, loaded=True):
        cmds.loadPlugin(plugin_path)
    _cleanup()
    report = {"plugin_version": cmds.pluginInfo(PLUGIN, q=True, version=True)}
    try:
        shape, col, deformer, rest = _build(subdiv, collider_subdiv)
        report["vertices"] = len(rest)
        for attr, value in (settings or {}).items():
            cmds.setAttr(deformer + "." + attr, value)

        # Timing: move the collider and force a deformer compute each step.
        _evaluate(shape)
        start = time.perf_counter()
        for i in range(frames):
            cmds.setAttr(col + ".translateX", 6.0 - 0.05 * i)
            _evaluate(shape)
        report["ms_per_eval"] = round((time.perf_counter() - start) * 1000.0 / frames, 2)

        # Collision only (no bulge, no smoothing, full weights): every vertex
        # that starts inside the collider must end up on or outside its surface.
        # The margin covers the faceted collider being smaller than a sphere.
        center = (5.5, 0.0, 0.0)
        cmds.setAttr(col + ".translate", *center)
        cmds.setAttr(deformer + ".smoothIterations", 0)
        cmds.setAttr(deformer + ".bulgeStrength", 0)
        out = _points(shape)
        report["inside_before"] = len(_inside(rest, center, 0.05))
        report["inside_after"] = len(_inside(out, center, 0.05))

        # Weights: paint 0 on the lower half. Those vertices must not move,
        # while the upper ones still collide.
        values = [0.0 if p.y < 0 else 1.0 for p in rest]
        cmds.setAttr("%s.weightList[0].weights[0:%d]" % (deformer, len(values) - 1),
                     *values, size=len(values))
        start = time.perf_counter()
        out = _points(shape)
        report["ms_weight_eval"] = round((time.perf_counter() - start) * 1000.0, 2)
        frozen = [i for i, p in enumerate(rest) if p.y < 0]
        free = [i for i, p in enumerate(rest) if p.y >= 0]
        report["weight0_vertices"] = len(frozen)
        report["weight0_vertices_that_moved"] = sum(
            1 for i in frozen if (out[i] - rest[i]).length() > 1e-5)
        report["weight1_vertices_that_moved"] = sum(
            1 for i in free if (out[i] - rest[i]).length() > 1e-5)
        report["weight1_inside_after"] = len(
            [i for i in _inside(out, center, 0.05) if rest[i].y >= 0])
    finally:
        _cleanup()
        cmds.flushUndo()
    # Also saved to disk: long runs can outlive the caller that waits for them.
    out_dir = REPORT_DIR
    if out_dir and os.path.isdir(out_dir):
        name = "bench_v%s_%dv.json" % (report["plugin_version"], report.get("vertices", 0))
        with open(os.path.join(out_dir, name), "w") as handle:
            json.dump(report, handle, indent=2)
    return report


def snapshot(path, subdiv=80, collider_subdiv=40):
    """Save the deformed points of a fixed pose (bulge and smoothing on) to
    ``path``, to compare two builds of the plug-in."""
    cmds.select(clear=True)
    _cleanup()
    try:
        shape, col, deformer, rest = _build(subdiv, collider_subdiv)
        cmds.setAttr(col + ".translate", 5.4, 0.7, -0.4)
        cmds.setAttr(col + ".rotate", 20, 35, 10)
        cmds.setAttr(col + ".scale", 1.2, 0.8, 1.0)
        points = [(p.x, p.y, p.z) for p in _points(shape)]
    finally:
        cmds.select(clear=True)
        _cleanup()
        cmds.flushUndo()
    with open(path, "w") as handle:
        json.dump({"version": cmds.pluginInfo(PLUGIN, q=True, version=True), "points": points}, handle)
    return len(points)


def compare(path_a, path_b):
    """Largest point difference between two snapshots."""
    with open(path_a) as handle:
        a = json.load(handle)
    with open(path_b) as handle:
        b = json.load(handle)
    worst = max(max(abs(x - y) for x, y in zip(pa, pb)) for pa, pb in zip(a["points"], b["points"]))
    return {"a": a["version"], "b": b["version"], "max_difference": worst}


def _volume(shape):
    sel = om.MSelectionList()
    sel.add(shape)
    mesh = om.MFnMesh(sel.getDagPath(0))
    points = mesh.getPoints(om.MSpace.kObject)
    _, tri_verts = mesh.getTriangles()
    total = 0.0
    for t in range(0, len(tri_verts), 3):
        a = om.MVector(points[tri_verts[t]])
        b = om.MVector(points[tri_verts[t + 1]])
        c = om.MVector(points[tri_verts[t + 2]])
        total += a * (b ^ c)
    return total / 6.0


def _max_move(a, b):
    return max((pa - pb).length() for pa, pb in zip(a, b))


def features(subdiv=80, collider_subdiv=40, center=(6.5, 0.0, 0.0)):
    """Check every 3.0 feature on a sphere pushed by a smaller sphere."""
    cmds.select(clear=True)
    _cleanup()
    report = {}
    original_time = cmds.currentTime(q=True)
    try:
        shape, col, deformer, rest = _build(subdiv, collider_subdiv)
        cmds.connectAttr("time1.outTime", deformer + ".currentTime", force=True)
        cmds.setAttr(col + ".translate", *center)
        for attr, value in (("bulgeStrength", 0.0), ("smoothIterations", 0)):
            cmds.setAttr(deformer + "." + attr, value)

        rest_volume = _volume(shape + "Orig") if cmds.objExists(shape + "Orig") else None
        if rest_volume is None:
            cmds.setAttr(deformer + ".envelope", 0)
            rest_volume = _volume(shape)
            cmds.setAttr(deformer + ".envelope", 1)
        dented = _volume(shape)
        report["volume_lost_pct"] = round(100.0 * (rest_volume - dented) / rest_volume, 3)

        # Preserve volume: the dent's volume comes back around it.
        cmds.setAttr(deformer + ".preserveVolume", 1.0)
        report["volume_lost_pct_preserve"] = round(100.0 * (rest_volume - _volume(shape)) / rest_volume, 3)
        report["inside_after_preserve"] = len(_inside(_points(shape), center, 0.05))
        cmds.setAttr(deformer + ".preserveVolume", 0.0)

        # Smoothing modes: Taubin should lose less volume than Laplacian.
        cmds.setAttr(deformer + ".bulgeStrength", 1.0)
        cmds.setAttr(deformer + ".smoothIterations", 5)
        base = _volume(shape)
        for mode, name in ((0, "laplacian"), (1, "taubin")):
            cmds.setAttr(deformer + ".smoothMode", mode)
            report["volume_pct_" + name] = round(100.0 * _volume(shape) / rest_volume, 3)
        cmds.setAttr(deformer + ".smoothMode", 0)
        cmds.setAttr(deformer + ".smoothIterations", 0)
        cmds.setAttr(deformer + ".bulgeStrength", 0.0)

        # Offset: vertices stay that far from the (spherical) collider.
        cmds.setAttr(deformer + ".collisionOffset", 0.3)
        c = om.MPoint(*center)
        moved = [p for p, r in zip(_points(shape), rest) if (p - r).length() > 1e-6]
        report["offset_min_distance_to_center"] = round(min(p.distanceTo(c) for p in moved), 3)
        report["offset_expected_about"] = COLLIDER_RADIUS + 0.3
        cmds.setAttr(deformer + ".collisionOffset", 0.0)

        # Per collider: disabled = no effect, half strength = half the push.
        full = _points(shape)
        full_move = _max_move(full, rest)
        cmds.setAttr(deformer + ".colliderEnable[0]", False)
        report["disabled_max_move"] = round(_max_move(_points(shape), rest), 6)
        cmds.setAttr(deformer + ".colliderEnable[0]", True)
        cmds.setAttr(deformer + ".colliderStrength[0]", 0.5)
        report["half_strength_ratio"] = round(_max_move(_points(shape), rest) / full_move, 3)
        cmds.setAttr(deformer + ".colliderStrength[0]", 1.0)

        # Precise mode agrees with fast mode on a convex collider.
        cmds.setAttr(deformer + ".collisionMode", 1)
        precise = _points(shape)
        report["precise_vs_fast_max_diff"] = round(_max_move(precise, full), 6)
        report["precise_inside_after"] = len(_inside(precise, center, 0.05))
        cmds.setAttr(deformer + ".collisionMode", 0)

        # Bulge map painted to 0: no bulge anywhere.
        cmds.setAttr(deformer + ".bulgeStrength", 1.0)
        with_bulge = _points(shape)
        zeros = [0.0] * len(rest)
        cmds.setAttr("%s.bulgeWeightList[0].bulgeWeights[0:%d]" % (deformer, len(rest) - 1),
                     *zeros, size=len(rest))
        report["bulge_map0_equals_no_bulge"] = round(_max_move(_points(shape), full), 6)
        report["bulge_effect_with_map1"] = round(_max_move(with_bulge, full), 6)
        cmds.setAttr(deformer + ".bulgeStrength", 0.0)

        # Recovery: after the collider leaves, the dent fades over frames.
        cmds.setAttr(deformer + ".recovery", 0.2)
        cmds.setAttr(deformer + ".startFrame", 1)
        cmds.currentTime(1)
        cmds.currentTime(2)
        _points(shape)
        cmds.setAttr(col + ".translateX", 20.0)
        trail = []
        for frame in range(3, 9):
            cmds.currentTime(frame)
            trail.append(round(_max_move(_points(shape), rest), 4))
        report["recovery_dent_by_frame"] = trail
        cmds.currentTime(1)
        report["recovery_reset_at_start"] = round(_max_move(_points(shape), rest), 6)
    finally:
        cmds.currentTime(original_time)
        cmds.select(clear=True)
        _cleanup()
        cmds.flushUndo()
    return report
