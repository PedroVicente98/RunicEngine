#!/usr/bin/env python3
"""Writes the Importer's test data (IMP-1): test_region.glb and three images. Neutral content, no Blender needed.

usage: make_test_data.py <folder>

test_region.glb stands in for a Blender export until one is made with Blender (the owner's choice, 17 December 2026).
Its nodes, in the scene's order:
  Ground            a 40 m x 40 m slab, its top at y = 0: visual; collision from the file's preset
  Ramp-col          a ramp rising 2 m over 8 m: visual and triangle collision of itself
  Step-col.001      a 0.3 m step, named as Blender names a copy: visual and triangle collision
  Wall-colonly      a 6 m x 3 m wall: triangle collision only
  Pillar-convcolonly  a 1 m x 4 m pillar: convex collision only
  Ledge             a slab under a node scaled -1 on x: visual, mirrored (the winding must turn)
  Guide             two lines: reported and skipped
Images: rock_albedo.png (64x64 RGB), leaf.png (64x64 RGBA, transparent around a leaf), stone.jpg (64x64 RGB; PIL).
"""
import json, struct, sys, os, zlib, math

def box(cx, cy, cz, hx, hy, hz):
    """A box's 24 vertices (flat normals) and 36 indices, counter-clockwise outside."""
    faces = [((1,0,0),(0,1,0),(0,0,1)), ((-1,0,0),(0,1,0),(0,0,-1)), ((0,1,0),(0,0,1),(1,0,0)),
             ((0,-1,0),(0,0,1),(-1,0,0)), ((0,0,1),(1,0,0),(0,1,0)), ((0,0,-1),(-1,0,0),(0,1,0))]
    pos, nor, uv, idx = [], [], [], []
    for n, u, v in faces:
        base = len(pos)
        for su, sv in ((-1,-1),(1,-1),(1,1),(-1,1)):
            p = [n[i]*h + u[i]*su*h + v[i]*sv*h for i, h in enumerate((hx, hy, hz))]
            pos.append((cx+p[0], cy+p[1], cz+p[2])); nor.append(n); uv.append(((su+1)/2, (sv+1)/2))
        # u x v = n for every face above, so (0,1,2) is counter-clockwise seen along -n... seen from outside
        idx += [base, base+1, base+2, base, base+2, base+3]
    return pos, nor, uv, idx

def ramp(length, height, width):
    """A wedge: its slope rises along +x from 0 to height."""
    hw = width / 2
    p = [(0,0,-hw),(length,0,-hw),(length,height,-hw),(0,0,hw),(length,0,hw),(length,height,hw)]
    tris = [(0,2,1),(3,4,5),(0,3,5),(0,5,2),(1,2,5),(1,5,4),(0,1,4),(0,4,3)]
    pos, nor, uv, idx = [], [], [], []
    for t in tris:
        a, b, c = (p[i] for i in t)
        e1 = [b[i]-a[i] for i in range(3)]; e2 = [c[i]-a[i] for i in range(3)]
        n = (e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0])
        l = math.sqrt(sum(x*x for x in n)); n = tuple(x/l for x in n)
        for q in (a, b, c):
            idx.append(len(pos)); pos.append(q); nor.append(n); uv.append((q[0]/length, q[2]/width+0.5))
    return pos, nor, uv, idx

