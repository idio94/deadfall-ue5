"""
DEADFALL - Quarantine Sector 07 (Unreal Engine 5 Asset Exporter)
Prepares /home/antigravity/deadfall-ue5/RawAssets/ from /home/antigravity/deadfall-webgpu/public/.

What this fixes for UE 5.4-5.9 Interchange:
  1. Joins every multi-mesh static asset (weapons, defenses, power core, hero props, world shell)
     into a SINGLE static mesh whose object & mesh data name EXACTLY match the .glb filename stem.
     This eliminates node-name collisions (e.g. Sentry/Flamer/Tesla all named "Base") and missing
     sub-meshes (e.g. FPS weapon hands/mags, police cruiser livery, gantry sign, armory screen).
  2. Wires real PBR textures (concrete.jpg, brick.jpg) + crisp emissive neon directly into
     sector07_shell.glb (which previously had 0 embedded textures).
  3. Splits moving defense GLBs so rotating parts have exact (0, 0, 0) local pivots:
       * SM_PowerCore_Base.glb + SM_PowerCore_Rotor.glb (attach at Z=+165cm)
       * SM_Sentry_Base.glb    + SM_Sentry_Head.glb     (attach at Z=+118cm)
       * SM_Flamer_Base.glb    + SM_Flamer_Head.glb     (attach at Z=+108cm)
     Turret heads are yawed 180 degrees about Blender Z so their barrels point along Blender +Y,
     the same forward axis as all FPS weapons and all zombies.
  4. Strips stray Icosphere bone-shape helper meshes from zombie GLBs and gives each zombie
     a unique armature/mesh prefix while preserving all vertex groups and skins.
  5. Normalizes every zombie rig to real METERS before export: the Mixamo armature object
     (scale 0.01 + rotation, bones in centimeters) is baked to an identity transform, bone-location
     F-curves are rescaled to match, the TPose clip is dropped and the remaining clips are renamed
     <asset>_Idle / <asset>_Walk / <asset>_Run. The exported .glb is then re-read and verified
     (node scale ~1, inverseBindMatrices scale ~1, Hips translation in meters) or the export aborts.

Run headless:
    blender -b -P Tools/export_ue5_assets.py
"""
import json
import math
import os
import re
import shutil
import struct
import sys
import bpy
from mathutils import Matrix, Vector

SRC_PUBLIC = "/home/antigravity/deadfall-webgpu/public"
DST_ROOT = "/home/antigravity/deadfall-ue5/RawAssets"
TEX_DIR = os.path.join(SRC_PUBLIC, "textures")

# Moving defense parts whose source forward axis is Blender -Y. They are yawed about Blender Z
# (through their (0,0,0) pivot) so the barrel/nozzle points along Blender +Y like weapons & zombies.
MOVING_PART_YAW_FIX = {
    "SM_Sentry_Head": math.pi,
    "SM_Flamer_Head": math.pi,
}

# The only clips a zombie GLB may contain (exported as <asset>_<clip>).
ZOMBIE_CLIPS = ("Idle", "Walk", "Run")

# Hips translation sanity bands in meters. Centimeter data lands around 90..120 and fails both.
HIPS_MIN_M = 0.8        # rest pose + per-clip average
HIPS_MAX_M = 1.6
HIPS_KEY_MIN_M = 0.3    # every single keyframe (allows crouches/lunges, still rejects cm data)
HIPS_KEY_MAX_M = 3.0

# Max allowed world-space drift of any bone between the source rig and the normalized rig.
POSE_POS_TOL_M = 1.0e-3
POSE_ROT_TOL_RAD = 1.0e-2

_BONE_LOC_PATH_RE = re.compile(r'^pose\.bones\["(.*)"\]\.location$')


def copy_file(src_rel, dst_rel):
    src = os.path.join(SRC_PUBLIC, src_rel)
    dst = os.path.join(DST_ROOT, dst_rel)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    if not os.path.isfile(src):
        print(f"[EXPORT][WARN] Missing source file: {src}", file=sys.stderr)
        return False
    shutil.copy2(src, dst)
    print(f"[EXPORT] Copied {dst_rel} ({os.path.getsize(dst) / 1024:.1f} KB)")
    return True


def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def import_glb(filepath):
    reset_scene()
    bpy.ops.import_scene.gltf(filepath=filepath)
    return list(bpy.context.scene.objects)


def collect_hierarchy(roots):
    out = set()
    stack = list(roots)
    while stack:
        o = stack.pop()
        if o in out:
            continue
        out.add(o)
        for c in o.children:
            stack.append(c)
    return list(out)


def set_origin_to_world_origin(obj):
    bpy.context.scene.cursor.location = (0.0, 0.0, 0.0)
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.origin_set(type="ORIGIN_CURSOR")


# --------------------------------------------------------------------------------------------
# Transform helpers
# --------------------------------------------------------------------------------------------
def _matrix_is_identity(mat, tol=1.0e-6):
    size = len(mat)
    return all(
        abs(mat[r][c] - (1.0 if r == c else 0.0)) <= tol
        for r in range(size)
        for c in range(size)
    )


def reset_object_transform(obj):
    """Force an exact identity object transform in EVERY rotation representation.

    The glTF importer leaves objects in QUATERNION rotation mode, where rotation_euler reads
    (0, 0, 0) even while the object is rotated, so all representations are cleared explicitly.
    """
    obj.matrix_parent_inverse = Matrix.Identity(4)
    obj.rotation_mode = "XYZ"
    obj.location = (0.0, 0.0, 0.0)
    obj.rotation_euler = (0.0, 0.0, 0.0)
    obj.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
    obj.rotation_axis_angle = (0.0, 0.0, 1.0, 0.0)
    obj.scale = (1.0, 1.0, 1.0)
    obj.delta_location = (0.0, 0.0, 0.0)
    obj.delta_rotation_euler = (0.0, 0.0, 0.0)
    obj.delta_rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
    obj.delta_scale = (1.0, 1.0, 1.0)


