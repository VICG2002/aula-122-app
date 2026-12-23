"""La caja de cartón del instalador, en 3D. Todo sale de código: ni fotos ni texturas de Adobe Stock.

Uso: /Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup -P scripts/icono-instalador-3d.py -- <salida.png> [píxeles] [muestras] [chico: 0 o 1] [logo.png] [carpeta del papel]
Medidas en decímetros: caja de 34 × 26 × 27 cm, cartón de 6 mm, cinta de 5 cm.
"""
import math
import random
import sys
from pathlib import Path

import bpy
from mathutils import Vector

ROOT = Path(__file__).resolve().parent.parent
args = sys.argv[sys.argv.index("--") + 1:]
out = args[0]
pixels = int(args[1]) if len(args) > 1 else 1024
samples = int(args[2]) if len(args) > 2 else 160
small = len(args) > 3 and args[3] == "1"
logo = args[4] if len(args) > 4 else str(ROOT / "resources/logo-color.png")
papers = Path(args[5])  # donde están kraft.png y relieve.png
SHEET = 3.36  # lo que mide ese papel: 32 ondas
W, D, H, T = 3.4, 2.7, 2.75, 0.062  # ancho (la cara del logo), fondo, alto y grueso del cartón
TAPE = 0.5 if not small else 0.66
DROP = 0.32 if not small else 0.2
chance = random.Random(122)

for thing in list(bpy.data.objects):
    bpy.data.objects.remove(thing)
scene = bpy.context.scene


def material(name):
    made = bpy.data.materials.new(name)
    made.use_nodes = True
    return made, made.node_tree.nodes, made.node_tree.links, made.node_tree.nodes["Principled BSDF"]


def cardboard(name):
    """Papel kraft sobre corrugado. El color y el relieve los dibuja icono-instalador.py (kraft), fibra por fibra."""
    made, nodes, links, skin = material(name)
    place = nodes.new("ShaderNodeTexCoord")
    lay = nodes.new("ShaderNodeMapping")
    lay.inputs["Scale"].default_value = (1 / SHEET,) * 3
    lay.inputs["Location"].default_value = (0.37, 0.21, 0.13)
    links.new(place.outputs["Object"], lay.inputs["Vector"])

    def picture(file, plain):
        node = nodes.new("ShaderNodeTexImage")
        node.image = bpy.data.images.load(str(papers / file))
        if plain:
            node.image.colorspace_settings.name = "Non-Color"
        node.projection, node.projection_blend, node.interpolation = "BOX", 0.02, "Cubic"
        links.new(lay.outputs["Vector"], node.inputs["Vector"])
        return node.outputs["Color"]

    # Las aristas, donde el papel se dobló: más claras y gastadas a tramos.
    here, soft = nodes.new("ShaderNodeNewGeometry"), nodes.new("ShaderNodeBevel")
    soft.inputs["Radius"].default_value, soft.samples = 0.04, 6
    turn = nodes.new("ShaderNodeVectorMath")
    turn.operation = "DOT_PRODUCT"
    links.new(here.outputs["Normal"], turn.inputs[0])
    links.new(soft.outputs["Normal"], turn.inputs[1])
    worn = nodes.new("ShaderNodeMapRange")
    worn.inputs["From Min"].default_value, worn.inputs["From Max"].default_value = 0.995, 0.85
    patchy = nodes.new("ShaderNodeTexNoise")
    patchy.inputs["Scale"].default_value, patchy.inputs["Detail"].default_value = 7, 8
    links.new(place.outputs["Object"], patchy.inputs["Vector"])
    links.new(patchy.outputs["Fac"], worn.inputs["To Max"])
    links.new(turn.outputs["Value"], worn.inputs["Value"])
    mix = nodes.new("ShaderNodeMix")
    mix.data_type = "RGBA"
    mix.inputs[7].default_value = (0.72, 0.52, 0.33, 1)
    links.new(worn.outputs["Result"], mix.inputs[0])
    links.new(picture("kraft.png", False), mix.inputs[6])
    links.new(mix.outputs[2], skin.inputs["Base Color"])
    ribs = nodes.new("ShaderNodeBump")
    ribs.inputs["Strength"].default_value, ribs.inputs["Distance"].default_value = 0.8, 0.02
    links.new(picture("relieve.png", True), ribs.inputs["Height"])
    links.new(ribs.outputs["Normal"], skin.inputs["Normal"])
    skin.inputs["Roughness"].default_value = 0.88
    skin.inputs["Specular IOR Level"].default_value = 0.15
    return made


