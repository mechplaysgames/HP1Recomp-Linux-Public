"""Renders the launcher's hall: a vaulted chamber with a plinth, floating
candles and an inlaid floor. Everything is modelled here from scratch, so the
pictures are our own work.

Needs Blender's Python module (pip install bpy). Usage:
    python hall.py <out-folder> [width] [samples] [pass ...]

Each pass lights the same room with one kind of light, so the launcher can mix
them live: "night" (window and a little ambient light), "stone" (the red light
of the Stone) and "candles". It also writes scene.txt, where the Stone and the
candle flames are in the picture.
"""
import math
import random
import sys

import bpy  # first: the modules below come with it
import bmesh
from bpy_extras.object_utils import world_to_camera_view
from mathutils import Vector

OUT = sys.argv[1]
WIDTH = int(sys.argv[2]) if len(sys.argv) > 2 else 960
SAMPLES = int(sys.argv[3]) if len(sys.argv) > 3 else 24
PASSES = sys.argv[4:] or ["night", "stone", "candles"]

W, BAY, SPRING, RISE = 8.4, 4.6, 4.6, 4.3   # nave width, bay length, vault heights
Y0, BAYS = -11.0, 6
END = Y0 + BAY * BAYS
STONE = Vector((0.0, 0.6, 2.02))
random.seed(1)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene


# ---- materials ---------------------------------------------------------------
def nodes(name):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    t = m.node_tree
    return m, t, t.nodes["Principled BSDF"], lambda kind: t.nodes.new(kind)


def masonry(name, tone, brick, rough=0.85, scale=1.0, bump=0.5, axes="XZY", wet=0.0):
    m, t, bsdf, new = nodes(name)
    link = t.links.new
    co = new("ShaderNodeNewGeometry")
    sep, comb = new("ShaderNodeSeparateXYZ"), new("ShaderNodeCombineXYZ")
    link(co.outputs["Position"], sep.inputs[0])
    if axes == "WALL":   # along the wall whichever way it runs
        add = new("ShaderNodeMath")
        link(sep.outputs["X"], add.inputs[0]); link(sep.outputs["Y"], add.inputs[1])
        link(add.outputs[0], comb.inputs[0]); link(sep.outputs["Z"], comb.inputs[1])
    else:
        link(sep.outputs["X"], comb.inputs[0]); link(sep.outputs["Y"], comb.inputs[1])
    noise = new("ShaderNodeTexNoise"); noise.inputs["Scale"].default_value = 2.2 * scale
    noise.inputs["Detail"].default_value = 9
    link(co.outputs["Position"], noise.inputs["Vector"])
    fine = new("ShaderNodeTexNoise"); fine.inputs["Scale"].default_value = 26 * scale
    fine.inputs["Detail"].default_value = 8
    link(co.outputs["Position"], fine.inputs["Vector"])
    ramp = new("ShaderNodeMixRGB")
    ramp.inputs[1].default_value = (*[c * 0.55 for c in tone], 1)
    ramp.inputs[2].default_value = (*[c * 1.35 for c in tone], 1)
    link(noise.outputs[0], ramp.inputs[0])
    height = new("ShaderNodeMath"); height.operation = "MULTIPLY_ADD"
    link(fine.outputs[0], height.inputs[0]); height.inputs[1].default_value = 0.35
    link(noise.outputs[0], height.inputs[2])
    color, h = ramp.outputs[0], height.outputs[0]
    if brick:
        b = new("ShaderNodeTexBrick")
        warp = new("ShaderNodeVectorMath"); warp.operation = "MULTIPLY_ADD"
        link(noise.outputs[1], warp.inputs[0]); warp.inputs[1].default_value = (0.05, 0.05, 0)
        link(comb.outputs[0], warp.inputs[2]); link(warp.outputs[0], b.inputs["Vector"])
        b.inputs["Scale"].default_value = 1.0
        b.inputs["Brick Width"].default_value, b.inputs["Row Height"].default_value = brick
        b.inputs["Mortar Size"].default_value = 0.012
        b.inputs["Mortar Smooth"].default_value = 0.6
        b.inputs["Color1"].default_value = (0.58, 0.58, 0.6, 1)
        b.inputs["Color2"].default_value = (1.18, 1.12, 1.04, 1)
        b.inputs["Mortar"].default_value = (0.16, 0.15, 0.14, 1)
        mul = new("ShaderNodeMixRGB"); mul.blend_type = "MULTIPLY"; mul.inputs[0].default_value = 1
        link(color, mul.inputs[1]); link(b.outputs["Color"], mul.inputs[2]); color = mul.outputs[0]
        sub = new("ShaderNodeMath"); sub.operation = "MULTIPLY_ADD"
        link(b.outputs["Fac"], sub.inputs[0]); sub.inputs[1].default_value = -1.6
        link(h, sub.inputs[2]); h = sub.outputs[0]
    link(color, bsdf.inputs["Base Color"])
    bp = new("ShaderNodeBump"); bp.inputs["Strength"].default_value = bump
    bp.inputs["Distance"].default_value = 0.045
    link(h, bp.inputs["Height"]); link(bp.outputs[0], bsdf.inputs["Normal"])
    if wet:
        r = new("ShaderNodeMapRange")
        link(noise.outputs[0], r.inputs[0])
        r.inputs[1].default_value, r.inputs[2].default_value = 0.35, 0.65
        r.inputs[3].default_value, r.inputs[4].default_value = wet, rough
        link(r.outputs[0], bsdf.inputs["Roughness"])
    else:
        bsdf.inputs["Roughness"].default_value = rough
    return m