def bake_world_transform_into_mesh(obj):
    """Bake obj.matrix_world into its mesh data, then leave obj unparented at identity.

    Mirrored (negative-determinant) transforms get their winding flipped so faces never end up
    inside-out. Vertex groups, materials, UVs and shape keys are untouched.
    """
    mat = obj.matrix_world.copy()
    if obj.data.users > 1:
        obj.data = obj.data.copy()
    obj.parent = None
    if not _matrix_is_identity(mat):
        obj.data.transform(mat, shape_keys=True)
        if mat.determinant() < 0.0:
            obj.data.flip_normals()
        obj.data.update()
    reset_object_transform(obj)


def rotate_mesh_about_world_z(obj, angle_rad):
    """Rotate geometry about world Z through (0,0,0) and bake it (object stays at identity)."""
    obj.data.transform(Matrix.Rotation(angle_rad, 4, "Z"))
    obj.data.update()


def normalize_uv_layer_names(mesh_objs):
    """Ensure every mesh's primary UV layer is named 'UVMap' so join() merges UV0 cleanly."""
    for o in mesh_objs:
        if o.type != "MESH" or not o.data.uv_layers:
            continue
        uvs = o.data.uv_layers
        # Prefer the first UV layer as UVMap
        uvs[0].name = "UVMap"
        uvs.active_index = 0
        uvs[0].active_render = True


def join_meshes_to_single(objs, asset_name, shift_world_offset=None):
    """Join all MESH objects in objs into one object named asset_name with pivot at world (0,0,0)."""
    meshes = [o for o in objs if o.type == "MESH" and len(o.data.vertices) > 0]
    if not meshes:
        raise RuntimeError(f"No mesh objects found to export for '{asset_name}'")

    # Clear parent while keeping world transform, apply optional offset, normalize UVs
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        mat = o.matrix_world.copy()
        o.parent = None
        if shift_world_offset is not None:
            mat.translation = mat.translation - shift_world_offset
        o.matrix_world = mat
        # Ensure single-user mesh data before editing
        if o.data.users > 1:
            o.data = o.data.copy()

    bpy.context.view_layer.update()

    # Mirrored parts (negative scale) are baked up front with their winding flipped, so no
    # negative scale ever reaches join()/transform_apply() and no face ends up inside-out.
    for o in meshes:
        if o.matrix_world.determinant() < 0.0:
            print(f"[EXPORT] {asset_name}: baking mirrored (negative-scale) part '{o.name}' with flipped winding")
            bake_world_transform_into_mesh(o)
    bpy.context.view_layer.update()

    normalize_uv_layer_names(meshes)

    if len(meshes) > 1:
        bpy.ops.object.select_all(action="DESELECT")
        for o in meshes:
            o.select_set(True)
        bpy.context.view_layer.objects.active = meshes[0]
        bpy.ops.object.join()
        joined = bpy.context.view_layer.objects.active
    else:
        joined = meshes[0]

    # Bake rotation/scale cleanly while keeping pivot at world (0,0,0)
    set_origin_to_world_origin(joined)
    bpy.ops.object.select_all(action="DESELECT")
    joined.select_set(True)
    bpy.context.view_layer.objects.active = joined
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)

    joined.name = asset_name
    joined.data.name = asset_name
    return joined


def load_image_cached(filename, cache):
    if filename in cache:
        return cache[filename]
    path = os.path.join(TEX_DIR, filename)
    if not os.path.isfile(path):
        print(f"[EXPORT][WARN] Texture missing for shell: {path}", file=sys.stderr)
        return None
    img = bpy.data.images.load(path, check_existing=True)
    img.pack()
    cache[filename] = img
    return img


def wire_textured_material(mat, img, tint=(1.0, 1.0, 1.0), roughness=0.85, metallic=0.0):
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["Metallic"].default_value = metallic

    if img is not None:
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.image = img
        if tint != (1.0, 1.0, 1.0):
            mix = nt.nodes.new("ShaderNodeMix")
            mix.data_type = "RGBA"
            mix.blend_type = "MULTIPLY"
            mix.inputs["Factor"].default_value = 1.0
            mix.inputs[7].default_value = (tint[0], tint[1], tint[2], 1.0)
            nt.links.new(tex.outputs["Color"], mix.inputs[6])
            nt.links.new(mix.outputs[2], bsdf.inputs["Base Color"])
        else:
            nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    else:
        bsdf.inputs["Base Color"].default_value = (tint[0], tint[1], tint[2], 1.0)


def wire_emissive_material(mat, base_rgb, em_rgb, strength=5.0):
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    bsdf.inputs["Base Color"].default_value = (base_rgb[0], base_rgb[1], base_rgb[2], 1.0)
    bsdf.inputs["Roughness"].default_value = 0.35
    bsdf.inputs["Metallic"].default_value = 0.0
    if "Emission Color" in bsdf.inputs:
        bsdf.inputs["Emission Color"].default_value = (em_rgb[0], em_rgb[1], em_rgb[2], 1.0)
    elif "Emission" in bsdf.inputs:
        bsdf.inputs["Emission"].default_value = (em_rgb[0], em_rgb[1], em_rgb[2], 1.0)
    if "Emission Strength" in bsdf.inputs:
        bsdf.inputs["Emission Strength"].default_value = strength


def wire_sector07_shell_materials(obj):
    """Embed real PBR concrete/brick textures and crisp emissive neon into sector07_shell.glb."""
    cache = {}
    img_concrete = load_image_cached("concrete.jpg", cache)
    img_brick = load_image_cached("brick.jpg", cache)

    for mat in obj.data.materials:
        if mat is None:
            continue
        name = mat.name.lower()
        if name == "mat_overpass":
            wire_textured_material(mat, img_concrete, tint=(0.64, 0.66, 0.70), roughness=0.84)
        elif name == "mat_concrete":
            wire_textured_material(mat, img_concrete, tint=(0.82, 0.81, 0.79), roughness=0.88)
        elif name == "mat_brick":
            wire_textured_material(mat, img_brick, tint=(0.88, 0.82, 0.78), roughness=0.90)
        elif name == "mat_sidewalk":
            wire_textured_material(mat, img_concrete, tint=(0.74, 0.74, 0.72), roughness=0.80)
        elif name == "mat_recess":
            wire_textured_material(mat, img_concrete, tint=(0.18, 0.20, 0.24), roughness=0.92)
        elif name == "mat_neon_amber":
            wire_emissive_material(mat, (0.18, 0.09, 0.02), (1.0, 0.55, 0.12), strength=5.0)
        elif name == "mat_neon_red":
            wire_emissive_material(mat, (0.18, 0.02, 0.01), (1.0, 0.08, 0.05), strength=5.5)
        elif name == "mat_neon_cyan":
            wire_emissive_material(mat, (0.02, 0.15, 0.18), (0.08, 0.85, 0.95), strength=5.0)


