#!/usr/bin/env bash
# Build nyCollisionDeformer.so for Linux Maya 2026 from WSL or Linux, with Docker.
#
#   cpp/build_linux.sh <maya image> [Maya or devkit folder with include/]
#
# Compiles inside a Docker image of Linux Maya 2026 (Rocky Linux 9, Maya in /usr/autodesk/maya,
# so the plug-in links Maya's own libOpenMaya and libtbb.so.12), with gcc added once into a local
# nycol-build:2026 image. The headers come from a Maya install or the Maya devkit (they are the
# same on Windows and Linux). Writes cpp/maya2026/plug-ins/nyCollisionDeformer.so.
set -euo pipefail
image=${1:?usage: build_linux.sh <maya image> [Maya or devkit folder]}
include=${2:-/mnt/c/Program Files/Autodesk/Maya2026}/include
here=$(cd "$(dirname "$0")" && pwd)
out=$here/maya2026/plug-ins
builder=nycol-build:2026

[ -f "$include/maya/MPxDeformerNode.h" ] || { echo "no Maya headers in $include" >&2; exit 1; }
if ! docker image inspect "$builder" >/dev/null 2>&1; then
    docker run --user root --name nycol-build "$image" dnf install -y -q gcc-c++
    docker commit nycol-build "$builder" >/dev/null
    docker rm nycol-build >/dev/null
fi
mkdir -p "$out"
docker run --rm --user "$(id -u):$(id -g)" -v "$here/source:/src:ro" -v "$include:/devinc:ro" \
    -v "$out:/out" "$builder" \
    g++ -std=c++17 -O2 -fPIC -shared -DLINUX -D_BOOL -DREQUIRE_IOSTREAM -D_USE_MATH_DEFINES \
        -DTBB_USE_DEBUG=0 -I/devinc /src/main.cpp /src/CollisionDeformer.cpp \
        -L/usr/autodesk/maya/lib -lOpenMaya -lOpenMayaAnim -lFoundation -l:libtbb.so.12 \
        -Wl,--no-undefined -o /out/nyCollisionDeformer.so
echo "built $out/nyCollisionDeformer.so"