def plain(name, color, rough, metal=0.0, sss=0.0, emit=None):
    m, _, bsdf, _ = nodes(name)
    bsdf.inputs["Base Color"].default_value = (*color, 1)
    bsdf.inputs["Roughness"].default_value = rough
    bsdf.inputs["Metallic"].default_value = metal
    if sss:
        bsdf.inputs["Subsurface Weight"].default_value = sss
        bsdf.inputs["Subsurface Radius"].default_value = (0.06, 0.03, 0.012)
    if emit:
        bsdf.inputs["Emission Color"].default_value = (*emit[0], 1)
        bsdf.inputs["Emission Strength"].default_value = emit[1]
    return m


WALL = masonry("wall", (0.27, 0.225, 0.185), (0.95, 0.46), axes="WALL", bump=0.8)
VAULT = masonry("vault", (0.23, 0.195, 0.165), (0.5, 0.24), axes="FLOOR", bump=0.6)
CARVED = masonry("carved", (0.33, 0.28, 0.225), None, rough=0.7, scale=1.6, bump=0.22)
FLOOR = masonry("floor", (0.17, 0.145, 0.125), (1.3, 0.92), axes="FLOOR", rough=0.55, wet=0.16, bump=0.3)
GOLD = plain("gold", (0.95, 0.62, 0.2), 0.24, metal=1.0)
WAX = plain("wax", (0.86, 0.76, 0.58), 0.45, sss=0.6)
WICK = plain("wick", (0.02, 0.015, 0.01), 0.9)
LEAD = plain("lead", (0.03, 0.03, 0.035), 0.6)
LEATHER = [plain("leather%d" % i, c, 0.55) for i, c in enumerate(
    [(0.16, 0.035, 0.03), (0.05, 0.07, 0.05), (0.13, 0.075, 0.03), (0.04, 0.045, 0.09)])]
PAGES = plain("pages", (0.62, 0.5, 0.33), 0.9)


# ---- shapes ------------------------------------------------------------------
def mesh(name, verts, faces, mat, smooth=False):
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    me.validate()
    o = bpy.data.objects.new(name, me)
    scene.collection.objects.link(o)
    me.materials.append(mat)
    for p in me.polygons:
        p.use_smooth = smooth
    return o


def lathe(name, profile, at, mat, sides=48, smooth=True):
    v, f = [], []
    for r, z in profile:
        for i in range(sides):
            a = 2 * math.pi * (i + 0.5) / sides
            v.append((at[0] + r * math.cos(a), at[1] + r * math.sin(a), at[2] + z))
    n = len(profile)
    for j in range(n - 1):
        for i in range(sides):
            k = (i + 1) % sides
            f.append((j * sides + i, j * sides + k, (j + 1) * sides + k, (j + 1) * sides + i))
    f.append(tuple(range((n - 1) * sides, n * sides)))
    f.append(tuple(reversed(range(sides))))
    return mesh(name, v, f, mat, smooth)