# --------------------------------------------------------------------------------------------
# GLB read-back (used to verify what was actually written to disk)
# --------------------------------------------------------------------------------------------
_GLTF_COMPONENTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def read_glb(filepath):
    """Return (gltf_json_dict, bin_chunk_bytes) of a binary .glb file."""
    with open(filepath, "rb") as f:
        data = f.read()
    if len(data) < 12:
        raise RuntimeError(f"Not a GLB file (too small): {filepath}")
    magic, _version, _length = struct.unpack_from("<4sII", data, 0)
    if magic != b"glTF":
        raise RuntimeError(f"Not a GLB file (bad magic): {filepath}")
    gltf = None
    bin_chunk = b""
    offset = 12
    while offset + 8 <= len(data):
        chunk_len, chunk_type = struct.unpack_from("<I4s", data, offset)
        offset += 8
        chunk = data[offset:offset + chunk_len]
        offset += chunk_len
        if chunk_type == b"JSON":
            gltf = json.loads(chunk.decode("utf-8"))
        elif chunk_type == b"BIN\x00":
            bin_chunk = chunk
    if gltf is None:
        raise RuntimeError(f"GLB has no JSON chunk: {filepath}")
    return gltf, bin_chunk


def _read_float_accessor(gltf, bin_chunk, accessor_index):
    """Read a FLOAT accessor from the GLB BIN chunk as a list of tuples."""
    acc = gltf["accessors"][accessor_index]
    if acc.get("componentType") != 5126:
        raise RuntimeError(f"Accessor {accessor_index} is not FLOAT (componentType={acc.get('componentType')})")
    ncomp = _GLTF_COMPONENTS[acc["type"]]
    count = acc["count"]
    if "bufferView" not in acc:
        return [tuple([0.0] * ncomp) for _ in range(count)]
    view = gltf["bufferViews"][acc["bufferView"]]
    if view.get("buffer", 0) != 0:
        raise RuntimeError(f"Accessor {accessor_index} does not live in the GLB BIN chunk")
    stride = view.get("byteStride") or ncomp * 4
    base = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
    fmt = "<%df" % ncomp
    return [struct.unpack_from(fmt, bin_chunk, base + i * stride) for i in range(count)]


def _node_trs(node):
    """Return (translation[3], rotation_xyzw[4], scale[3]) of a glTF node."""
    if "matrix" in node:
        m = node["matrix"]  # column-major
        mat = Matrix([[m[c * 4 + r] for c in range(4)] for r in range(4)])
        loc, rot, scl = mat.decompose()
        return [loc.x, loc.y, loc.z], [rot.x, rot.y, rot.z, rot.w], [scl.x, scl.y, scl.z]
    return (
        list(node.get("translation", [0.0, 0.0, 0.0])),
        list(node.get("rotation", [0.0, 0.0, 0.0, 1.0])),
        list(node.get("scale", [1.0, 1.0, 1.0])),
    )


def _vec_len(values):
    return math.sqrt(sum(v * v for v in values))


def _node_is_identity(node, tol=1.0e-4):
    loc, rot, scl = _node_trs(node)
    return (
        _vec_len(loc) <= tol
        and _vec_len(rot[:3]) <= tol
        and all(abs(c - 1.0) <= tol for c in scl)
    )


def verify_static_glb(filepath):
    """A static asset must be written with pure identity node transforms (no stale scale/rotation)."""
    gltf, _ = read_glb(filepath)
    bad = []
    for node in gltf.get("nodes", []):
        if not _node_is_identity(node):
            loc, rot, scl = _node_trs(node)
            bad.append(f"node '{node.get('name')}' T={loc} R={rot} S={scl}")
    if bad:
        raise RuntimeError(
            f"[VERIFY FAIL] {os.path.basename(filepath)}: static mesh exported with unapplied transform: "
            + "; ".join(bad)
        )


