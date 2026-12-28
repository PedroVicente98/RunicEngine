#!/usr/bin/env python3
# Removes the TANGENT attribute from every primitive of a .glb, in place (IMP-4's pipeline reference): Godot's glTF
# exporter writes tangents, and Runic's Importer reads none, so the reference keeps to what both importers read. The
# accessor stays (unused accessors are valid glTF); only the JSON chunk is rewritten.
#   python3 -I strip_tangents.py lod_pipeline.glb
import json
import struct
import sys

GLB_HEADER = struct.Struct("<4sII")
CHUNK_HEADER = struct.Struct("<I4s")
JSON_CHUNK = b"JSON"
JSON_PADDING = b" "
CHUNK_ALIGNMENT = 4


def main(path):
    data = open(path, "rb").read()
    magic, version, _ = GLB_HEADER.unpack_from(data, 0)
    offset = GLB_HEADER.size
    json_length, json_type = CHUNK_HEADER.unpack_from(data, offset)
    if magic != b"glTF" or json_type != JSON_CHUNK:
        sys.exit(f"{path}: not a binary glTF with a JSON chunk first")
    start = offset + CHUNK_HEADER.size
    document = json.loads(data[start:start + json_length])
    rest = data[start + json_length:]
    removed = 0
    for mesh in document.get("meshes", []):
        for primitive in mesh["primitives"]:
            if primitive["attributes"].pop("TANGENT", None) is not None:
                removed += 1
    text = json.dumps(document, separators=(",", ":")).encode()
    text += JSON_PADDING * (-len(text) % CHUNK_ALIGNMENT)
    body = CHUNK_HEADER.pack(len(text), JSON_CHUNK) + text + rest
    open(path, "wb").write(GLB_HEADER.pack(magic, version, GLB_HEADER.size + len(body)) + body)
    print(f"{path}: TANGENT removed from {removed} primitives")


if __name__ == "__main__":
    main(sys.argv[1])