def slab(name, size, at, turn=(0, 0, 0), dents=0.02, look=None):
    """Una plancha de cartón: orillas romas y apenas alabeada, como todo lo que se dobló a mano."""
    bpy.ops.mesh.primitive_cube_add(size=1)
    thing = bpy.context.object
    thing.name = name
    thing.scale = size
    bpy.ops.object.transform_apply(scale=True)
    thing.location, thing.rotation_euler = at, turn
    cuts = thing.modifiers.new("malla", "SUBSURF")
    cuts.subdivision_type, cuts.levels, cuts.render_levels = "SIMPLE", 5, 5
    round_off = thing.modifiers.new("orilla", "BEVEL")
    round_off.limit_method, round_off.angle_limit = "ANGLE", math.radians(40)
    round_off.width, round_off.segments, round_off.use_clamp_overlap = min(0.03, min(size) * 0.3), 3, False
    if dents:
        cloud = bpy.data.textures.new(name, "CLOUDS")
        cloud.noise_scale = 0.9
        warp = thing.modifiers.new("alabeo", "DISPLACE")
        warp.texture, warp.strength, warp.mid_level = cloud, dents, 0.5
        warp.texture_coords = "GLOBAL"
    for face in thing.data.polygons:
        face.use_smooth = True
    thing.data.materials.append(look)
    return thing


walls = lids = cardboard("cartón")
slab("cuerpo", (W, D, H), (0, 0, H / 2), dents=0.01, look=walls)
# Las dos tapas: se juntan al centro sin cerrar del todo, y cada una quedó un poco levantada.
gap, half = 0.035, W / 2
for side, lift in ((-1, 0.7), (1, 1.2)):
    wide = half - gap / 2
    lean = math.radians(lift)
    slab(f"tapa{side}", (wide, D + 0.015, T), (side * (half - math.cos(lean) * wide / 2), 0, H + T / 2 + 0.012 + math.sin(lean) * wide / 2),
         (0, side * lean, 0), 0.012, lids)


def ribbon(rows, wide, name, look, thick=0.004):
    """Una tira que sigue unos puntos (y, z), con arrugas y la punta rasgada a mano."""
    across = 26
    points, faces = [], []
    tear = [0.018 * math.sin(c * 0.33 + 0.8) + chance.uniform(-0.007, 0.007) for c in range(across + 1)]
    for r, (y, z, ny, nz) in enumerate(rows):
        for c in range(across + 1):
            u = c / across
            x = (u - 0.5) * wide
            wrinkle = 0.004 * math.sin(u * 9 + r * 0.31) * math.sin(r * 0.55 + u * 3) + chance.uniform(-0.0012, 0.0012)
            pull = tear[c] if r == len(rows) - 1 else 0
            points.append((x, y + ny * wrinkle + (0 if abs(ny) > 0.5 else 0), z + nz * wrinkle - pull))
    for r in range(len(rows) - 1):
        for c in range(across):
            a = r * (across + 1) + c
            faces.append((a, a + 1, a + across + 2, a + across + 1))
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(points, [], faces)
    for face in mesh.polygons:
        face.use_smooth = True
    thing = bpy.data.objects.new(name, mesh)
    scene.collection.objects.link(thing)
    solid = thing.modifiers.new("grueso", "SOLIDIFY")
    solid.thickness = thick
    mesh.materials.append(look)
    return thing


paper, nodes, links, skin = material("cinta")
place = nodes.new("ShaderNodeTexCoord")
# Cinta de ducto: plástico plateado, satinado, con arruguitas de haberla alisado con la mano y la tela que apenas se adivina.


def grain(scale, stretch, detail):
    lay = nodes.new("ShaderNodeMapping")
    lay.inputs["Scale"].default_value = stretch
    links.new(place.outputs["Object"], lay.inputs["Vector"])
    cloud = nodes.new("ShaderNodeTexNoise")
    cloud.inputs["Scale"].default_value, cloud.inputs["Detail"].default_value = scale, detail
    links.new(lay.outputs["Vector"], cloud.inputs["Vector"])
    return cloud.outputs["Fac"]