def verify_zombie_glb(filepath, rig_name, expected_anims):
    """Re-read the exported zombie .glb and prove it is in METERS with only the expected clips."""
    fname = os.path.basename(filepath)
    gltf, bin_chunk = read_glb(filepath)
    nodes = gltf.get("nodes", [])
    skins = gltf.get("skins", [])
    errors = []
    notes = []

    if not skins:
        raise RuntimeError(f"[VERIFY FAIL] {fname}: no skin was exported")

    parent_of = {c: i for i, n in enumerate(nodes) for c in n.get("children", [])}
    joints = set()
    for skin in skins:
        joints.update(skin.get("joints", []))

    # 1. No node anywhere may carry a baked-in scale, and the armature node (plus every other
    #    non-joint ancestor of the skeleton) must be a pure identity transform.
    for i, node in enumerate(nodes):
        _, _, scl = _node_trs(node)
        if any(abs(c - 1.0) > 1.0e-3 for c in scl):
            errors.append(f"node {i} '{node.get('name')}' has scale {scl} (expected 1.0)")

    must_be_identity = set()
    rig_idx = next((i for i, n in enumerate(nodes) if n.get("name") == rig_name), None)
    if rig_idx is None:
        notes.append(f"armature node '{rig_name}' not present by name")
    else:
        must_be_identity.add(rig_idx)
    for j in joints:
        p = parent_of.get(j)
        while p is not None:
            if p not in joints:
                must_be_identity.add(p)
            p = parent_of.get(p)
    for i in sorted(must_be_identity):
        if not _node_is_identity(nodes[i]):
            loc, rot, scl = _node_trs(nodes[i])
            errors.append(f"armature/ancestor node '{nodes[i].get('name')}' is not identity: T={loc} R={rot} S={scl}")
    rig_scale = _node_trs(nodes[rig_idx])[2] if rig_idx is not None else [1.0, 1.0, 1.0]

    # 2. inverseBindMatrices: every 3x3 axis must have unit length (cm rigs show 100.0 here).
    ibm_lo, ibm_hi = float("inf"), 0.0
    for si, skin in enumerate(skins):
        if "inverseBindMatrices" not in skin:
            errors.append(f"skin {si} has no inverseBindMatrices")
            continue
        for m in _read_float_accessor(gltf, bin_chunk, skin["inverseBindMatrices"]):
            for c in range(3):
                axis_len = _vec_len(m[c * 4:c * 4 + 3])
                ibm_lo = min(ibm_lo, axis_len)
                ibm_hi = max(ibm_hi, axis_len)
    if ibm_hi > 0.0 and (ibm_lo < 0.99 or ibm_hi > 1.01):
        errors.append(f"inverseBindMatrices 3x3 scale range [{ibm_lo:.4f}, {ibm_hi:.4f}] (expected ~1.0)")

    # 3. Hips rest translation must be in meters.
    hips_idx = None
    for j in sorted(joints):
        if nodes[j].get("name", "").lower().endswith("hips"):
            hips_idx = j
            break
    if hips_idx is None:
        for j in sorted(joints):
            if "hips" in nodes[j].get("name", "").lower():
                hips_idx = j
                break
    hips_rest = None
    if hips_idx is None:
        errors.append("no '*Hips' joint found in skin (joints: %s)" % [nodes[j].get("name") for j in sorted(joints)][:8])
    else:
        hips_rest = _vec_len(_node_trs(nodes[hips_idx])[0])
        if not (HIPS_MIN_M <= hips_rest <= HIPS_MAX_M):
            errors.append(
                f"'{nodes[hips_idx].get('name')}' rest translation magnitude {hips_rest:.4f} "
                f"(expected {HIPS_MIN_M}..{HIPS_MAX_M} m)"
            )

    # 4. Animations: exactly the expected clips (no TPose), Hips translation keys in meters.
    anims = gltf.get("animations", [])
    anim_names = [a.get("name", "") for a in anims]
    if sorted(anim_names) != sorted(expected_anims):
        errors.append(f"animations are {sorted(anim_names)} (expected exactly {sorted(expected_anims)})")
    anim_reports = []
    for anim in anims:
        values = None
        for ch in anim.get("channels", []):
            target = ch.get("target", {})
            if hips_idx is not None and target.get("node") == hips_idx and target.get("path") == "translation":
                sampler = anim["samplers"][ch["sampler"]]
                values = _read_float_accessor(gltf, bin_chunk, sampler["output"])
                if sampler.get("interpolation") == "CUBICSPLINE":
                    values = values[1::3]  # (in-tangent, value, out-tangent) triples
                break
        if not values:
            notes.append(f"'{anim.get('name')}' has no Hips translation channel (rest value applies)")
            continue
        mags = [_vec_len(v) for v in values]
        lo, hi, mean = min(mags), max(mags), sum(mags) / len(mags)
        anim_reports.append(f"{anim.get('name')} |Hips.t|={lo:.3f}..{hi:.3f} ({len(mags)} keys)")
        if not (HIPS_MIN_M <= mean <= HIPS_MAX_M):
            errors.append(
                f"animation '{anim.get('name')}' average Hips translation magnitude {mean:.4f} "
                f"(expected {HIPS_MIN_M}..{HIPS_MAX_M} m)"
            )
        if lo < HIPS_KEY_MIN_M or hi > HIPS_KEY_MAX_M:
            errors.append(
                f"animation '{anim.get('name')}' Hips translation keyframes span {lo:.4f}..{hi:.4f} "
                f"(expected within {HIPS_KEY_MIN_M}..{HIPS_KEY_MAX_M} m)"
            )

    for note in notes:
        print(f"[VERIFY][NOTE] {fname}: {note}")
    if errors:
        raise RuntimeError(f"[VERIFY FAIL] {fname}:\n  - " + "\n  - ".join(errors))
    hips_txt = f"{hips_rest:.3f} m" if hips_rest is not None else "n/a"
    print(
        f"[VERIFY OK] {fname}: armature scale={tuple(round(c, 4) for c in rig_scale)}, "
        f"IBM 3x3 scale={ibm_lo:.4f}..{ibm_hi:.4f}, Hips rest |t|={hips_txt}, "
        f"{len(joints)} joints, anims: " + "; ".join(anim_reports)
    )


# --------------------------------------------------------------------------------------------
# Export
# --------------------------------------------------------------------------------------------
def filter_gltf_export_kwargs(kwargs):
    """Drop any kwarg this Blender's glTF exporter does not know, so the export can never crash on it."""
    try:
        supported = set(bpy.ops.export_scene.gltf.get_rna_type().properties.keys())
    except Exception:
        return kwargs
    out = {}
    for key, value in kwargs.items():
        if key in supported:
            out[key] = value
        else:
            print(f"[EXPORT][WARN] glTF exporter has no option '{key}' in this Blender; skipping it", file=sys.stderr)
    return out


def export_selected(objs, filepath, is_skeletal=False):
    os.makedirs(os.path.dirname(filepath), exist_ok=True)

    if not is_skeletal:
        # Static meshes must leave here unparented with an identity transform: any stale
        # rotation, (negative) scale or offset is baked into the mesh data first.
        bpy.context.view_layer.update()
        for o in objs:
            if o.type == "MESH" and (o.parent is not None or not _matrix_is_identity(o.matrix_world)):
                print(f"[EXPORT] {o.name}: baking leftover object transform into mesh data before export")
                bake_world_transform_into_mesh(o)
        bpy.context.view_layer.update()

    bpy.ops.object.select_all(action="DESELECT")
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    kwargs = dict(
        filepath=filepath,
        export_format="GLB",
        export_yup=True,
        export_apply=False,
        use_selection=True,
        export_materials="EXPORT",
        export_texcoords=True,
        export_normals=True,
    )
    if is_skeletal:
        kwargs.update(
            export_skins=True,
            export_animations=True,
            export_animation_mode="ACTIONS",       # one glTF animation per action
            export_anim_single_armature=True,      # include every armature action in bpy.data.actions
            export_force_sampling=True,
            export_frame_range=False,              # full clip length, not the scene playback range
            export_reset_pose_bones=True,          # no pose bleed between clips
            export_rest_position_armature=True,    # joints' rest pose = bind pose
        )
    bpy.ops.export_scene.gltf(**filter_gltf_export_kwargs(kwargs))
    size_kb = os.path.getsize(filepath) / 1024.0
    print(f"[EXPORT] Exported {os.path.relpath(filepath, DST_ROOT)} ({size_kb:.1f} KB, {len(objs)} obj)")

    if not is_skeletal:
        verify_static_glb(filepath)


