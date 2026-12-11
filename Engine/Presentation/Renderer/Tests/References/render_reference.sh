#!/bin/sh
# Renders a reference scene with the official Godot 4.7.2 binary (RunicDocs › Godot-derived code › Godot itself is the
# reference). Godot needs a display to draw: give it one with DISPLAY (an Xvfb is enough), and a Vulkan driver.
#
#   GODOT=<Godot_v4.7.2-stable_linux.x86_64> DISPLAY=:97 render_reference.sh <scene folder> <output.png>
#
# The binary is the release's Godot_v4.7.2-stable_linux.x86_64.zip, SHA-256
# cadd3204e728a35d3f13adb7fd0d7902636b79f6b95c40c265eb73b6c35329e4; the references in this folder were rendered on
# lavapipe (VK_DRIVER_FILES pointing at Mesa's lvp_icd.json), so they do not depend on one GPU vendor.
set -eu
scene=$(cd "$1" && pwd)
output=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
RUNIC_REFERENCE_OUTPUT="$output" "${GODOT:?set GODOT to the Godot 4.7.2 binary}" \
    --path "$scene" --script render.gd --rendering-driver vulkan --resolution 640x360 --windowed
test -s "$output"