def relief(height, strength, distance, over=None):
    bump = nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value, bump.inputs["Distance"].default_value = strength, distance
    links.new(height, bump.inputs["Height"])
    if over:
        links.new(over, bump.inputs["Normal"])
    return bump.outputs["Normal"]


tint = nodes.new("ShaderNodeValToRGB")
tint.color_ramp.elements[0].position, tint.color_ramp.elements[1].position = 0.3, 0.72
tint.color_ramp.elements[0].color, tint.color_ramp.elements[1].color = (0.36, 0.375, 0.4, 1), (0.6, 0.615, 0.64, 1)
links.new(grain(2.2, (1, 1, 1), 7), tint.inputs["Fac"])
links.new(tint.outputs["Color"], skin.inputs["Base Color"])
threads = nodes.new("ShaderNodeTexWave")
threads.inputs["Scale"].default_value, threads.inputs["Distortion"].default_value = 11, 1.2
links.new(place.outputs["Object"], threads.inputs["Vector"])
smoothed = relief(grain(2.6, (1, 2.6, 2.6), 4), 0.55, 0.06)
links.new(relief(threads.outputs["Fac"], 0.1, 0.004, relief(grain(16, (3, 1, 1), 5), 0.3, 0.01, smoothed)), skin.inputs["Normal"])
skin.inputs["Metallic"].default_value = 0.62
skin.inputs["Roughness"].default_value = 0.36

top, front = H + T + 0.062, -D / 2 - 0.034
path = [(D / 2 + 0.03 - i * (D - 0.02) / 60, top, 0, 1) for i in range(61)]
bend = 0.07
for i in range(1, 9):  # dobla en la arista
    a = i / 8 * math.pi / 2
    path.append((front + bend - math.sin(a) * bend, top - bend + math.cos(a) * bend, -math.sin(a), math.cos(a)))
path += [(front, top - bend - i * DROP / 16, -1, 0) for i in range(1, 17)]  # dobla y baja solo un tramo, sin llegar al logo (el autor)
ribbon(path, TAPE, "cinta", paper)

# La calcomanía del logo (el autor): vinil troquelado con orilla blanca y brillo, bien pegada: sin esquinas levantadas.
size = 2.12 if not small else 2.5
border = 1.075 if not small else 1.06  # la orilla blanca
radius, middle, wall = size / 2, H * 0.45, -D / 2 - 0.013
points, faces, flat = [], [], []
RINGS, AROUND = 24, 256
for r in range(RINGS + 1):
    for c in range(AROUND):
        u = radius * r / RINGS * math.cos(c / AROUND * 2 * math.pi)
        v = radius * r / RINGS * math.sin(c / AROUND * 2 * math.pi)
        flat.append((0.5 + u / size * border, 0.5 + v / size * border))
        points.append((u, wall, middle + v))
for r in range(RINGS):
    for c in range(AROUND):
        a, b = r * AROUND + c, r * AROUND + (c + 1) % AROUND
        faces.append((a, a + AROUND, b + AROUND, b))
mesh = bpy.data.meshes.new("calcomania")
mesh.from_pydata(points, [], faces)
sheet = mesh.uv_layers.new(name="UVMap")
for loop in mesh.loops:
    sheet.data[loop.index].uv = flat[loop.vertex_index]
for face in mesh.polygons:
    face.use_smooth = True
seal = bpy.data.objects.new("calcomania", mesh)
scene.collection.objects.link(seal)
vinyl, nodes, links, skin = material("vinil")


def blend(first, second, share):
    node = nodes.new("ShaderNodeMix")
    node.data_type = "RGBA"
    for socket, value in ((node.inputs[0], share), (node.inputs[6], first), (node.inputs[7], second)):
        if isinstance(value, bpy.types.NodeSocket):
            links.new(value, socket)
        else:
            socket.default_value = value
    return node.outputs[2]