def export_static_glb(src_glb, dst_rel, wire_shell=False):
    asset_name = os.path.splitext(os.path.basename(dst_rel))[0]
    objs = import_glb(src_glb)
    joined = join_meshes_to_single(objs, asset_name)
    if wire_shell:
        wire_sector07_shell_materials(joined)
    export_selected([joined], os.path.join(DST_ROOT, dst_rel))


def split_defense(src_glb, base_rel, moving_rel, moving_name, expected_z_m=None, moving_yaw_deg=0.0):
    objs = import_glb(src_glb)
    moving_roots = [o for o in objs if o.name == moving_name or o.name.startswith(moving_name + ".")]
    if not moving_roots:
        raise RuntimeError(f"Could not find node '{moving_name}' in {src_glb}. Found: {[o.name for o in objs]}")

    moving_set = set(collect_hierarchy(moving_roots))
    base_objs = [o for o in objs if o not in moving_set]

    pivot = moving_roots[0].matrix_world.translation.copy()
    print(f"[EXPORT] {os.path.basename(src_glb)}: '{moving_name}' pivot = ({pivot.x:.3f}, {pivot.y:.3f}, {pivot.z:.3f}) m (expected Z={expected_z_m})")

    base_name = os.path.splitext(os.path.basename(base_rel))[0]
    moving_asset_name = os.path.splitext(os.path.basename(moving_rel))[0]

    # Join base into one clean object at origin
    base_joined = join_meshes_to_single(base_objs, base_name)
    export_selected([base_joined], os.path.join(DST_ROOT, base_rel))

    # Re-import fresh so join on base doesn't mutate moving objects or materials
    objs2 = import_glb(src_glb)
    moving_roots2 = [o for o in objs2 if o.name == moving_name or o.name.startswith(moving_name + ".")]
    moving_list2 = collect_hierarchy(moving_roots2)
    moving_joined = join_meshes_to_single(moving_list2, moving_asset_name, shift_world_offset=pivot)

    # Unify forward axis: turret heads are authored barrel -Y; yaw them about the (0,0,0) pivot
    # so the barrel points along Blender +Y (same as every FPS weapon and zombie).
    # An explicit moving_yaw_deg argument REPLACES the table value (the two are never added up).
    if abs(moving_yaw_deg) > 1.0e-9:
        yaw_fix = math.radians(moving_yaw_deg)
    else:
        yaw_fix = MOVING_PART_YAW_FIX.get(moving_asset_name, 0.0)
    if abs(yaw_fix) > 1.0e-9:
        rotate_mesh_about_world_z(moving_joined, yaw_fix)
        print(f"[EXPORT] {moving_asset_name}: yawed {math.degrees(yaw_fix):.0f} deg about Blender Z (forward is now +Y, pivot stays at origin)")

    export_selected([moving_joined], os.path.join(DST_ROOT, moving_rel))


# --------------------------------------------------------------------------------------------
# Zombie rig normalization (Mixamo centimeter rig -> identity armature in meters)
# --------------------------------------------------------------------------------------------
def _detach_animation(id_block):
    ad = id_block.animation_data
    if ad is None:
        return
    ad.action = None
    for track in list(ad.nla_tracks):
        ad.nla_tracks.remove(track)


def _classify_zombie_clip(label):
    """Map an action / NLA-track label to 'Idle' | 'Walk' | 'Run' | 'TPose' | None."""
    norm = re.sub(r"[^a-z]", "", label.lower())
    if not norm:
        return None
    if "tpose" in norm or "bindpose" in norm or "restpose" in norm:
        return "TPose"
    for clip in ZOMBIE_CLIPS:
        if norm.startswith(clip.lower()):
            return clip
    hits = [clip for clip in ZOMBIE_CLIPS if clip.lower() in norm]
    return hits[0] if len(hits) == 1 else None


def prepare_zombie_actions(asset_name, orig_arm_name):
    """Delete TPose (and anything that is not Idle/Walk/Run) and rename the survivors.

    Returns {"Idle": action, "Walk": action, "Run": action}, named <asset_name>_<clip>.
    Everything is detached from objects/NLA here; bind_zombie_actions() re-attaches it cleanly.
    """
    # The importer stores the pure glTF animation name on the NLA track; use it as the best hint.
    hints = {}
    for o in bpy.data.objects:
        ad = o.animation_data
        if ad is None:
            continue
        for track in ad.nla_tracks:
            for strip in track.strips:
                if strip.action is not None:
                    hints.setdefault(strip.action.name, []).append(track.name)

    for o in bpy.data.objects:
        _detach_animation(o)
    for key in bpy.data.shape_keys:
        _detach_animation(key)

    suffix = "_" + orig_arm_name
    candidates = {}
    for act in list(bpy.data.actions):
        labels = list(hints.get(act.name, []))
        if act.name.endswith(suffix):
            labels.append(act.name[:-len(suffix)])
        labels.append(act.name)
        clip = next((c for c in (_classify_zombie_clip(lbl) for lbl in labels) if c is not None), None)
        bone_curves = sum(1 for fc in act.fcurves if fc.data_path.startswith("pose.bones["))
        if clip in ZOMBIE_CLIPS and bone_curves > 0:
            candidates.setdefault(clip, []).append((bone_curves, act))
        else:
            print(f"[EXPORT] {asset_name}: removing action '{act.name}' (classified as {clip}, {bone_curves} bone curves) - never exported")
            bpy.data.actions.remove(act, do_unlink=True)

    actions = {}
    for clip in ZOMBIE_CLIPS:
        found = sorted(candidates.get(clip, []), key=lambda item: item[0], reverse=True)
        if not found:
            available = sorted(a.name for lst in candidates.values() for _, a in lst)
            raise RuntimeError(f"{asset_name}: no '{clip}' animation found in source (usable actions: {available})")
        actions[clip] = found[0][1]
        for _, dup in found[1:]:
            print(f"[EXPORT][WARN] {asset_name}: removing duplicate '{clip}' action '{dup.name}'", file=sys.stderr)
            bpy.data.actions.remove(dup, do_unlink=True)

    for clip, act in actions.items():
        # Object-level curves would re-animate the armature object away from identity.
        for fc in [fc for fc in act.fcurves if not fc.data_path.startswith("pose.bones[")]:
            print(f"[EXPORT][WARN] {asset_name}: dropping non-bone F-curve '{fc.data_path}[{fc.array_index}]' from '{act.name}'", file=sys.stderr)
            act.fcurves.remove(fc)
        target = f"{asset_name}_{clip}"
        act.name = target
        if act.name != target:
            raise RuntimeError(f"{asset_name}: could not name action '{target}' (got '{act.name}')")
        act.use_fake_user = True
    return actions


