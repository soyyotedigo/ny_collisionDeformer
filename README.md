# ny_collisionDeformer
## Collision Deformer for Autodesk Maya

![Maya Python API_ Collision Deformer-low](https://user-images.githubusercontent.com/41262770/115991413-f2c96e80-a5d0-11eb-91d1-992245264da6.gif)

https://vimeo.com/506137334

**CREDITS**: Created by [Nazmi Yazici](https://github.com/nazmiprinter/ny_collisionDeformer) (MIT). Version 3.x (Maya 2026 and 2027, Linux build) extended by Cesar Daniel Franco, with code written with AI assistance (Claude) and tested on production character rigs.

**FEATURES**: Multi-collider. Bulging effect. Post-deformation smoothing. Weight paintable.

New in the C++ 3.0 plug-in (Maya 2026 and 2027). Every new setting is off by default, so existing scenes deform as before:

- **Preserve Volume**: the volume the collision takes is given back around the contact (where the bulge goes).
- **Smooth Mode**: Taubin smoothing, which keeps the volume that Laplacian smoothing shrinks away.
- **Collision Offset**: the surface stays this far from the collider.
- **Collision Mode**: Fast (closest point) or Precise (ray test, exact for concave colliders, slower).
- **Collider Enable / Collider Strength**: per collider, by `colliderList` index.
- **Bulge Weights / Smooth Weights**: two more paintable maps besides the collision weights.
- **Elasticity**: with Recovery below 1, dents return to rest gradually after the collider leaves (needs `currentTime` connected to `time1.outTime`, which the Create command does).
- **Deform menu**: *Deform > Collision Deformer* creates the deformer, adds and removes colliders and paints its maps; *Deform > Paint Weights > Collision Deformer* paints its weights.
- Multithreaded and much faster than 1.0.

**INSTALL**: *PYTHON*: Copy the "ny_collisionDeformer.py" to your "maya/plug-ins" folder and make sure it's loaded on Plug-in Manager.

*C++*: From "cpp/maya<version>", copy "nyCollisionDeformer.mll" to your "plug-ins" folder and "nyCollision_procs.mel" to your "scripts" folder. Builds are included for Maya 2019 to 2027. From 2026 on, the plug-in also finds the MEL file in a "scripts" folder next to its "plug-ins" folder, so the "cpp/maya<version>" folder can be used as it is.

Load only one version at a time: the Python plug-in and the C++ plug-in define the same node type, so the second one fails to load.

**BUILD (C++)**: Needs Visual Studio 2022 and the Maya devkit headers and libraries in the Maya install folder. From the repository root:

```
cmake -S cpp -B build/2027 -G "Visual Studio 17 2022" -A x64 -DMAYA_VERSION=2027
cmake --build build/2027 --config Release
```

The plug-in is written to "cpp/maya2027/plug-ins" and "cpp/scripts/nyCollision_procs.mel" is copied to "cpp/maya2027/scripts". Set `MAYA_LOCATION` if Maya is not in "C:/Program Files/Autodesk/Maya<version>". Unload the plug-in in Maya before rebuilding.

Linux (Maya 2026): `cpp/build_linux.sh <maya image> [Maya or devkit folder]` compiles "cpp/maya2026/plug-ins/nyCollisionDeformer.so" with Docker, inside an image of Linux Maya 2026.

**AZTEK**: [Aztek](https://github.com/srlegrand/Aztek) loads Maya scenes and plug-ins rebuilt with its own kit (Maya's `.mll` cannot load there). Build against the source of the Aztek you run, so the kit matches it:

```
cmake -S cpp/aztek -B build/aztek -DAZTEK_SOURCE=C:/repos/Aztek
cmake --build build/aztek --config Release
```

It writes "cpp/aztek/plug-ins/nyCollisionDeformer.dll" (`.so` on Linux) and "cpp/aztek/scripts/nyCollision_procs.mel". Aztek has no TBB, so this build runs its parallel loops on `std::thread` (`NYCOL_NO_TBB`, `cpp/source/Parallel.h`). Aztek finds the closest point on a collider by testing every triangle, so keep colliders low-poly there. In Aztek the plug-in's MEL procedures do not stay defined after it loads: source "nyCollision_procs.mel" and run `nyCollision_addMenus()` for the menu. The Paint menu items open Aztek's Paint Attributes tool on the chosen map; painting a plug-in deformer's weights and maps needs an Aztek that supports them (the official 2.803 release does not).

`cpp/tests/nyCollision_bench.py` times the deformer and checks collision, painted weights and every 3.0 feature inside Maya (`run()`, `features()`, `snapshot()`/`compare()`).

**HOW TO USE**: For the initial setup, first select the collider object, then select the object that is going to deform and run the MEL command:
`nyCollision_create()`

To add and remove collider from the deformer, use same selection order and execute the MEL commands below respectively:

`nyCollision_add()`

`nyCollision_remove()`