picture = nodes.new("ShaderNodeTexImage")
picture.image = bpy.data.images.load(logo)
picture.interpolation, picture.extension = "Cubic", "CLIP"
printed_side = blend((0.86, 0.86, 0.85, 1), picture.outputs["Color"], picture.outputs["Alpha"])
links.new(printed_side, skin.inputs["Base Color"])
# Los colores del logo se quedan como son: además de recibir luz, devuelven un poco.
links.new(picture.outputs["Color"], skin.inputs["Emission Color"])
skin.inputs["Emission Strength"].default_value = 0.2
skin.inputs["Roughness"].default_value = 0.2
skin.inputs["Specular IOR Level"].default_value = 0.45
# Al pegarla, el vinil copió las ondas del cartón y quedaron una que otra bolsita de aire.
place = nodes.new("ShaderNodeTexCoord")
lay = nodes.new("ShaderNodeMapping")
lay.inputs["Scale"].default_value = (1 / SHEET,) * 3
links.new(place.outputs["Object"], lay.inputs["Vector"])
under = nodes.new("ShaderNodeTexImage")
under.image = bpy.data.images.load(str(papers / "relieve.png"), check_existing=True)
under.image.colorspace_settings.name = "Non-Color"
under.projection, under.interpolation = "BOX", "Cubic"
links.new(lay.outputs["Vector"], under.inputs["Vector"])
air = nodes.new("ShaderNodeTexNoise")
air.inputs["Scale"].default_value, air.inputs["Detail"].default_value = 1.7, 2
links.new(place.outputs["Object"], air.inputs["Vector"])
pockets, ripples = nodes.new("ShaderNodeBump"), nodes.new("ShaderNodeBump")
pockets.inputs["Strength"].default_value, pockets.inputs["Distance"].default_value = 0.35, 0.09
ripples.inputs["Strength"].default_value, ripples.inputs["Distance"].default_value = 0.09, 0.02
links.new(air.outputs["Fac"], pockets.inputs["Height"])
links.new(under.outputs["Color"], ripples.inputs["Height"])
links.new(pockets.outputs["Normal"], ripples.inputs["Normal"])
links.new(ripples.outputs["Normal"], skin.inputs["Normal"])
mesh.materials.append(vinyl)

# La orilla de las tapas: dos caras de papel y, en medio, la onda.
edge, nodes, links, skin = material("onda")
place = nodes.new("ShaderNodeTexCoord")
split = nodes.new("ShaderNodeSeparateXYZ")
links.new(place.outputs["Object"], split.inputs[0])


def reckon(kind, a, b=None, c=None):
    node = nodes.new("ShaderNodeMath")
    node.operation = kind
    for i, value in enumerate((a, b, c)):
        if isinstance(value, bpy.types.NodeSocket):
            links.new(value, node.inputs[i])
        elif value is not None:
            node.inputs[i].default_value = value
    return node.outputs[0]


wave = reckon("MULTIPLY", reckon("SINE", reckon("MULTIPLY", split.outputs["X"], 2 * math.pi / 0.105)), T * 0.27)
inside = reckon("LESS_THAN", reckon("ABSOLUTE", reckon("SUBTRACT", split.outputs["Z"], wave)), T * 0.13)
liner = reckon("GREATER_THAN", reckon("ABSOLUTE", split.outputs["Z"]), T * 0.36)
pick = nodes.new("ShaderNodeMix")
pick.data_type = "RGBA"
pick.inputs[6].default_value, pick.inputs[7].default_value = (0.075, 0.036, 0.015, 1), (0.56, 0.35, 0.18, 1)
links.new(reckon("MAXIMUM", inside, liner), pick.inputs[0])
links.new(pick.outputs[2], skin.inputs["Base Color"])
skin.inputs["Roughness"].default_value = 0.9
for side in (-1, 1):
    lid = bpy.data.objects[f"tapa{side}"]
    lid.data.materials.append(edge)
    for face in lid.data.polygons:
        if abs(face.normal.y) > 0.9:
            face.material_index = 1