def bind_zombie_actions(arm, actions):
    """One muted single-strip NLA track per clip (track name == action name) + Idle as active action."""
    ad = arm.animation_data or arm.animation_data_create()
    for clip in ZOMBIE_CLIPS:
        act = actions[clip]
        track = ad.nla_tracks.new()
        track.name = act.name
        strip = track.strips.new(act.name, int(math.floor(act.frame_range[0])), act)
        strip.name = act.name
        track.mute = True
    ad.action = actions[ZOMBIE_CLIPS[0]]
    bpy.context.scene.frame_set(int(math.floor(actions[ZOMBIE_CLIPS[0]].frame_range[0])))


def _clear_pose(arm):
    for pb in arm.pose.bones:
        pb.location = (0.0, 0.0, 0.0)
        pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
        pb.rotation_euler = (0.0, 0.0, 0.0)
        pb.rotation_axis_angle = (0.0, 0.0, 1.0, 0.0)
        pb.scale = (1.0, 1.0, 1.0)


def sample_world_pose(arm, actions, samples=4):
    """World-space matrix of every pose bone at a few frames of every clip (for before/after proof)."""
    scene = bpy.context.scene
    ad = arm.animation_data or arm.animation_data_create()
    restore_frame = scene.frame_current
    out = {}
    for clip, act in actions.items():
        ad.action = act
        f0, f1 = act.frame_range
        frames = sorted({int(round(f0 + (f1 - f0) * i / (samples - 1))) for i in range(samples)})
        for frame in frames:
            scene.frame_set(frame)
            arm_eval = arm.evaluated_get(bpy.context.evaluated_depsgraph_get())
            world = arm_eval.matrix_world.copy()
            out[(clip, frame)] = {pb.name: world @ pb.matrix for pb in arm_eval.pose.bones}
    ad.action = None
    scene.frame_set(restore_frame)
    return out


def compare_world_pose(before, after):
    """Return (max position drift in m, max rotation drift in rad) between two sample sets."""
    max_pos = 0.0
    max_rot = 0.0
    for key, bones in before.items():
        for name, mat_a in bones.items():
            mat_b = after[key][name]
            loc_a, rot_a, _ = mat_a.decompose()
            loc_b, rot_b, _ = mat_b.decompose()
            max_pos = max(max_pos, (loc_a - loc_b).length)
            angle = rot_a.rotation_difference(rot_b).angle
            max_rot = max(max_rot, min(angle, 2.0 * math.pi - angle))
    return max_pos, max_rot


def _unescape_identifier(text):
    unescape = getattr(bpy.utils, "unescape_identifier", None)
    return unescape(text) if unescape is not None else text


def _rotate_location_curves(curves, rot_mat, action_name, bone_name):
    """Rotate an XYZ location curve triplet by rot_mat (only needed for armature-space locations)."""
    if sorted(curves) != [0, 1, 2]:
        raise RuntimeError(f"{action_name}: bone '{bone_name}' needs all 3 location curves to be rotated safely")
    kps = [curves[i].keyframe_points for i in range(3)]
    count = len(kps[0])
    if any(len(k) != count for k in kps) or any(
        abs(kps[0][j].co.x - kps[a][j].co.x) > 1.0e-4 for a in (1, 2) for j in range(count)
    ):
        raise RuntimeError(f"{action_name}: bone '{bone_name}' location keys are not frame-aligned; cannot rotate safely")
    for j in range(count):
        for attr in ("co", "handle_left", "handle_right"):
            vec = rot_mat @ Vector([getattr(kps[a][j], attr).y for a in range(3)])
            for a in range(3):
                getattr(kps[a][j], attr).y = vec[a]


def rescale_action_bone_locations(action, arm, scale_factor, rot_mat):
    """Rescale every pose-bone location F-curve after the armature object transform was baked.

    Baking the object matrix M = T * R * s into the bones rotates every bone's rest frame by R and
    scales every rest offset by s. pose.bones[...].location is expressed in the bone's OWN rest
    frame, which rotated along with it, so the channel values only need the uniform scale s
    (rotating them by R as well would apply the rotation twice). Rotation/scale channels are
    unitless in bone space and stay untouched. The one exception is a root bone with
    use_local_location disabled: its location is in armature axes and is rotated by R first.
    """
    rot_is_identity = _matrix_is_identity(rot_mat, 1.0e-6)
    curves_by_bone = {}
    for fc in action.fcurves:
        match = _BONE_LOC_PATH_RE.match(fc.data_path)
        if match:
            curves_by_bone.setdefault(_unescape_identifier(match.group(1)), {})[fc.array_index] = fc

    touched = 0
    for bone_name, curves in curves_by_bone.items():
        bone = arm.data.bones.get(bone_name)
        if bone is not None and bone.parent is None and not bone.use_local_location and not rot_is_identity:
            _rotate_location_curves(curves, rot_mat, action.name, bone_name)
        for fc in curves.values():
            for kp in fc.keyframe_points:
                kp.co.y *= scale_factor
                kp.handle_left.y *= scale_factor
                kp.handle_right.y *= scale_factor
            fc.update()
            touched += 1
    return touched


