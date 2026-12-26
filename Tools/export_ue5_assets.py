"""
DEADFALL — Quarantine Sector 07 (Unreal Engine 5 Asset Exporter)
Prepares /home/antigravity/deadfall-ue5/RawAssets/ from /home/antigravity/deadfall-webgpu/public/.

- Copies World, Weapons, Zombies, Textures, and static Defenses directly.
- Splits moving defense GLBs in Blender 4.0.2 so rotating parts have exact (0, 0, 0) local pivots:
    * SM_PowerCore_Base.glb  + SM_PowerCore_Rotor.glb  (CoreRotor recentered to origin; attach at Z=+165cm)
    * SM_Sentry_Base.glb     + SM_Sentry_Head.glb      (Head pivot shifted to origin; attach at Z=+118cm)
    * SM_Flamer_Base.glb     + SM_Flamer_Head.glb      (Head pivot shifted to origin; attach at Z=+108cm)

Run headless:
    blender -b -P Tools/export_ue5_assets.py
"""
import os
import shutil
import sys
import bpy
from mathutils import Vector

SRC_PUBLIC = "/home/antigravity/deadfall-webgpu/public"
DST_ROOT = "/home/antigravity/deadfall-ue5/RawAssets"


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


def export_selected(objs, filepath):
    os.makedirs(os.path.dirname(filepath), exist_ok=True)
    bpy.ops.object.select_all(action="DESELECT")
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.export_scene.gltf(
        filepath=filepath,
        export_format="GLB",
        export_yup=True,
        export_apply=False,
        use_selection=True,
        export_materials="EXPORT",
        export_texcoords=True,
        export_normals=True,
    )
    size_kb = os.path.getsize(filepath) / 1024.0
    print(f"[EXPORT] Exported {os.path.relpath(filepath, DST_ROOT)} ({size_kb:.1f} KB, {len(objs)} obj)")


def split_defense(src_glb, base_out, moving_out, moving_name, expected_z_m=None):
    objs = import_glb(src_glb)
    moving_roots = [o for o in objs if o.name == moving_name or o.name.startswith(moving_name + ".")]
    if not moving_roots:
        raise RuntimeError(f"Could not find node '{moving_name}' in {src_glb}. Found: {[o.name for o in objs]}")

    moving_set = set(collect_hierarchy(moving_roots))
    base_objs = [o for o in objs if o not in moving_set]

    # Measure moving root world pivot before moving
    pivot = moving_roots[0].matrix_world.translation.copy()
    print(f"[EXPORT] {os.path.basename(src_glb)}: '{moving_name}' pivot in Blender = ({pivot.x:.3f}, {pivot.y:.3f}, {pivot.z:.3f}) m (expected Z={expected_z_m})")

    # Export Base (static)
    if base_objs:
        export_selected(base_objs, base_out)
    else:
        raise RuntimeError(f"No base objects left after separating '{moving_name}' in {src_glb}")

    # Recenter moving root(s) so local pivot sits exactly at world (0, 0, 0)
    # Keep mesh local geometry and hierarchy intact!
    offset = pivot.copy()
    for r in moving_roots:
        if r.parent is not None:
            r.parent = None
        r.matrix_world.translation = r.matrix_world.translation - offset

    bpy.context.view_layer.update()
    export_selected(list(moving_set), moving_out)


def main():
    print("[EXPORT] Starting DEADFALL UE5 asset preparation...")

    # 1. World & Hero Props
    copy_file("models/sector07_shell.glb", "World/sector07_shell.glb")
    for name in [
        "hero_police_cruiser.glb",
        "hero_mrap_convoy.glb",
        "hero_burnt_sedan.glb",
        "hero_armory_station.glb",
        "hero_traffic_gantry.glb",
    ]:
        copy_file(f"models/hero_props/{name}", f"World/{name}")

    # 2. Static Defenses
    copy_file("models/defenses/turret_tesla.glb", "Defenses/SM_Tesla_Full.glb")
    copy_file("models/defenses/defense_barricade.glb", "Defenses/SM_Barricade_Full.glb")

    # 3. Split Moving Defenses in Blender 4.0.2
    split_defense(
        os.path.join(SRC_PUBLIC, "models/defenses/hero_power_core.glb"),
        os.path.join(DST_ROOT, "Defenses/SM_PowerCore_Base.glb"),
        os.path.join(DST_ROOT, "Defenses/SM_PowerCore_Rotor.glb"),
        "CoreRotor",
        expected_z_m=1.65,
    )
    split_defense(
        os.path.join(SRC_PUBLIC, "models/defenses/turret_sentry.glb"),
        os.path.join(DST_ROOT, "Defenses/SM_Sentry_Base.glb"),
        os.path.join(DST_ROOT, "Defenses/SM_Sentry_Head.glb"),
        "Head",
        expected_z_m=1.18,
    )
    split_defense(
        os.path.join(SRC_PUBLIC, "models/defenses/turret_flamer.glb"),
        os.path.join(DST_ROOT, "Defenses/SM_Flamer_Base.glb"),
        os.path.join(DST_ROOT, "Defenses/SM_Flamer_Head.glb"),
        "Head",
        expected_z_m=1.08,
    )

    # 4. FPS Weapons (self-contained with gloved hands & BDU sleeves)
    weapons = [
        ("fps_pistol.glb", "SM_FPS_M9.glb"),
        ("fps_mp7.glb", "SM_FPS_MP7.glb"),
        ("fps_rifle.glb", "SM_FPS_MK18.glb"),
        ("fps_shotgun.glb", "SM_FPS_M870.glb"),
        ("fps_lmg.glb", "SM_FPS_M249.glb"),
        ("fps_dmr.glb", "SM_FPS_M110.glb"),
    ]
    for src, dst in weapons:
        copy_file(f"models/{src}", f"Weapons/{dst}")

    # 5. Rigged & Animated Zombie GLBs (Mixamo skeletons + Idle/Walk/Run)
    zombies = [
        ("zombie_walker.glb", "SK_Zombie_Walker.glb"),
        ("zombie_runner.glb", "SK_Zombie_Runner.glb"),
        ("zombie_brute.glb", "SK_Zombie_Brute.glb"),
        ("zombie_spitter.glb", "SK_Zombie_Spitter.glb"),
    ]
    for src, dst in zombies:
        copy_file(f"models/{src}", f"Zombies/{dst}")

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

    print("[EXPORT] DONE — all UE5 RawAssets prepared!")


if __name__ == "__main__":
    main()