def tube(name, points, radius, mat, closed=False, res=5):
    c = bpy.data.curves.new(name, "CURVE")
    c.dimensions, c.bevel_depth, c.bevel_resolution = "3D", radius, res
    s = c.splines.new("POLY")
    s.points.add(len(points) - 1)
    for p, q in zip(s.points, points):
        p.co = (*q, 1)
    s.use_cyclic_u = closed
    c.materials.append(mat)
    o = bpy.data.objects.new(name, c)
    scene.collection.objects.link(o)
    return o


def box(name, center, size, mat, rot=0.0, bevel=0.0):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1)
    if bevel:
        bmesh.ops.scale(bm, vec=size, verts=bm.verts)
        bmesh.ops.bevel(bm, geom=bm.edges[:], offset=bevel, segments=3, affect="EDGES")
    else:
        bmesh.ops.scale(bm, vec=size, verts=bm.verts)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me); bm.free()
    o = bpy.data.objects.new(name, me)
    o.location, o.rotation_euler = center, (0, 0, rot)
    me.materials.append(mat)
    scene.collection.objects.link(o)
    return o


def pointed(d, half, rise):
    """Height of a pointed arch at distance d from its middle."""
    d = min(abs(d), half)
    r = (half * half + rise * rise) / (2 * half)
    return math.sqrt(max(0.0, r * r - (d + r - half) ** 2))


def lancet(half, bottom, spring, rise, steps=20):
    pts = [(-half, bottom), (half, bottom)]
    for i in range(steps + 1):
        x = half - i * 2 * half / steps
        pts.append((x, spring + pointed(x, half, rise)))
    return pts


# Vault: two pointed barrels crossing in every bay.
def h1(x):
    return pointed(x, W / 2, RISE)


def h2(y):
    t = (y - Y0) % BAY - BAY / 2
    return pointed(t, BAY / 2, RISE * 0.93)


nx, ny = 128, 72 * BAYS
v, f = [], []
for j in range(ny + 1):
    y = Y0 + (END - Y0) * j / ny
    for i in range(nx + 1):
        x = -W / 2 + W * i / nx
        v.append((x, y, SPRING + max(h1(x), h2(y))))
for j in range(ny):
    for i in range(nx):
        a = j * (nx + 1) + i
        f.append((a, a + nx + 1, a + nx + 2, a + 1))
mesh("vault", v, f, VAULT, True)

for b in range(BAYS + 1):
    y = Y0 + b * BAY
    arch = [(-W / 2 + W * i / 60, y, SPRING + h1(-W / 2 + W * i / 60) - 0.04) for i in range(61)]
    tube("rib", arch, 0.15, CARVED)
    for off in (-0.17, 0.17):
        tube("rib2", [(p[0], p[1] + off, p[2] + 0.05) for p in arch], 0.07, CARVED)
    if b == BAYS:
        break
    for s in (1, -1):
        diag = []
        for i in range(81):
            x = -W / 2 + W * i / 80
            want, lo, hi = h1(x), 0.0, BAY / 2
            for _ in range(40):
                mid = (lo + hi) / 2
                if pointed(mid, BAY / 2, RISE * 0.93) > want:
                    lo = mid
                else:
                    hi = mid
            side = math.copysign(1, x) * s
            diag.append((x, y + BAY / 2 + side * lo, SPRING + want - 0.05))
        tube("groin", diag, 0.1, CARVED)
    lathe("boss", [(0.02, -0.3), (0.2, -0.22), (0.26, -0.1), (0.2, 0.05)],
          (0, y + BAY / 2, SPRING + RISE), CARVED, 24)
    for sx in (-1, 1):
        tube("wallrib", [(sx * W / 2, y + BAY * i / 40, SPRING + h2(y + BAY * i / 40 + 1e-6)) for i in range(41)],
             0.1, CARVED)

# Piers: a bundle of shafts with moulded bases and capitals.
base = [(0.16, 0), (0.16, 0.12), (0.13, 0.16), (0.15, 0.22), (0.105, 0.3), (0.09, 0.34)]
cap = [(0.09, SPRING - 0.55), (0.12, SPRING - 0.52), (0.095, SPRING - 0.47), (0.1, SPRING - 0.3),
       (0.17, SPRING - 0.1), (0.2, SPRING - 0.06), (0.2, SPRING + 0.02)]