def normalize_zombie_rig(arm, meshes, actions):
    """Bake the armature object transform (Mixamo: scale 0.01 + rotation) into bones, meshes & clips.

    Afterwards: armature + meshes are at exact identity, bones/vertices are in world METERS, and
    every clip reproduces the original world-space motion (proven by before/after sampling).
    """
    asset = arm.name
    view_layer = bpy.context.view_layer

    arm.data.pose_position = "POSE"
    before = sample_world_pose(arm, actions)

    # Everything below is measured/baked in REST position with no action driving the rig.
    if arm.animation_data is not None:
        arm.animation_data.action = None
    _clear_pose(arm)
    arm.data.pose_position = "REST"
    view_layer.update()

    # Capture the transform BEFORE applying anything. matrix_world is used on purpose:
    # rotation_euler is meaningless while the importer's QUATERNION rotation mode is active.
    arm_world = arm.matrix_world.copy()
    loc, rot_q, scl = arm_world.decompose()
    scale_factor = (abs(scl.x) + abs(scl.y) + abs(scl.z)) / 3.0
    if scale_factor <= 0.0 or arm_world.determinant() <= 0.0:
        raise RuntimeError(f"{asset}: armature has a mirrored/degenerate transform (scale={tuple(scl)}); cannot normalize")
    if max(abs(abs(c) - scale_factor) for c in scl) > 1.0e-4 * scale_factor:
        raise RuntimeError(f"{asset}: armature scale {tuple(scl)} is non-uniform; cannot bake it without distortion")
    rot_mat = rot_q.to_matrix()
    rot_deg = tuple(round(math.degrees(a), 3) for a in rot_q.to_euler("XYZ"))
    print(
        f"[EXPORT] {asset}: baking armature transform loc=({loc.x:.4f}, {loc.y:.4f}, {loc.z:.4f}) "
        f"rot_xyz_deg={rot_deg} scale_factor={scale_factor:.6f} (rotation_mode was {arm.rotation_mode})"
    )

    # Skinned meshes: bake their world matrix into the vertices (-> world meters, identity object).
    for m in meshes:
        bone_parent = m.parent_bone if (m.parent == arm and m.parent_type == "BONE") else ""
        bake_world_transform_into_mesh(m)
        if bone_parent and not any(vg.name in arm.data.bones for vg in m.vertex_groups):
            # Rigid bone-parented attachment: keep it following its bone through a full-weight group.
            group = m.vertex_groups.get(bone_parent) or m.vertex_groups.new(name=bone_parent)
            group.add(list(range(len(m.data.vertices))), 1.0, "REPLACE")
            print(f"[EXPORT] {asset}: '{m.name}' was bone-parented; skinned 100% to '{bone_parent}'")

    # Armature: bake loc/rot/scale into the bones (roll-preserving), leaving an identity object.
    arm.parent = None
    arm.matrix_world = arm_world
    view_layer.update()
    if not _matrix_is_identity(arm_world, 1.0e-7):
        bpy.ops.object.select_all(action="DESELECT")
        arm.select_set(True)
        view_layer.objects.active = arm
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    reset_object_transform(arm)
    arm.data.update_tag()
    view_layer.update()
    if not _matrix_is_identity(arm.matrix_world, 1.0e-6):
        raise RuntimeError(f"{asset}: armature transform is still not identity after apply: {arm.matrix_world}")

    # Re-attach meshes: identity transform, identity parent inverse, one Armature modifier -> arm.
    for m in meshes:
        m.parent = arm
        m.parent_type = "OBJECT"
        reset_object_transform(m)
        arm_mods = [md for md in m.modifiers if md.type == "ARMATURE"]
        if not arm_mods:
            arm_mods = [m.modifiers.new(name="Armature", type="ARMATURE")]
        for extra in arm_mods[1:]:
            m.modifiers.remove(extra)
        arm_mods[0].object = arm
        arm_mods[0].use_vertex_groups = True
    view_layer.update()

    # transform_apply does NOT touch animation data: rescale bone-location F-curves to match.
    for clip, act in actions.items():
        touched = rescale_action_bone_locations(act, arm, scale_factor, rot_mat)
        print(f"[EXPORT] {asset}: '{act.name}' rescaled {touched} bone-location F-curves by {scale_factor:.6f}")

    # Proof: every bone of every clip is where it was in world space before normalization.
    arm.data.pose_position = "POSE"
    after = sample_world_pose(arm, actions)
    _clear_pose(arm)
    max_pos, max_rot = compare_world_pose(before, after)
    if max_pos > POSE_POS_TOL_M or max_rot > POSE_ROT_TOL_RAD:
        raise RuntimeError(
            f"[VERIFY FAIL] {asset}: normalized animation drifted from the source motion "
            f"(max position error {max_pos:.6f} m, max rotation error {max_rot:.6f} rad)"
        )
    print(
        f"[VERIFY OK] {asset}: world-space animated pose preserved 1:1 "
        f"(max position error {max_pos * 1000.0:.4f} mm, max rotation error {max_rot:.6f} rad, {len(before)} samples)"
    )


def report_zombie_rig(arm, meshes):
    """Print the normalized rig's real-world dimensions; abort on a gross unit error."""
    z_min, z_max = float("inf"), float("-inf")
    for m in meshes:
        count = len(m.data.vertices)
        if count == 0:
            continue
        co = [0.0] * (count * 3)
        m.data.vertices.foreach_get("co", co)
        zs = co[2::3]
        z_min = min(z_min, min(zs))
        z_max = max(z_max, max(zs))
    height = z_max - z_min
    hips = next((b for b in arm.data.bones if b.name.lower().endswith("hips")), None)
    hips_txt = f"'{hips.name}' head Z={hips.head_local.z:.3f} m" if hips is not None else "no Hips bone"
    print(
        f"[EXPORT] {arm.name}: arm scale={tuple(round(c, 4) for c in arm.scale)} "
        f"rot={tuple(round(a, 4) for a in arm.rotation_euler)} loc={tuple(round(c, 4) for c in arm.location)} | "
        f"{hips_txt} | mesh height={height:.3f} m, feet Z={z_min:.3f} m"
    )
    if not (0.5 <= height <= 5.0):
        raise RuntimeError(f"[VERIFY FAIL] {arm.name}: mesh height {height:.3f} m is not a human-scale zombie in meters")
    if not (1.4 <= height <= 2.6) or abs(z_min) > 0.15:
        print(f"[EXPORT][WARN] {arm.name}: unusual proportions (height={height:.3f} m, feet Z={z_min:.3f} m)", file=sys.stderr)


