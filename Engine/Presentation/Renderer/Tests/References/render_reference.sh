#!/bin/sh
# Renders a reference scene with the official Godot 4.8 binary (RunicDocs › Godot-derived code › Godot itself is the
# reference). Godot needs a display to draw: give it one with DISPLAY (an Xvfb is enough), and a Vulkan driver.
#
#   GODOT=<Godot_v4.8-stable_linux.x86_64> DISPLAY=:97 render_reference.sh <scene folder> <output.png> [WxH]
#
# WxH is the viewport's size, the scene's project.godot's (640x360 when not given).
#
# The binary is the release's Godot_v4.8-stable_linux.x86_64.zip, SHA-256
# df6cc1aa1dab73ae61bfe9607a4cbcd8e9d8312f1c2792bc7234c2c3bb3b8893 (phase-b/setup.sh fetches it); the references in this folder were rendered on
# lavapipe (VK_DRIVER_FILES pointing at Mesa's lvp_icd.json), so they do not depend on one GPU vendor.
set -eu
scene=$(cd "$1" && pwd)
output=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
RUNIC_REFERENCE_OUTPUT="$output" "${GODOT:?set GODOT to the Godot 4.8 binary}" \
    --path "$scene" --script render.gd --rendering-driver vulkan --resolution "${3:-640x360}" --windowed
test -s "$output"