# «Este lado arriba», impreso en el costado con tinta que no cubrió pareja.
ink, nodes, links, skin = material("tinta")
skin.inputs["Base Color"].default_value = (0.055, 0.028, 0.014, 1)
skin.inputs["Roughness"].default_value = 0.9
skin.inputs["Specular IOR Level"].default_value = 0.1
patchy = nodes.new("ShaderNodeTexNoise")
patchy.inputs["Scale"].default_value, patchy.inputs["Detail"].default_value = 22, 6
reach = nodes.new("ShaderNodeMapRange")
reach.inputs["From Min"].default_value, reach.inputs["From Max"].default_value = 0.3, 0.5
reach.inputs["To Min"].default_value, reach.inputs["To Max"].default_value = 0.45, 0.9
links.new(patchy.outputs["Fac"], reach.inputs["Value"])
links.new(reach.outputs["Result"], skin.inputs["Alpha"])
points, faces = [], []
for middle in (-0.3, 0.3):
    for piece in ([(-0.075, 0), (0.075, 0), (0.075, 0.42), (-0.075, 0.42)], [(-0.21, 0.42), (0.21, 0.42), (0, 0.74)]):
        faces.append(tuple(range(len(points), len(points) + len(piece))))
        points += [(W / 2 + 0.024, middle + y, 1.0 + z) for y, z in piece]
faces.append(tuple(range(len(points), len(points) + 4)))
points += [(W / 2 + 0.024, y, z) for y, z in ((-0.58, 0.8), (0.58, 0.8), (0.58, 0.89), (-0.58, 0.89))]
mesh = bpy.data.meshes.new("arriba")
mesh.from_pydata(points, [], faces)
mesh.materials.append(ink)
printed = bpy.data.objects.new("arriba", mesh)
scene.collection.objects.link(printed)
printed.visible_shadow = False


def lamp(at, aim, power, size, color=(1, 1, 1)):
    data = bpy.data.lights.new("luz", "AREA")
    data.energy, data.size, data.color = power, size, color
    thing = bpy.data.objects.new("luz", data)
    thing.location = at
    thing.rotation_euler = (Vector(aim) - Vector(at)).to_track_quat("-Z", "Y").to_euler()
    scene.collection.objects.link(thing)


lamp((-2.6, -5.2, 9.5), (0, 0, 1.3), 1050, 4.5, (1, 0.965, 0.91))
lamp((6.5, -5, 3.5), (0, 0, 1.2), 150, 7, (0.88, 0.94, 1))
# El reflejo que cruza la calcomanía: una ventana alargada, justo donde el vinil la refleja hacia el ojo, y que solo la alumbra a ella.
shine = bpy.data.lights.new("reflejo", "AREA")
shine.shape, shine.size, shine.size_y, shine.energy = "RECTANGLE", 0.85, 9, 26
window = bpy.data.objects.new("reflejo", shine)
heart = Vector((0, wall, middle))
window.location = heart + 7 * Vector((-0.40, -0.85, -0.36)).normalized()
window.rotation_euler = (heart - window.location).to_track_quat("-Z", "Y").to_euler()
window.rotation_euler.rotate_axis("Z", math.radians(-32))
scene.collection.objects.link(window)
only = bpy.data.collections.new("solo-calcomania")
only.objects.link(seal)
window.light_linking.receiver_collection = only
world = bpy.data.worlds.new("cuarto")
scene.world = world
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (0.9, 0.95, 1, 1)
world.node_tree.nodes["Background"].inputs[1].default_value = 0.42

lens = bpy.data.cameras.new("ojo")
lens.lens = 85
eye = bpy.data.objects.new("ojo", lens)
scene.collection.objects.link(eye)
around, above, far = math.radians(21), math.radians(24), 13.6
aim = Vector((0.0, 0.0, H * 0.475))
eye.location = aim + far * Vector((math.sin(around) * math.cos(above), -math.cos(around) * math.cos(above), math.sin(above)))
eye.rotation_euler = (aim - eye.location).to_track_quat("-Z", "Y").to_euler()
scene.camera = eye

scene.render.engine = "CYCLES"
scene.cycles.samples = samples
scene.cycles.use_denoising = True
scene.render.film_transparent = True
scene.render.resolution_x = scene.render.resolution_y = pixels
scene.view_settings.view_transform = "Standard"
scene.render.threads_mode, scene.render.threads = "FIXED", 7
scene.render.image_settings.color_mode = "RGBA"
scene.render.filepath = out
bpy.ops.render.render(write_still=True)