for b in range(BAYS + 1):
    y = Y0 + b * BAY
    for sx in (-1, 1):
        cx = sx * W / 2
        lathe("core", [(0.36, 0), (0.36, SPRING)], (cx, y, 0), CARVED, 32)
        lathe("plinth", [(0.62, 0), (0.62, 0.32), (0.55, 0.4), (0.5, 0.42)], (cx, y, 0), CARVED, 8, False)
        lathe("abacus", [(0.42, SPRING - 0.12), (0.56, SPRING - 0.02), (0.58, SPRING + 0.08), (0.5, SPRING + 0.1)],
              (cx, y, 0), CARVED, 8, False)
        for a in range(8):
            t = a * math.pi / 4
            lathe("shaft", [(r, z + 0.38) if z < 1 else (r, z) for r, z in base + cap],
                  (cx + 0.4 * math.cos(t), y + 0.4 * math.sin(t), 0), CARVED, 20)


# Walls with a deep window in each bay, and the great window at the end.
def wall(outline, holes, place, depth, mat):
    c = bpy.data.curves.new("wall", "CURVE")
    c.dimensions, c.fill_mode, c.extrude = "2D", "BOTH", depth / 2
    c.bevel_depth, c.bevel_resolution, c.offset = 0.05, 2, -0.05
    for ring in [outline] + holes:
        s = c.splines.new("POLY")
        s.points.add(len(ring) - 1)
        for p, q in zip(s.points, ring):
            p.co = (q[0], q[1], 0, 1)
        s.use_cyclic_u = True
    c.materials.append(mat)
    o = bpy.data.objects.new("wall", c)
    place(o)
    scene.collection.objects.link(o)
    return o


length, top = END - Y0, SPRING + RISE + 0.8
for sx in (-1, 1):
    holes = [[(x + BAY * (b + 0.5) - length / 2, z) for x, z in lancet(0.72, 1.75, 4.7, 1.5)] for b in range(BAYS)]

    def side(o, sx=sx):
        o.location = (sx * (W / 2 + 0.42), (Y0 + END) / 2, 0)
        o.rotation_euler = (math.pi / 2, 0, math.pi / 2)
    wall([(-length / 2, -0.1), (length / 2, -0.1), (length / 2, top), (-length / 2, top)], holes, side, 0.8, WALL)
    for b in range(BAYS):   # leaded glass
        yc = Y0 + BAY * (b + 0.5)
        for k in range(-2, 3):
            tube("lead", [(sx * (W / 2 + 0.62), yc + k * 0.29, 1.7), (sx * (W / 2 + 0.62), yc + k * 0.29, 6.3)], 0.016, LEAD)
        for k in range(10):
            tube("lead", [(sx * (W / 2 + 0.62), yc - 0.8, 1.9 + k * 0.45), (sx * (W / 2 + 0.62), yc + 0.8, 1.9 + k * 0.45)], 0.012, LEAD)


def end(o):
    o.location = (0, END + 0.4, 0)
    o.rotation_euler = (math.pi / 2, 0, 0)


lights = [[(x + c, z) for x, z in lancet(0.62, 2.3, t, 1.25)] for c, t in ((-1.5, 4.9), (0, 5.6), (1.5, 4.9))]
wall([(-W, -0.1), (W, -0.1), (W, top), (-W, top)], lights, end, 0.8, WALL)
for c in (-1.5, 0, 1.5):
    for k in (-1, 0, 1):
        tube("lead", [(c + k * 0.31, END + 0.5, 2.2), (c + k * 0.31, END + 0.5, 7.1)], 0.018, LEAD)
    for k in range(12):
        tube("lead", [(c - 0.7, END + 0.5, 2.5 + k * 0.42), (c + 0.7, END + 0.5, 2.5 + k * 0.42)], 0.013, LEAD)

mesh("floor", [(-W, Y0, 0), (W, Y0, 0), (W, END + 1, 0), (-W, END + 1, 0)], [(0, 1, 2, 3)], FLOOR)


# Inlay: the alchemists' sign for the Stone, a circle in a square in a triangle
# in a circle.
def inlay(points, r=0.028, closed=True):
    o = tube("inlay", [(x, y + STONE.y, 0.0) for x, y in points], r, GOLD, closed, 3)
    o.scale = (1, 1, 0.35)


def ring(r, n=160):
    return [(r * math.cos(2 * math.pi * i / n), r * math.sin(2 * math.pi * i / n)) for i in range(n)]