def export_zombie_glb(src_glb, dst_rel):
    """Export a clean, meter-scale, identity-transform skeletal zombie with Idle/Walk/Run only."""
    asset_name = os.path.splitext(os.path.basename(dst_rel))[0]
    objs = import_glb(src_glb)

    armatures = [o for o in objs if o.type == "ARMATURE"]
    if not armatures:
        raise RuntimeError(f"No armature found in {src_glb}")
    arm = armatures[0]
    orig_arm_name = arm.name
    arm.name = f"{asset_name}_Rig"
    arm.data.name = f"{asset_name}_Skeleton"

    # Keep only meshes that actually belong to / deform with the armature (drops stray Icosphere!)
    keep_meshes = []
    for o in objs:
        if o.type != "MESH":
            continue
        if o.name.lower().startswith("icosphere"):
            continue
        if o.parent == arm or any(m.type == "ARMATURE" and m.object == arm for m in o.modifiers):
            keep_meshes.append(o)

    if not keep_meshes:
        raise RuntimeError(f"No skinned meshes found in {src_glb}")

    # Give primary body mesh the exact SK_Zombie_<Type> name; suffix attachments cleanly
    keep_meshes.sort(key=lambda m: len(m.data.vertices), reverse=True)
    for idx, m in enumerate(keep_meshes):
        if m.data.users > 1:
            m.data = m.data.copy()
        suffix = "" if idx == 0 else f"_Part{idx}"
        m.name = f"{asset_name}{suffix}"
        m.data.name = f"{asset_name}{suffix}"

    # 1. Only Idle/Walk/Run survive (TPose is deleted), named <asset>_<clip>.
    actions = prepare_zombie_actions(asset_name, orig_arm_name)

    # 2. Identity armature + meshes in meters, clips rescaled to match (world motion preserved).
    normalize_zombie_rig(arm, keep_meshes, actions)
    bind_zombie_actions(arm, actions)
    report_zombie_rig(arm, keep_meshes)

    # 3. Export, then prove the file on disk is in meters with exactly the expected clips.
    dst = os.path.join(DST_ROOT, dst_rel)
    export_selected([arm] + keep_meshes, dst, is_skeletal=True)
    verify_zombie_glb(dst, arm.name, [act.name for act in actions.values()])


def main():
    print("[EXPORT] Starting DEADFALL UE5 clean asset export (Blender 4.0.2)...")

    # 1. World & Hero Props (single joined meshes matching filename stems + textured shell!)
    export_static_glb(os.path.join(SRC_PUBLIC, "models/sector07_shell.glb"), "World/sector07_shell.glb", wire_shell=True)
    for name in [
        "hero_police_cruiser.glb",
        "hero_mrap_convoy.glb",
        "hero_burnt_sedan.glb",
        "hero_armory_station.glb",
        "hero_traffic_gantry.glb",
    ]:
        export_static_glb(os.path.join(SRC_PUBLIC, f"models/hero_props/{name}"), f"World/{name}")

    # 2. Static Defenses (single joined meshes matching filename stems!)
    export_static_glb(os.path.join(SRC_PUBLIC, "models/defenses/turret_tesla.glb"), "Defenses/SM_Tesla_Full.glb")
    export_static_glb(os.path.join(SRC_PUBLIC, "models/defenses/defense_barricade.glb"), "Defenses/SM_Barricade_Full.glb")

    # 3. Split Moving Defenses (exact origin pivots + unique names matching stems!)
    #    Sentry/Flamer heads are additionally yawed 180 deg (see MOVING_PART_YAW_FIX) -> barrel +Y.
    split_defense(
        os.path.join(SRC_PUBLIC, "models/defenses/hero_power_core.glb"),
        "Defenses/SM_PowerCore_Base.glb",
        "Defenses/SM_PowerCore_Rotor.glb",
        "CoreRotor",
        expected_z_m=1.65,
    )
    split_defense(
        os.path.join(SRC_PUBLIC, "models/defenses/turret_sentry.glb"),
        "Defenses/SM_Sentry_Base.glb",
        "Defenses/SM_Sentry_Head.glb",
        "Head",
        expected_z_m=1.18,
        moving_yaw_deg=180.0,
    )
    split_defense(
        os.path.join(SRC_PUBLIC, "models/defenses/turret_flamer.glb"),
        "Defenses/SM_Flamer_Base.glb",
        "Defenses/SM_Flamer_Head.glb",
        "Head",
        expected_z_m=1.08,
        moving_yaw_deg=180.0,
    )

    # 4. FPS Weapons (single joined mesh including gloved hands + sleeves!)
    weapons = [
        ("fps_pistol.glb", "SM_FPS_M9.glb"),
        ("fps_mp7.glb", "SM_FPS_MP7.glb"),
        ("fps_rifle.glb", "SM_FPS_MK18.glb"),
        ("fps_shotgun.glb", "SM_FPS_M870.glb"),
        ("fps_lmg.glb", "SM_FPS_M249.glb"),
        ("fps_dmr.glb", "SM_FPS_M110.glb"),
    ]
    for src, dst in weapons:
        export_static_glb(os.path.join(SRC_PUBLIC, f"models/{src}"), f"Weapons/{dst}")

    # 5. Rigged & Animated Zombie GLBs (meter-scale identity rigs, Idle/Walk/Run only, verified)
    zombies = [
        ("zombie_walker.glb", "SK_Zombie_Walker.glb"),
        ("zombie_runner.glb", "SK_Zombie_Runner.glb"),
        ("zombie_brute.glb", "SK_Zombie_Brute.glb"),
        ("zombie_spitter.glb", "SK_Zombie_Spitter.glb"),
    ]
    for src, dst in zombies:
        export_zombie_glb(os.path.join(SRC_PUBLIC, f"models/{src}"), f"Zombies/{dst}")

    # 6. Textures & HDRI Skies
    textures = [
        "industrial_sunset_02_puresky_2k.hdr",
        "approaching_storm_2k.hdr",
        "asphalt.jpg",
        "concrete.jpg",
        "brick.jpg",
        "gunmetal.jpg",
        "rust_metal.jpg",
        "sector07_lightmap.jpg",
        "sector07_ao.jpg",
    ]
    for tex in textures:
        copy_file(f"textures/{tex}", f"Textures/{tex}")

    print("[EXPORT] DONE - all UE5 RawAssets cleanly exported!")


if __name__ == "__main__":
    main()