class Glb:
    def __init__(self):
        self.bin = bytearray(); self.views = []; self.accessors = []; self.meshes = []; self.nodes = []
    def _view(self, data, target):
        while len(self.bin) % 4: self.bin.append(0)
        self.views.append({"buffer": 0, "byteOffset": len(self.bin), "byteLength": len(data), "target": target})
        self.bin += data
        return len(self.views) - 1
    def _acc(self, values, kind, comp, fmt, target, minmax=False):
        flat = [x for v in values for x in (v if isinstance(v, tuple) else (v,))]
        view = self._view(struct.pack("<%d%s" % (len(flat), fmt), *flat), target)
        a = {"bufferView": view, "componentType": comp, "count": len(values), "type": kind}
        if minmax:
            a["min"] = [min(v[i] for v in values) for i in range(3)]; a["max"] = [max(v[i] for v in values) for i in range(3)]
        self.accessors.append(a)
        return len(self.accessors) - 1
    def mesh(self, name, geo, mode=4):
        pos, nor, uv, idx = geo
        attrs = {"POSITION": self._acc(pos, "VEC3", 5126, "f", 34962, True)}
        if nor: attrs["NORMAL"] = self._acc(nor, "VEC3", 5126, "f", 34962)
        if uv: attrs["TEXCOORD_0"] = self._acc(uv, "VEC2", 5126, "f", 34962)
        prim = {"attributes": attrs, "mode": mode}
        if idx: prim["indices"] = self._acc(idx, "SCALAR", 5125, "I", 34963)
        self.meshes.append({"name": name, "primitives": [prim]})
        return len(self.meshes) - 1
    def node(self, name, mesh=None, translation=None, scale=None, children=None):
        n = {"name": name}
        if mesh is not None: n["mesh"] = mesh
        if translation: n["translation"] = list(translation)
        if scale: n["scale"] = list(scale)
        if children: n["children"] = children
        self.nodes.append(n)
        return len(self.nodes) - 1
    def write(self, path, roots):
        while len(self.bin) % 4: self.bin.append(0)
        doc = {"asset": {"version": "2.0", "generator": "RunicEngine make_test_data.py"}, "scene": 0,
               "scenes": [{"nodes": roots}], "nodes": self.nodes, "meshes": self.meshes, "accessors": self.accessors,
               "bufferViews": self.views, "buffers": [{"byteLength": len(self.bin)}]}
        js = json.dumps(doc, separators=(",", ":")).encode()
        while len(js) % 4: js += b" "
        out = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(self.bin))
        out += struct.pack("<II", len(js), 0x4E4F534A) + js + struct.pack("<II", len(self.bin), 0x004E4942) + bytes(self.bin)
        open(path, "wb").write(out)

def png(path, w, h, channels, pixel):
    rows = b"".join(b"\0" + bytes(c for x in range(w) for c in pixel(x, y)) for y in range(h))
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    color = {3: 2, 4: 6}[channels]
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, color, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b"")
    open(path, "wb").write(data)

def main(folder):
    os.makedirs(folder, exist_ok=True)
    g = Glb()
    roots = [
        g.node("Ground", g.mesh("ground", box(0, -0.1, 0, 20, 0.1, 20))),
        g.node("Ramp-col", g.mesh("ramp", ramp(8, 2, 4)), translation=(4, 0, -8)),
        g.node("Step-col.001", g.mesh("step", box(0, 0.15, 0, 1.5, 0.15, 1.5)), translation=(-6, 0, 6)),
        g.node("Wall-colonly", g.mesh("wall", box(0, 1.5, 0, 3, 1.5, 0.25)), translation=(0, 0, 14)),
        g.node("Pillar-convcolonly", g.mesh("pillar", box(0, 2, 0, 0.5, 2, 0.5)), translation=(10, 0, 10)),
        g.node("Mirror", scale=(-1, 1, 1),
               children=[g.node("Ledge", g.mesh("ledge", box(12, 0.5, -12, 2, 0.5, 1)))]),
        g.node("Guide", g.mesh("guide", ([(0, 0, 0), (0, 3, 0)], [], [], []), mode=1)),
    ]
    # The child was appended before its parent: list only the parents as roots.
    roots = [r for r in roots if not any(r in n.get("children", []) for n in g.nodes)]
    g.write(os.path.join(folder, "test_region.glb"), roots)
    png(os.path.join(folder, "rock_albedo.png"), 64, 64, 3, lambda x, y: (60 + x * 2, 50 + y * 2, 40 + (x ^ y)))
    def leaf(x, y):
        inside = (x - 32) ** 2 / 400 + (y - 32) ** 2 / 100 <= 1
        return (40, 140 + y, 30, 255 if inside else 0)
    png(os.path.join(folder, "leaf.png"), 64, 64, 4, leaf)
    from PIL import Image  # only for the JPEG
    img = Image.new("RGB", (64, 64))
    img.putdata([(120 + (x // 8) * 10, 110, 100 + (y // 8) * 10) for y in range(64) for x in range(64)])
    img.save(os.path.join(folder, "stone.jpg"), quality=90)

if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__)))