R = 3.3
inlay(ring(R), 0.04)
inlay(ring(R + 0.16), 0.018)
inlay([(R * math.cos(math.radians(a)), R * math.sin(math.radians(a))) for a in (90, 210, 330)], 0.032)
inner = R / 2
side = inner * 2 * math.sqrt(3) / (2 + math.sqrt(3))
low = -inner
inlay([(-side / 2 * 1.05, low), (side / 2 * 1.05, low), (side / 2 * 1.05, low + side * 1.05), (-side / 2 * 1.05, low + side * 1.05)], 0.032)
for i in range(24):
    a = 2 * math.pi * i / 24
    inlay([((R + 0.22) * math.cos(a), (R + 0.22) * math.sin(a)),
           ((R + (0.5 if i % 2 == 0 else 0.34)) * math.cos(a), (R + (0.5 if i % 2 == 0 else 0.34)) * math.sin(a))], 0.016, False)

# Plinth under the Stone, on two steps.
at = (STONE.x, STONE.y, 0)
lathe("step", [(1.02, 0), (1.02, 0.13), (0.98, 0.16), (0.02, 0.16)], at, CARVED, 8, False)
lathe("step", [(0.8, 0.16), (0.8, 0.28), (0.76, 0.31), (0.02, 0.31)], at, CARVED, 8, False)
lathe("shaft", [(0.5, 0.31), (0.5, 0.42), (0.4, 0.5), (0.34, 0.56), (0.31, 0.62), (0.31, 1.0), (0.35, 1.06),
                (0.46, 1.14), (0.52, 1.18), (0.52, 1.3), (0.48, 1.33), (0.02, 1.33)], at, CARVED, 8, False)
tube("band", [(STONE.x + 0.525 * math.cos(math.pi * (i + 0.5) / 4), STONE.y + 0.525 * math.sin(math.pi * (i + 0.5) / 4), 1.24)
              for i in range(8)], 0.018, GOLD, True)
# A shallow gold dish the Stone hovers over.
lathe("dish", [(0.1, 1.33), (0.12, 1.36), (0.3, 1.41), (0.36, 1.46), (0.345, 1.465), (0.28, 1.42), (0.02, 1.38)], at, GOLD, 64)

# Coins around the steps.
for i in range(190):
    a = random.uniform(0, 2 * math.pi)
    r = 0.86 + abs(random.gauss(0, 0.42)) if i > 60 else random.uniform(0.55, 0.72)
    z = 0.31 if r < 0.76 else 0.16 if r < 0.96 else 0.0
    if 0.74 < r < 0.82 or 0.94 < r < 1.08:
        continue
    o = lathe("coin", [(0.045, -0.005), (0.047, 0), (0.045, 0.005)], (0, 0, 0), GOLD, 20)
    lean = random.choice((0, 0, 0, 0.25, 0.5))
    o.location = (STONE.x + r * math.cos(a), STONE.y + r * math.sin(a), z + 0.007 + lean * 0.045)
    o.rotation_euler = (lean, random.uniform(-0.05, 0.05), random.uniform(0, 6.28))


# Old books by the piers.
def book(x, y, z, rot, w, d, h, leather):
    box("pages", (x, y, z + h / 2), (w - 0.03, d - 0.03, h - 0.025), PAGES, rot)
    for dz in (0.008, h - 0.008):
        box("cover", (x, y, z + dz), (w, d, 0.016), leather, rot, 0.004)
    off = Vector((-w / 2 + 0.004, 0, 0)); off.rotate(__import__("mathutils").Euler((0, 0, rot)))
    box("spine", (x + off.x, y + off.y, z + h / 2), (0.02, d, h), leather, rot, 0.006)


for x, y, n in ((-3.05, -1.4, 5), (-2.75, 3.1, 4), (3.0, -0.9, 6), (2.55, 3.3, 3), (-3.1, -4.2, 6), (3.25, 2.1, 4)):
    z = 0.0
    for k in range(n):
        h = random.uniform(0.07, 0.13)
        book(x + random.uniform(-0.05, 0.05), y + random.uniform(-0.05, 0.05), z, random.uniform(-0.5, 0.5) + 1.2,
             random.uniform(0.42, 0.52), random.uniform(0.55, 0.68), h, random.choice(LEATHER))
        z += h

