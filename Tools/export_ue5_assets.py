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
  4. Strips stray Icosphere bone-shape helper meshes from zombie GLBs and gives each zombie
     a unique armature/mesh prefix while preserving all vertex groups, skins, and Idle/Walk/Run clips.

Run headless:
    blender -b -P Tools/export_ue5_assets.py
"""
import os
import shutil
import sys
import bpy

SRC_PUBLIC = "/home/antigravity/deadfall-webgpu/public"
DST_ROOT = "/home/antigravity/deadfall-ue5/RawAssets"
TEX_DIR = os.path.join(SRC_PUBLIC, "textures")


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


def export_selected(objs, filepath, is_skeletal=False):
    os.makedirs(os.path.dirname(filepath), exist_ok=True)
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
        kwargs["export_skins"] = True
        kwargs["export_animations"] = True
    bpy.ops.export_scene.gltf(**kwargs)
    size_kb = os.path.getsize(filepath) / 1024.0
    print(f"[EXPORT] Exported {os.path.relpath(filepath, DST_ROOT)} ({size_kb:.1f} KB, {len(objs)} obj)")


def export_static_glb(src_glb, dst_rel, wire_shell=False):
    asset_name = os.path.splitext(os.path.basename(dst_rel))[0]
    objs = import_glb(src_glb)
    joined = join_meshes_to_single(objs, asset_name)
    if wire_shell:
        wire_sector07_shell_materials(joined)
    export_selected([joined], os.path.join(DST_ROOT, dst_rel))


def split_defense(src_glb, base_rel, moving_rel, moving_name, expected_z_m=None):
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
    export_selected([moving_joined], os.path.join(DST_ROOT, moving_rel))


def export_zombie_glb(src_glb, dst_rel):
    """Strip stray Icosphere bone shapes and prefix armature/mesh names so skeletons never collide."""
    asset_name = os.path.splitext(os.path.basename(dst_rel))[0]
    objs = import_glb(src_glb)

    armatures = [o for o in objs if o.type == "ARMATURE"]
    if not armatures:
        raise RuntimeError(f"No armature found in {src_glb}")
    arm = armatures[0]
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
        suffix = "" if idx == 0 else f"_Part{idx}"
        m.name = f"{asset_name}{suffix}"
        m.data.name = f"{asset_name}{suffix}"

    export_selected([arm] + keep_meshes, os.path.join(DST_ROOT, dst_rel), is_skeletal=True)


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
    )
    split_defense(
        os.path.join(SRC_PUBLIC, "models/defenses/turret_flamer.glb"),
        "Defenses/SM_Flamer_Base.glb",
        "Defenses/SM_Flamer_Head.glb",
        "Head",
        expected_z_m=1.08,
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

    # 5. Rigged & Animated Zombie GLBs (clean skeletons + unique names + no stray Icosphere)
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
