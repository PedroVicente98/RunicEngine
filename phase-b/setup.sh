#!/bin/sh
# Prepares a machine for the Phase B run (RunicDocs › Continuous development › Starting a session). Safe to run again.
#
#   phase-b/setup.sh
#
# It brings Godot's source (4.8-stable, and 4.7.2-stable for the diff) and the official 4.8 binary, which renders the
# reference scenes, into the folder Godot/ beside the repositories (or $RUNIC_GODOT_DIR), and checks the tools. It
# changes nothing in the repositories.
set -eu
engine=$(cd "$(dirname "$0")/.." && pwd)
godot=${RUNIC_GODOT_DIR:-$(dirname "$engine")/Godot}
source_url=https://github.com/godotengine/godot.git
base_commit=6b1d9928daae3867beddb1110a99468b4b09cf34     # 4.8-stable
previous_commit=ed1daf0bf001b61586d9930840f2f1394092c079 # 4.7.2-stable, what Phase A derived from
binary=Godot_v4.8-stable_linux.x86_64
binary_url=https://github.com/godotengine/godot/releases/download/4.8-stable/$binary.zip
binary_sha256=df6cc1aa1dab73ae61bfe9607a4cbcd8e9d8312f1c2792bc7234c2c3bb3b8893
missing=0

mkdir -p "$godot"
if [ ! -d "$godot/source/.git" ]; then
    git clone --quiet --depth 1 --branch 4.8-stable "$source_url" "$godot/source"
fi
for tag in 4.8-stable 4.7.2-stable; do
    git -C "$godot/source" rev-parse --quiet --verify "refs/tags/$tag" >/dev/null ||
        git -C "$godot/source" fetch --quiet --depth 1 origin "refs/tags/$tag:refs/tags/$tag"
done
[ "$(git -C "$godot/source" rev-parse '4.8-stable^{commit}')" = "$base_commit" ] &&
    [ "$(git -C "$godot/source" rev-parse '4.7.2-stable^{commit}')" = "$previous_commit" ] ||
    { echo "setup: Godot's tags are not the commits RunicDocs names" >&2; exit 1; }

if [ ! -x "$godot/$binary" ]; then
    curl --fail --silent --show-error --location --output "$godot/$binary.zip" "$binary_url"
    echo "$binary_sha256  $godot/$binary.zip" | sha256sum --check --quiet
    (cd "$godot" && cmake -E tar xf "$binary.zip")
    chmod +x "$godot/$binary"
    rm "$godot/$binary.zip"
fi

need() { # need <command> <what for>
    if command -v "$1" >/dev/null; then echo "ok       $1"; else echo "MISSING  $1: $2"; missing=1; fi
}
need cmake "the build (3.24+)"
need ninja "the build"
need g++ "the ci-gcc preset (13+)"
need clang++ "the ci-clang preset (18+)"
need Xvfb "rendering Godot's references without a display"
lavapipe=$(ls /usr/share/vulkan/icd.d/lvp_icd*.json 2>/dev/null | head -n 1 || true)
if [ -n "$lavapipe" ]; then echo "ok       lavapipe"; else
    echo "MISSING  lavapipe: Mesa's CPU Vulkan driver, which the references are rendered on"; missing=1; fi
if ls /usr/share/vulkan/explicit_layer.d/*validation*.json "${VK_ADD_LAYER_PATH:-/nonexistent}"/*validation*.json \
    2>/dev/null | grep -q .; then echo "ok       Vulkan validation layer"; else
    echo "MISSING  Vulkan validation layer: the strict GPU tests need it"; missing=1; fi
docs=$(dirname "$engine")/RunicDocs
if [ -d "$docs/.git" ]; then echo "ok       RunicDocs"; else
    echo "MISSING  RunicDocs: clone it to $docs"; missing=1; fi

cat <<END

Godot 4.8 source   $godot/source   (diff: git -C $godot/source diff 4.7.2-stable 4.8-stable -- <file>)
Godot 4.8 binary   $godot/$binary
References         GODOT=$godot/$binary DISPLAY=<Xvfb display> VK_DRIVER_FILES=$lavapipe render_reference.sh ...
END
exit $missing