# Floating candles, one for each of the launcher's eight improvements. The
# order is the order in which the launcher lights them.
CANDLES = [(-1.35, 0.1, 2.75, 0.34), (1.45, 0.3, 3.05, 0.40), (-2.3, 1.6, 3.95, 0.44), (2.35, 1.2, 2.2, 0.36),
           (-0.8, 3.4, 4.35, 0.42), (1.05, 3.0, 4.75, 0.38), (-2.9, -0.6, 2.35, 0.38), (2.9, 0.2, 3.75, 0.44)]
flames, lamps = [], []
for x, y, z, h in CANDLES:
    r = 0.052
    prof = [(r * 0.9, 0), (r, 0.015), (r, h - 0.02), (r * 0.93, h), (r * 0.7, h - 0.008), (0.012, h - 0.018)]
    lathe("candle", prof, (x, y, z), WAX, 28)
    for k in range(5):   # drips
        a, ln = random.uniform(0, 6.28), random.uniform(0.05, 0.2)
        tube("drip", [(x + r * math.cos(a), y + r * math.sin(a), z + h - 0.015),
                      (x + r * 1.06 * math.cos(a), y + r * 1.06 * math.sin(a), z + h - 0.03),
                      (x + r * 1.04 * math.cos(a), y + r * 1.04 * math.sin(a), z + h - ln)], 0.012, WAX, res=3)
    tube("wick", [(x, y, z + h - 0.03), (x + 0.004, y, z + h + 0.03)], 0.005, WICK, res=2)
    flames.append(Vector((x, y, z + h + 0.075)))


# ---- light -------------------------------------------------------------------
def lamp(kind, name, at, energy, color, group, **kw):
    d = bpy.data.lights.new(name, kind)
    d.energy, d.color = energy, color
    for k, val in kw.items():
        setattr(d, k, val)
    o = bpy.data.objects.new(name, d)
    o.visible_camera = False
    o.location = at
    o["group"] = group
    scene.collection.objects.link(o)
    lamps.append(o)
    return o


for p in flames:
    lamp("POINT", "flame", p, 30, (1.0, 0.56, 0.2), "candles", shadow_soft_size=0.03)
# The Stone lights the room from where it hovers.
lamp("POINT", "stone", STONE, 210, (1.0, 0.045, 0.03), "stone", shadow_soft_size=0.2)
o = lamp("AREA", "great window", (0, END + 1.6, 5.2), 1300, (0.42, 0.56, 1.0), "night", shape="RECTANGLE", size=5.0, size_y=5.5)
o.rotation_euler = (math.radians(-78), 0, 0)
for b in range(BAYS):
    yc = Y0 + BAY * (b + 0.5)
    o = lamp("AREA", "side window", (W / 2 + 1.7, yc, 5.4), 210, (0.42, 0.56, 1.0), "night", shape="RECTANGLE", size=2.0, size_y=3.4)
    o.rotation_euler = (0, math.radians(62), 0)

world = bpy.data.worlds.new("night")
scene.world = world
world.use_nodes = True
sky = world.node_tree.nodes["Background"]


def night_sky():
    """What the camera sees through the windows: a moon, stars and torn cloud.
    The room itself is lit by a plain blue, so this adds no noise."""
    t = world.node_tree
    new, link = t.nodes.new, t.links.new
    look = new("ShaderNodeTexCoord").outputs["Generated"]

    def math_(op, a, b=None, clamp=False):
        n = new("ShaderNodeMath"); n.operation, n.use_clamp = op, clamp
        for i, q in enumerate((a, b)):
            if isinstance(q, (int, float)):
                n.inputs[i].default_value = q
            elif q is not None:
                link(q, n.inputs[i])
        return n.outputs[0]

    def mix(kind, k, a, b):
        n = new("ShaderNodeMixRGB"); n.blend_type = kind
        for i, q in enumerate((k, a, b)):
            if isinstance(q, (int, float)):
                n.inputs[i].default_value = q
            elif isinstance(q, tuple):
                n.inputs[i].default_value = (*q, 1)
            else:
                link(q, n.inputs[i])
        return n.outputs[0]

    dot = new("ShaderNodeVectorMath"); dot.operation = "DOT_PRODUCT"
    link(look, dot.inputs[0]); dot.inputs[1].default_value = MOON
    near = dot.outputs["Value"]
    halo = math_("POWER", math_("MAXIMUM", near, 0.0), 260.0)
    disc = math_("MULTIPLY", math_("SUBTRACT", near, math.cos(0.0165)), 60000.0, True)
    sep = new("ShaderNodeSeparateXYZ"); link(look, sep.inputs[0])
    high = math_("MULTIPLY", sep.outputs["Z"], 2.4, True)
    color = mix("MIX", high, (0.10, 0.17, 0.42), (0.018, 0.034, 0.12))
    stars = new("ShaderNodeTexVoronoi"); stars.inputs["Scale"].default_value = 95
    link(look, stars.inputs["Vector"])
    star = math_("MULTIPLY", math_("SUBTRACT", 0.085, stars.outputs["Distance"]), 30.0, True)
    color = mix("ADD", star, color, (1.1, 1.25, 1.6))
    spots = new("ShaderNodeTexNoise"); spots.inputs["Scale"].default_value = 60
    link(look, spots.inputs["Vector"])
    color = mix("MIX", disc, color, mix("MIX", spots.outputs[0], (1.6, 1.7, 1.9), (3.4, 3.5, 3.6)))
    map_ = new("ShaderNodeMapping"); map_.inputs["Scale"].default_value = (1, 1, 3.4)
    link(look, map_.inputs["Vector"])
    cloud = new("ShaderNodeTexNoise"); cloud.inputs["Scale"].default_value = 5.5
    cloud.inputs["Detail"].default_value = 9; cloud.inputs["Distortion"].default_value = 0.4
    link(map_.outputs[0], cloud.inputs["Vector"])
    cover = math_("MULTIPLY", math_("SUBTRACT", cloud.outputs[0], 0.47), 5.0, True)
    lit = mix("MIX", halo, (0.05, 0.075, 0.17), (1.1, 1.25, 1.6))
    color = mix("MIX", math_("MULTIPLY", cover, 0.8), color, lit)
    color = mix("ADD", math_("MULTIPLY", halo, 0.5), color, (0.5, 0.62, 0.95))
    seen = new("ShaderNodeBackground"); link(color, seen.inputs[0])
    path, both = new("ShaderNodeLightPath"), new("ShaderNodeMixShader")
    link(path.outputs["Is Camera Ray"], both.inputs[0])
    link(sky.outputs[0], both.inputs[1]); link(seen.outputs[0], both.inputs[2])
    link(both.outputs[0], t.nodes["World Output"].inputs[0])
    return seen


MOON = Vector((1.62, 23.0, 2.75)).normalized()
seen_sky = night_sky()

# ---- camera ------------------------------------------------------------------
cam = bpy.data.cameras.new("camera")
cam.lens, cam.sensor_width = 23, 36
cam.shift_x, cam.shift_y = -0.13, -0.02
co = bpy.data.objects.new("camera", cam)
co.location = (0.0, -6.3, 2.45)
co.rotation_euler = (math.radians(90), 0, 0)
scene.collection.objects.link(co)
scene.camera = co

r = scene.render
r.engine = "CYCLES"
r.resolution_x, r.resolution_y = WIDTH, WIDTH // 2
r.image_settings.file_format = "OPEN_EXR"
r.image_settings.color_depth = "16"
c = scene.cycles
c.samples, c.use_denoising, c.denoiser = SAMPLES, True, "OPENIMAGEDENOISE"
c.max_bounces, c.diffuse_bounces, c.glossy_bounces = 7, 4, 4
c.sample_clamp_indirect = 4.0
c.caustics_reflective = c.caustics_refractive = False

bpy.context.view_layer.update()
with open(OUT + "/scene.txt", "w") as fh:
    def where(name, p, size):
        q = world_to_camera_view(scene, co, p)
        s = world_to_camera_view(scene, co, p + Vector((0, 0, size)))
        fh.write("%s %.5f %.5f %.5f\n" % (name, q.x, 1 - q.y, s.y - q.y))
    where("stone", STONE, 0.44)
    for p in flames:
        where("flame", p, 0.1)

for name in PASSES:
    for o in lamps:
        o.hide_render = o["group"] != name
    night = name == "night"
    sky.inputs[0].default_value = (0.05, 0.085, 0.2, 1) if night else (0, 0, 0, 1)
    sky.inputs[1].default_value = 1.6 if night else 0.0
    seen_sky.inputs[1].default_value = 0.42 if night else 0.0
    r.filepath = "%s/%s.exr" % (OUT, name)
    bpy.ops.render.render(write_still=True)
