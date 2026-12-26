"""DEADFALL one-shot project setup (UE 5.4 - 5.9, run inside the editor).

  1. Wipes stale colliding assets from earlier runs and imports RawAssets/ into /Game/Deadfall/
     using AssetImportTask + InterchangePipelineStackOverride (each zombie gets its own subfolder).
  2. Builds the hero Lumen PBR materials (M_WetAsphalt_Lumen, M_Hologram_*, M_Emissive_Glow, etc.).
  3. Builds and saves /Game/Deadfall/Maps/Sector07_Main with calibrated dusk storm Lumen lighting.

Idempotent: re-running cleanly replaces assets and rebuilds the map from scratch.
Run via: setup_and_launch.bat -ForceImport  OR  -ExecutePythonScript=Scripts/setup_deadfall.py
"""

import os

import unreal

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RAW_ROOT = os.path.join(PROJECT_ROOT, "RawAssets")
GAME_ROOT = "/Game/Deadfall"
MAT_DIR = GAME_ROOT + "/Materials"
TEX_DIR = GAME_ROOT + "/Textures"
WORLD_DIR = GAME_ROOT + "/World"
DEF_DIR = GAME_ROOT + "/Defenses"
WEAP_DIR = GAME_ROOT + "/Weapons"
ZOMBIE_DIR = GAME_ROOT + "/Zombies"
MAP_PATH = GAME_ROOT + "/Maps/Sector07_Main"

EAL = unreal.EditorAssetLibrary
MEL = unreal.MaterialEditingLibrary


# --------------------------------------------------------------------------
# 1. Cross-version safety helpers
# --------------------------------------------------------------------------

def log_info(msg):
    unreal.log("[DEADFALL] {}".format(msg))


def log_warn(msg):
    unreal.log_warning("[DEADFALL] {}".format(msg))


def try_set_prop(obj, name, value):
    """Set an editor property; returns False (never raises) if it does not exist."""
    try:
        obj.set_editor_property(name, value)
        return True
    except Exception:
        return False


def try_get_prop(obj, name):
    try:
        return obj.get_editor_property(name)
    except Exception:
        return None


def enum_value(enum_name, value_name):
    """Look up unreal.<enum_name>.<value_name>, or None if this version lacks it."""
    return getattr(getattr(unreal, enum_name, None), value_name, None)


def _subsystem(class_name):
    try:
        return unreal.get_editor_subsystem(getattr(unreal, class_name))
    except Exception:
        return None


def get_actor_subsystem():
    return _subsystem("EditorActorSubsystem")


def get_level_subsystem():
    return _subsystem("LevelEditorSubsystem")


def get_editor_world():
    sub = _subsystem("UnrealEditorSubsystem")
    if sub:
        return sub.get_editor_world()
    return unreal.EditorLevelLibrary.get_editor_world()


def ensure_dir(pkg_path):
    try:
        if not EAL.does_directory_exist(pkg_path):
            EAL.make_directory(pkg_path)
    except Exception as exc:
        log_warn("make_directory {} failed: {}".format(pkg_path, exc))


def load_asset(path):
    """Load an asset, or None if it does not exist."""
    try:
        return EAL.load_asset(path) if EAL.does_asset_exist(path) else None
    except Exception:
        return None


def color(r, g, b, a=1.0):
    return unreal.LinearColor(r, g, b, a)


def clean_stale_folder(pkg_path):
    """Delete an existing content folder so stale colliding node-named assets cannot linger."""
    try:
        if EAL.does_directory_exist(pkg_path):
            EAL.delete_directory(pkg_path)
            log_info("Cleaned stale folder {}".format(pkg_path))
    except Exception as exc:
        log_warn("Could not delete stale folder {}: {}".format(pkg_path, exc))


# --------------------------------------------------------------------------
# 2. Batch import RawAssets/ -> /Game/Deadfall/
# --------------------------------------------------------------------------

# (RawAssets subfolder, destination content folder, file names, skeletal?)
STATIC_IMPORTS = [
    ("World", WORLD_DIR, [
        "sector07_shell.glb", "hero_police_cruiser.glb", "hero_mrap_convoy.glb",
        "hero_burnt_sedan.glb", "hero_armory_station.glb", "hero_traffic_gantry.glb",
    ]),
    ("Defenses", DEF_DIR, [
        "SM_Barricade_Full.glb", "SM_Flamer_Base.glb", "SM_Flamer_Head.glb",
        "SM_PowerCore_Base.glb", "SM_PowerCore_Rotor.glb", "SM_Sentry_Base.glb",
        "SM_Sentry_Head.glb", "SM_Tesla_Full.glb",
    ]),
    ("Weapons", WEAP_DIR, [
        "SM_FPS_M9.glb", "SM_FPS_MP7.glb", "SM_FPS_MK18.glb",
        "SM_FPS_M870.glb", "SM_FPS_M249.glb", "SM_FPS_M110.glb",
    ]),
]

# Each zombie gets its own isolated subfolder so skeletons & Walk/Run/Idle clips never collide.
ZOMBIE_IMPORTS = [
    ("SK_Zombie_Walker.glb",  ZOMBIE_DIR + "/Walker"),
    ("SK_Zombie_Runner.glb",  ZOMBIE_DIR + "/Runner"),
    ("SK_Zombie_Spitter.glb", ZOMBIE_DIR + "/Spitter"),
    ("SK_Zombie_Brute.glb",   ZOMBIE_DIR + "/Brute"),
]

# file name -> sRGB flag (color maps True; data maps and HDRIs False)
TEXTURE_IMPORTS = {
    "asphalt.jpg": True, "brick.jpg": True, "concrete.jpg": True,
    "gunmetal.jpg": True, "rust_metal.jpg": True,
    "sector07_ao.jpg": False, "sector07_lightmap.jpg": False,
    "approaching_storm_2k.hdr": False, "industrial_sunset_02_puresky_2k.hdr": False,
}


def _make_interchange_override(skeletal=False):
    """Build an InterchangePipelineStackOverride (UE 5.4-5.9) for clean glTF import."""
    pipeline_cls = getattr(unreal, "InterchangeGenericAssetsPipeline", None)
    override_cls = getattr(unreal, "InterchangePipelineStackOverride", None)
    if pipeline_cls is None:
        return None, None

    pipeline = pipeline_cls()
    mesh_p = try_get_prop(pipeline, "mesh_pipeline")
    anim_p = try_get_prop(pipeline, "animation_pipeline")
    mat_p = try_get_prop(pipeline, "material_pipeline")

    if mesh_p:
        if skeletal:
            try_set_prop(mesh_p, "import_skeletal_meshes", True)
            try_set_prop(mesh_p, "import_static_meshes", False)
            try_set_prop(mesh_p, "combine_skeletal_meshes", True)
        else:
            try_set_prop(mesh_p, "combine_static_meshes", True)
            try_set_prop(mesh_p, "import_static_meshes", True)
            try_set_prop(mesh_p, "build_nanite", False)
            try_set_prop(mesh_p, "generate_lightmap_u_vs", False)
    if anim_p:
        try_set_prop(anim_p, "import_animations", bool(skeletal))
    if mat_p:
        try_set_prop(mat_p, "import_materials", True)
        try_set_prop(mat_p, "import_textures", True)

    if override_cls is not None:
        try:
            stack = override_cls()
            stack.add_pipeline(pipeline)
            return stack, pipeline
        except Exception:
            pass
    return None, pipeline


def _import_task(src, dest, skeletal=False, use_override=True):
    """Import one file via AssetImportTask (preferred UE 5.4-5.9 path for automated Python)."""
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", src)
    task.set_editor_property("destination_path", dest)
    task.set_editor_property("destination_name", os.path.splitext(os.path.basename(src))[0])
    task.set_editor_property("automated", True)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("replace_existing_settings", True)
    task.set_editor_property("save", True)

    if use_override and src.lower().endswith(".glb"):
        stack, _ = _make_interchange_override(skeletal=skeletal)
        if stack is not None:
            try_set_prop(task, "options", stack)

    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    paths = try_get_prop(task, "imported_object_paths") or []
    return list(paths)


def import_file(src, dest, skeletal=False):
    """Import one file: AssetImportTask+InterchangeStackOverride, then plain AssetImportTask."""
    if not os.path.isfile(src):
        log_warn("Missing source file, skipped: {}".format(src))
        return False

    ensure_dir(dest)
    name = os.path.basename(src)

    for use_override in (True, False):
        try:
            paths = _import_task(src, dest, skeletal=skeletal, use_override=use_override)
            if paths:
                mode = "Interchange" if use_override else "Default"
                log_info("Imported ({}) {} -> {} ({} assets)".format(mode, name, dest, len(paths)))
                return True
        except Exception as exc:
            tag = "Interchange" if use_override else "Default"
            log_warn("{} import failed for {}: {}".format(tag, name, exc))

    # Last resort: scripted InterchangeManager directly
    try:
        mgr = unreal.InterchangeManager.get_interchange_manager_scripted()
        source = unreal.InterchangeManager.create_source_data(src)
        params = unreal.ImportAssetParameters()
        try_set_prop(params, "is_automated", True)
        try_set_prop(params, "replace_existing", True)
        if mgr.import_asset(dest, source, params):
            log_info("Imported (InterchangeManager) {} -> {}".format(name, dest))
            return True
    except Exception as exc:
        log_warn("InterchangeManager failed for {}: {}".format(name, exc))

    log_warn("Import FAILED: {}".format(src))
    return False


def _ensure_expected_asset_name(dest_folder, expected_stem, asset_cls):
    """If the importer created a single mesh under a node name instead of expected_stem, rename it."""
    exact = "{}/{}".format(dest_folder, expected_stem)
    if EAL.does_asset_exist(exact):
        return load_asset(exact)

    try:
        assets = EAL.list_assets(dest_folder, recursive=True, include_folder=False)
    except Exception:
        return None

    candidates = []
    for path in sorted(assets):
        obj = EAL.load_asset(path)
        if isinstance(obj, asset_cls):
            candidates.append((path, obj))

    if len(candidates) == 1:
        old_path, obj = candidates[0]
        try:
            if EAL.rename_asset(old_path, exact):
                log_info("Renamed {} -> {}".format(old_path, exact))
                return load_asset(exact)
        except Exception as exc:
            log_warn("Could not rename {} -> {}: {}".format(old_path, exact, exc))
        return obj
    return None


def import_all():
    # Clean old colliding assets before re-importing
    for folder in (WORLD_DIR, DEF_DIR, WEAP_DIR, ZOMBIE_DIR):
        clean_stale_folder(folder)

    for sub, dest, files in STATIC_IMPORTS:
        ensure_dir(dest)
        for name in files:
            import_file(os.path.join(RAW_ROOT, sub, name), dest, skeletal=False)

    ensure_dir(ZOMBIE_DIR)
    for name, dest in ZOMBIE_IMPORTS:
        clean_stale_folder(dest)
        ensure_dir(dest)
        if import_file(os.path.join(RAW_ROOT, "Zombies", name), dest, skeletal=True):
            stem = os.path.splitext(name)[0]
            _ensure_expected_asset_name(dest, stem, unreal.SkeletalMesh)

    ensure_dir(TEX_DIR)
    for name, srgb in TEXTURE_IMPORTS.items():
        if not import_file(os.path.join(RAW_ROOT, "Textures", name), TEX_DIR, skeletal=False):
            continue
        path = "{}/{}".format(TEX_DIR, os.path.splitext(name)[0])
        tex = load_asset(path)
        if tex:
            try_set_prop(tex, "srgb", srgb)
            EAL.save_asset(path)

    log_import_summary()


def log_import_summary():
    for label, folder in (("World", WORLD_DIR), ("Defenses", DEF_DIR), ("Weapons", WEAP_DIR),
                          ("Zombies", ZOMBIE_DIR), ("Textures", TEX_DIR)):
        sm = sk = an = tx = 0
        try:
            for ap in EAL.list_assets(folder, recursive=True, include_folder=False):
                obj = EAL.load_asset(ap)
                if isinstance(obj, unreal.StaticMesh):
                    sm += 1
                elif isinstance(obj, unreal.SkeletalMesh):
                    sk += 1
                elif isinstance(obj, unreal.AnimSequence):
                    an += 1
                elif isinstance(obj, unreal.Texture):
                    tx += 1
        except Exception:
            pass
        log_info("[IMPORT SUMMARY] {:8s}: Static={} Skeletal={} Anim={} Texture={}".format(label, sm, sk, an, tx))

    # Log exact UE5 imported bounds for key orientation/scale reference assets.
    for path in (
        WEAP_DIR + "/SM_FPS_MK18",
        WEAP_DIR + "/SM_FPS_M9",
        DEF_DIR + "/SM_Sentry_Head",
        DEF_DIR + "/SM_Flamer_Head",
        ZOMBIE_DIR + "/Walker/SK_Zombie_Walker",
        ZOMBIE_DIR + "/Runner/SK_Zombie_Runner",
        ZOMBIE_DIR + "/Spitter/SK_Zombie_Spitter",
        ZOMBIE_DIR + "/Brute/SK_Zombie_Brute",
    ):
        asset = load_asset(path)
        if not asset:
            continue
        try:
            if isinstance(asset, unreal.StaticMesh):
                bb = asset.get_bounding_box()
                log_info("[BOUNDS] {} Min=({:.1f},{:.1f},{:.1f}) Max=({:.1f},{:.1f},{:.1f})".format(
                    asset.get_name(), bb.min.x, bb.min.y, bb.min.z, bb.max.x, bb.max.y, bb.max.z))
            elif isinstance(asset, unreal.SkeletalMesh):
                b = asset.get_bounds()
                log_info("[BOUNDS] {} Origin=({:.1f},{:.1f},{:.1f}) Extent=({:.1f},{:.1f},{:.1f})".format(
                    asset.get_name(), b.origin.x, b.origin.y, b.origin.z,
                    b.box_extent.x, b.box_extent.y, b.box_extent.z))
        except Exception as exc:
            log_warn("[BOUNDS] {} failed: {}".format(path, exc))


def find_static_meshes(folder_path, base_name):
    """Resolve the StaticMesh(es) an imported glTF produced."""
    exact = "{}/{}".format(folder_path, base_name)
    mesh = load_asset(exact)
    if isinstance(mesh, unreal.StaticMesh):
        return [mesh]

    def meshes_in(directory, recursive, prefix=""):
        found = []
        for asset_path in sorted(EAL.list_assets(directory, recursive=recursive, include_folder=False)):
            asset_name = asset_path.split("/")[-1].split(".")[0]
            if prefix and prefix.lower() not in asset_name.lower():
                continue
            asset = EAL.load_asset(asset_path)
            if isinstance(asset, unreal.StaticMesh):
                found.append(asset)
        return found

    try:
        if EAL.does_directory_exist(exact + "/"):
            found = meshes_in(exact + "/", True)
            if found:
                return found
        return meshes_in(folder_path, True, base_name)
    except Exception as exc:
        log_warn("find_static_meshes({}, {}) failed: {}".format(folder_path, base_name, exc))
        return []


# --------------------------------------------------------------------------
# 3. Hero Lumen PBR materials
# --------------------------------------------------------------------------

def create_or_load_material(name):
    """Return an empty unreal.Material called `name` (existing graph is wiped)."""
    path = "{}/{}".format(MAT_DIR, name)
    existing = load_asset(path)
    if isinstance(existing, unreal.Material):
        MEL.delete_all_material_expressions(existing)
        return existing
    if existing is not None:
        EAL.delete_asset(path)
    return unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, MAT_DIR, unreal.Material, unreal.MaterialFactoryNew())


def finish_material(mat):
    MEL.recompile_material(mat)
    EAL.save_asset(mat.get_path_name().split(".")[0])
    log_info("Material ready: {}".format(mat.get_name()))


def expr(mat, kind, **props):
    """Create a MaterialExpression<kind> node and set its properties."""
    node = MEL.create_material_expression(mat, getattr(unreal, "MaterialExpression" + kind), 0, 0)
    for key, value in props.items():
        if not try_set_prop(node, key, value):
            log_warn("{}.{} not settable on this engine version".format(kind, key))
    return node


def connect(src, dst, pin):
    """Wire src into dst.pin; src is a node or a (node, output_name) tuple."""
    node, out = src if isinstance(src, tuple) else (src, "")
    MEL.connect_material_expressions(node, out, dst, pin)


def to_property(src, prop_name):
    node, out = src if isinstance(src, tuple) else (src, "")
    MEL.connect_material_property(node, out, getattr(unreal.MaterialProperty, prop_name))


def binop(mat, kind, a, b):
    """Add/Subtract/Multiply node; each operand is a node, (node, out) or a float."""
    node = expr(mat, kind)
    for pin, src in (("A", a), ("B", b)):
        if isinstance(src, (int, float)):
            try_set_prop(node, "const_" + pin.lower(), float(src))
        else:
            connect(src, node, pin)
    return node


def scalar_param(mat, name, value):
    return expr(mat, "ScalarParameter", parameter_name=name, default_value=value)


def vector_param(mat, name, value):
    return expr(mat, "VectorParameter", parameter_name=name, default_value=value)


def constant(mat, value):
    return expr(mat, "Constant", r=value)


def texture_rgb(mat, tex_name, tile=1.0, tile_param=None, fallback=(0.2, 0.2, 0.2)):
    """Tiled RGB sample of /Game/Deadfall/Textures/<tex_name> (flat color if missing)."""
    tex = load_asset("{}/{}".format(TEX_DIR, tex_name))
    if not isinstance(tex, unreal.Texture):
        log_warn("Texture '{}' missing; {} uses a flat color".format(tex_name, mat.get_name()))
        return expr(mat, "Constant3Vector", constant=color(*fallback))
    sample = expr(mat, "TextureSample", texture=tex)
    if tile_param:
        uv = binop(mat, "Multiply", expr(mat, "TextureCoordinate"), scalar_param(mat, tile_param, tile))
    else:
        uv = expr(mat, "TextureCoordinate", u_tiling=tile, v_tiling=tile)
    connect(uv, sample, "UVs")
    return (sample, "RGB")


def build_wet_asphalt():
    mat = create_or_load_material("M_WetAsphalt_Lumen")
    asphalt = texture_rgb(mat, "asphalt", 20.0, "TileScale", fallback=(0.06, 0.06, 0.065))

    # World-space puddle mask: clamp((noise - (1 - PuddleCoverage)) * 4)
    try:
        noise = expr(mat, "Noise", scale=0.0022, levels=3, output_min=0.0, output_max=1.0)
        connect(expr(mat, "WorldPosition"), noise, "Position")
        threshold = expr(mat, "OneMinus")
        connect(scalar_param(mat, "PuddleCoverage", 0.42), threshold, "")
        mask = expr(mat, "Clamp", min_default=0.0, max_default=1.0)
        connect(binop(mat, "Multiply", binop(mat, "Subtract", noise, threshold), 4.0), mask, "")

        base = expr(mat, "LinearInterpolate")
        connect(asphalt, base, "A")
        connect(binop(mat, "Multiply", asphalt, 0.45), base, "B")
        connect(mask, base, "Alpha")
        to_property(base, "MP_BASE_COLOR")

        rough = expr(mat, "LinearInterpolate", const_a=0.62, const_b=0.08)
        try:
            shimmer_pos = binop(
                mat, "Add",
                expr(mat, "WorldPosition"),
                binop(mat, "Multiply", expr(mat, "Time"), 140.0),
            )
            ripple = expr(mat, "Noise", scale=0.045, levels=2, output_min=0.06, output_max=0.14)
            connect(shimmer_pos, ripple, "Position")
            connect(ripple, rough, "B")
        except Exception:
            pass
        connect(mask, rough, "Alpha")
        to_property(rough, "MP_ROUGHNESS")
    except Exception as exc:
        log_warn("Wet asphalt noise graph fallback: {}".format(exc))
        MEL.delete_all_material_expressions(mat)
        to_property(texture_rgb(mat, "asphalt", 20.0, fallback=(0.06, 0.06, 0.065)), "MP_BASE_COLOR")
        to_property(constant(mat, 0.28), "MP_ROUGHNESS")

    to_property(constant(mat, 0.55), "MP_SPECULAR")
    finish_material(mat)
    return mat


def build_hologram(name, rgba):
    """Unlit translucent hologram: fresnel rim + drifting horizontal scanlines."""
    mat = create_or_load_material(name)
    try_set_prop(mat, "blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    try_set_prop(mat, "shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    try_set_prop(mat, "two_sided", True)

    tint = vector_param(mat, "Color", color(*rgba))
    opacity = scalar_param(mat, "Opacity", 0.45)
    boost = scalar_param(mat, "EmissiveBoost", 2.5)
    fresnel = expr(mat, "Fresnel", exponent=2.2, base_reflect_fraction=0.25)

    world_z = expr(mat, "ComponentMask", r=False, g=False, b=True, a=False)
    connect(expr(mat, "WorldPosition"), world_z, "")
    phase = binop(mat, "Add", binop(mat, "Multiply", world_z, 0.08),
                  binop(mat, "Multiply", expr(mat, "Time"), 2.0))
    sine = expr(mat, "Sine", period=6.283185)
    connect(phase, sine, "")
    scanline = binop(mat, "Add", binop(mat, "Multiply", sine, 0.11), 0.89)

    rim = binop(mat, "Add", binop(mat, "Multiply", fresnel, 0.6), 0.4)
    glow = binop(mat, "Multiply", binop(mat, "Multiply", tint, boost), scanline)
    to_property(binop(mat, "Multiply", glow, rim), "MP_EMISSIVE_COLOR")

    alpha_rim = binop(mat, "Add", binop(mat, "Multiply", fresnel, 0.65), 0.35)
    to_property(binop(mat, "Multiply", opacity, alpha_rim), "MP_OPACITY")
    finish_material(mat)
    return mat


def build_hologram_instance(name, parent, rgba):
    """MaterialInstanceConstant of the cyan hologram; standalone material on failure."""
    path = "{}/{}".format(MAT_DIR, name)
    try:
        mic = load_asset(path)
        if mic is not None and not isinstance(mic, unreal.MaterialInstanceConstant):
            EAL.delete_asset(path)
            mic = None
        if mic is None:
            mic = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                name, MAT_DIR, unreal.MaterialInstanceConstant,
                unreal.MaterialInstanceConstantFactoryNew())
        MEL.set_material_instance_parent(mic, parent)
        MEL.set_material_instance_vector_parameter_value(mic, "Color", color(*rgba))
        MEL.update_material_instance(mic)
        EAL.save_asset(path)
        log_info("Material instance ready: {}".format(name))
        return mic
    except Exception as exc:
        log_warn("MIC {} failed ({}); building standalone material".format(name, exc))
        return build_hologram(name, rgba)


def build_emissive_glow():
    mat = create_or_load_material("M_Emissive_Glow")
    try_set_prop(mat, "shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    tint = vector_param(mat, "Color", color(0.2, 0.85, 1.0))
    to_property(binop(mat, "Multiply", tint, scalar_param(mat, "Intensity", 4.0)), "MP_EMISSIVE_COLOR")
    finish_material(mat)
    return mat


def build_surface(name, tex_name, tile, roughness, metallic=None, tint=None, fallback=(0.3, 0.3, 0.3)):
    """Simple opaque PBR surface: tiled base color + optional tint + constant roughness/metallic."""
    mat = create_or_load_material(name)
    rgb = texture_rgb(mat, tex_name, tile, fallback=fallback)
    if tint is not None:
        rgb = binop(mat, "Multiply", rgb, expr(mat, "Constant3Vector", constant=color(*tint)))
    to_property(rgb, "MP_BASE_COLOR")
    to_property(constant(mat, roughness), "MP_ROUGHNESS")
    if metallic is not None:
        to_property(constant(mat, metallic), "MP_METALLIC")
    finish_material(mat)
    return mat


def build_solid_emissive(name, rgb, intensity):
    """Unlit solid emissive material for sodium lamps, searchlight lenses, etc."""
    mat = create_or_load_material(name)
    try_set_prop(mat, "shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    tint = expr(mat, "Constant3Vector", constant=color(*rgb))
    to_property(binop(mat, "Multiply", tint, intensity), "MP_EMISSIVE_COLOR")
    finish_material(mat)
    return mat


def build_flat_pbr(name, rgb, roughness, metallic=0.0):
    """Simple weathered flat opaque PBR material for road markings."""
    mat = create_or_load_material(name)
    to_property(expr(mat, "Constant3Vector", constant=color(*rgb)), "MP_BASE_COLOR")
    to_property(constant(mat, roughness), "MP_ROUGHNESS")
    if metallic > 0.0:
        to_property(constant(mat, metallic), "MP_METALLIC")
    finish_material(mat)
    return mat


def build_rain_streak():
    """Translucent unlit cool silver-blue rain streak material for ADeadfallStormDirector."""
    mat = create_or_load_material("M_Rain_Streak")
    try_set_prop(mat, "blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    try_set_prop(mat, "shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    try_set_prop(mat, "two_sided", True)
    tint = vector_param(mat, "Color", color(0.68, 0.80, 0.96, 1.0))
    boost = scalar_param(mat, "EmissiveBoost", 1.6)
    opacity = scalar_param(mat, "Opacity", 0.26)
    to_property(binop(mat, "Multiply", tint, boost), "MP_EMISSIVE_COLOR")
    to_property(opacity, "MP_OPACITY")
    finish_material(mat)
    return mat


def build_materials():
    ensure_dir(MAT_DIR)
    mats = {}
    builders = [
        ("asphalt", build_wet_asphalt),
        ("holo_cyan", lambda: build_hologram("M_Hologram_Cyan", (0.22, 0.85, 1.0, 1.0))),
        ("glow", build_emissive_glow),
        ("concrete", lambda: build_surface("M_Concrete_Wall", "concrete", 6.0, 0.86, tint=(0.82, 0.81, 0.79))),
        ("overpass", lambda: build_surface("M_Shell_Overpass", "concrete", 1.0, 0.84, tint=(0.64, 0.66, 0.70))),
        ("sidewalk", lambda: build_surface("M_Shell_Sidewalk", "concrete", 1.0, 0.80, tint=(0.74, 0.74, 0.72))),
        ("brick", lambda: build_surface("M_Shell_Brick", "brick", 1.0, 0.90, tint=(0.88, 0.82, 0.78))),
        ("recess", lambda: build_surface("M_Shell_Recess", "concrete", 1.0, 0.92, tint=(0.18, 0.20, 0.24))),
        ("powercore", lambda: build_surface("M_PowerCore_Fallback", "gunmetal", 1.0, 0.32,
                                            metallic=0.85, fallback=(0.12, 0.13, 0.14))),
        ("steel_pole", lambda: build_surface("M_Steel_Pole", "rust_metal", 2.0, 0.42,
                                             metallic=0.78, tint=(0.48, 0.50, 0.54),
                                             fallback=(0.24, 0.25, 0.27))),
        ("lamp_sodium", lambda: build_solid_emissive("M_Lamp_Sodium", (1.0, 0.65, 0.24), 12.0)),
        ("lamp_searchlight", lambda: build_solid_emissive("M_Lamp_Searchlight", (0.82, 0.92, 1.0), 16.0)),
        ("stripe_yellow", lambda: build_flat_pbr("M_Road_Stripe_Yellow", (0.85, 0.62, 0.08), 0.55)),
        ("stripe_white", lambda: build_flat_pbr("M_Road_Stripe_White", (0.76, 0.78, 0.80), 0.55)),
        ("rain", build_rain_streak),
    ]
    for key, builder in builders:
        try:
            mats[key] = builder()
        except Exception as exc:
            log_warn("Material '{}' failed: {}".format(key, exc))
    for name, rgba in (("M_Hologram_Green", (0.06, 0.92, 0.42, 1.0)),
                       ("M_Hologram_Red", (1.0, 0.10, 0.12, 1.0))):
        try:
            if mats.get("holo_cyan"):
                build_hologram_instance(name, mats["holo_cyan"], rgba)
            else:
                build_hologram(name, rgba)
        except Exception as exc:
            log_warn("Material '{}' failed: {}".format(name, exc))
    return mats


def apply_shell_material_overrides(mesh, mats):
    """Guarantee every slot on sector07_shell uses our crisp Lumen PBR / emissive materials."""
    if not mesh:
        return
    glow_parent = mats.get("glow")
    slot_map = {
        "mat_overpass": mats.get("overpass"),
        "mat_concrete": mats.get("concrete"),
        "mat_brick": mats.get("brick"),
        "mat_sidewalk": mats.get("sidewalk"),
        "mat_recess": mats.get("recess"),
    }
    neon_defs = {
        "mat_neon_amber": ("M_Neon_Amber", (1.0, 0.55, 0.12, 1.0), 4.5),
        "mat_neon_red":   ("M_Neon_Red",   (1.0, 0.08, 0.05, 1.0), 5.0),
        "mat_neon_cyan":  ("M_Neon_Cyan",  (0.08, 0.85, 0.95, 1.0), 4.5),
    }
    if glow_parent:
        for slot_name, (mic_name, rgba, intensity) in neon_defs.items():
            mic = build_hologram_instance(mic_name, glow_parent, rgba)
            try:
                MEL.set_material_instance_scalar_parameter_value(mic, "Intensity", intensity)
                MEL.update_material_instance(mic)
                EAL.save_asset("{}/{}".format(MAT_DIR, mic_name))
            except Exception:
                pass
            slot_map[slot_name] = mic

    static_mats = try_get_prop(mesh, "static_materials") or []
    for idx, sm in enumerate(static_mats):
        sname = str(try_get_prop(sm, "material_slot_name") or "").lower()
        for key, mat in slot_map.items():
            if mat and key in sname:
                try:
                    mesh.set_material(idx, mat)
                    log_info("Shell slot {} '{}' -> {}".format(idx, sname, mat.get_name()))
                except Exception:
                    pass
                break
    EAL.save_asset(mesh.get_path_name().split(".")[0])


# --------------------------------------------------------------------------
# 4. Level: /Game/Deadfall/Maps/Sector07_Main
# --------------------------------------------------------------------------

# Verbatim from DeadfallTypes.h::GetPadSpecs(): (PadIndex, PadLabel, location, yaw)
PAD_SPECS = [
    (0, "CORE WEST",       (-1200, -550, 0), -14.0),
    (1, "CORE EAST",       (-1200,  550, 0),  14.0),
    (2, "BOULEVARD CHOKE", ( -600,    0, 0),   0.0),
    (3, "WEST FLANK",      ( -150, -850, 0), -20.0),
    (4, "ARMORY COURT",    ( -150,  900, 0),  20.0),
    (5, "GANTRY WEST",     (  350, -440, 0),  -6.0),
    (6, "GANTRY EAST",     (  350,  440, 0),   6.0),
    (7, "VIADUCT FORWARD", ( 1600,    0, 0),   0.0),
]

# (mesh base name, label, location cm, yaw)
HERO_PROPS = [
    ("sector07_shell",      "Sector07_Shell",   (0, 0, 0),          90.0),
    ("hero_traffic_gantry", "Hero_Gantry",      (250, 0, 0),        90.0),
    ("hero_police_cruiser", "Hero_Cruiser",     (950, -850, 0),     15.0),
    ("hero_mrap_convoy",    "Hero_MRAP",        (1400, 1150, 0),   -22.0),
    ("hero_burnt_sedan",    "Hero_BurntSedan1", (-1250, -1400, 0),  38.0),
    ("hero_burnt_sedan",    "Hero_BurntSedan2", (-1600, 1550, 0), -142.0),
    ("hero_armory_station", "Hero_Armory",      (-250, 1450, 0),   -90.0),
]


def rotator(pitch=0.0, yaw=0.0, roll=0.0):
    return unreal.Rotator(roll=roll, pitch=pitch, yaw=yaw)


def look_at(src, dst):
    return unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*src), unreal.Vector(*dst))


def spawn(source, loc, rot=None, label=None):
    location = unreal.Vector(*loc)
    rot = rot or rotator()
    from_class = isinstance(source, unreal.Class) or isinstance(source, type)
    sub = get_actor_subsystem()
    if sub:
        actor = (sub.spawn_actor_from_class(source, location, rot) if from_class
                 else sub.spawn_actor_from_object(source, location, rot))
    else:
        lib = unreal.EditorLevelLibrary
        actor = (lib.spawn_actor_from_class(source, location, rot) if from_class
                 else lib.spawn_actor_from_object(source, location, rot))
    if actor and label:
        actor.set_actor_label(label)
    return actor


def load_game_class(path):
    try:
        return unreal.load_class(None, path)
    except Exception:
        return None


def open_fresh_level():
    ensure_dir(GAME_ROOT + "/Maps")
    level_sub = get_level_subsystem()
    if EAL.does_asset_exist(MAP_PATH) and level_sub and level_sub.load_level(MAP_PATH):
        actor_sub = get_actor_subsystem()
        actors = (actor_sub.get_all_level_actors() if actor_sub
                  else unreal.EditorLevelLibrary.get_all_level_actors())
        skip_types = tuple(t for t in (getattr(unreal, "WorldSettings", None),
                                       getattr(unreal, "Brush", None),
                                       getattr(unreal, "DefaultPhysicsVolume", None)) if t is not None)
        for actor in actors:
            if skip_types and isinstance(actor, skip_types):
                continue
            try:
                actor.destroy_actor()
            except Exception:
                pass
        log_info("Cleared existing level for rebuild")
        return
    try:
        if level_sub and level_sub.new_level(MAP_PATH):
            log_info("Created new level {}".format(MAP_PATH))
            return
    except Exception as exc:
        log_warn("new_level failed: {}".format(exc))
    unreal.EditorLoadingAndSavingUtils.new_blank_map(False)
    log_info("Using blank map fallback (saved to {} at the end)".format(MAP_PATH))


def spawn_box(label, loc, scale, material, rot=None, collision="BlockAll"):
    cube = EAL.load_asset("/Engine/BasicShapes/Cube")
    actor = spawn(cube, loc, rot=rot, label=label)
    if not actor:
        return None
    actor.set_actor_scale3d(unreal.Vector(*scale))
    comp = actor.static_mesh_component
    comp.set_collision_profile_name(collision)
    if collision == "NoCollision":
        try_set_prop(comp, "cast_shadow", False)
    if material:
        comp.set_material(0, material)
    return actor


def spawn_cyl(label, loc, scale, material, rot=None, collision="NoCollision"):
    cyl = EAL.load_asset("/Engine/BasicShapes/Cylinder")
    actor = spawn(cyl, loc, rot=rot, label=label)
    if not actor:
        return None
    actor.set_actor_scale3d(unreal.Vector(*scale))
    comp = actor.static_mesh_component
    comp.set_collision_profile_name(collision)
    if collision == "NoCollision":
        try_set_prop(comp, "cast_shadow", False)
    if material:
        comp.set_material(0, material)
    return actor


def build_boulevard_props(mats):
    steel = mats.get("steel_pole")
    sodium = mats.get("lamp_sodium")
    search_lens = mats.get("lamp_searchlight")
    yellow = mats.get("stripe_yellow")
    white = mats.get("stripe_white")
    concrete = mats.get("concrete")

    # 6 physical streetlamp poles + cantilever arms + glowing sodium vapor fixtures
    for x in (-1600, 0, 1600):
        for sign, side in ((-1, "W"), (1, "E")):
            pole_y = sign * 1500
            arm_y = sign * 1425
            lamp_y = sign * 1350
            spawn_cyl("LampPole_{}_{}".format(side, x), (x, pole_y, 350), (0.14, 0.14, 7.0),
                      steel, collision="BlockAll")
            spawn_box("LampArm_{}_{}".format(side, x), (x, arm_y, 695), (0.12, 1.8, 0.12),
                      steel, collision="NoCollision")
            spawn_box("LampHead_{}_{}".format(side, x), (x, lamp_y, 695), (0.34, 0.56, 0.14),
                      steel, collision="NoCollision")
            spawn_box("LampGlow_{}_{}".format(side, x), (x, lamp_y, 686), (0.28, 0.48, 0.05),
                      sodium, collision="NoCollision")

    # 2 gantry searchlight housings + bright lens disks
    for idx, (pos, target) in enumerate((((250, -520, 775), (-900, 0, 60)),
                                         ((250, 520, 775), (1200, 0, 60)))):
        aim = look_at(pos, target)
        fwd_rot = rotator(pitch=aim.pitch - 90.0, yaw=aim.yaw, roll=0.0)
        spawn_cyl("SearchHousing_{}".format(idx + 1), pos, (0.48, 0.48, 0.65),
                  steel, rot=fwd_rot, collision="NoCollision")
        dx = target[0] - pos[0]
        dy = target[1] - pos[1]
        dz = target[2] - pos[2]
        dlen = max((dx * dx + dy * dy + dz * dz) ** 0.5, 1.0)
        lens_pos = (pos[0] + dx / dlen * 34.0, pos[1] + dy / dlen * 34.0, pos[2] + dz / dlen * 34.0)
        spawn_cyl("SearchLens_{}".format(idx + 1), lens_pos,
                  (0.40, 0.40, 0.08), search_lens, rot=fwd_rot, collision="NoCollision")

    # Weathered road markings flush at Z=0.6 cm (NoCollision)
    spawn_box("RoadStripe_CenterW", (200, -14, 0.6), (56.0, 0.14, 0.012), yellow, collision="NoCollision")
    spawn_box("RoadStripe_CenterE", (200,  14, 0.6), (56.0, 0.14, 0.012), yellow, collision="NoCollision")
    for lane_y, lane_name in ((-640, "W"), (640, "E")):
        for seg_idx, seg_x in enumerate(range(-2400, 2900, 500)):
            spawn_box("RoadDash_{}_{}".format(lane_name, seg_idx),
                      (seg_x, lane_y, 0.6), (2.2, 0.14, 0.012), white, collision="NoCollision")

    # Concrete Jersey barriers along outer boulevard curbs (clear of pads, armory, sedans, flank lanes)
    for bx in (-2200, -700, 200, 2200):
        for sign, side in ((-1, "W"), (1, "E")):
            spawn_box("JerseyBarrier_{}_{}".format(side, bx),
                      (bx, sign * 1680, 47.5), (2.6, 0.50, 0.95), concrete, collision="BlockAll")


def build_geometry(mats):
    # 80 m x 80 m wet asphalt deck (top flush at Z=0)
    spawn_box("Deck_WetAsphalt", (0, 0, -10), (80.0, 80.0, 0.2), mats.get("asphalt"))

    # Perimeter containment walls (450 cm tall, 80 cm thick)
    concrete = mats.get("concrete")
    for sign, side in ((1, "Pos"), (-1, "Neg")):
        spawn_box("Wall_X" + side, (sign * 4000, 0, 225), (0.8, 80.8, 4.5), concrete)
        spawn_box("Wall_Y" + side, (0, sign * 4000, 225), (80.8, 0.8, 4.5), concrete)

    complex_flag = enum_value("CollisionTraceFlag", "CTF_USE_COMPLEX_AS_SIMPLE")
    for base_name, label, loc, yaw in HERO_PROPS:
        meshes = find_static_meshes(WORLD_DIR, base_name)
        if not meshes:
            log_warn("No static mesh found for '{}'; prop skipped".format(base_name))
            continue
        for index, mesh in enumerate(meshes):
            if base_name == "sector07_shell":
                apply_shell_material_overrides(mesh, mats)
            body = try_get_prop(mesh, "body_setup")
            if body and complex_flag is not None:
                try_set_prop(body, "collision_trace_flag", complex_flag)
            suffix = "" if len(meshes) == 1 else "_{:02d}".format(index)
            actor = spawn(mesh, loc, rotator(yaw=yaw), label + suffix)
            if actor:
                actor.static_mesh_component.set_collision_profile_name("BlockAll")
                log_info("Placed {} at {} yaw={}".format(label + suffix, loc, yaw))

    build_boulevard_props(mats)


def set_first(obj, names, values):
    for name in names:
        for value in values:
            if try_set_prop(obj, name, value):
                return True
    log_warn("Could not set {} on {}".format(names[-1], obj.get_name()))
    return False


def build_gameplay():
    core_cls = load_game_class("/Script/Deadfall.DeadfallPowerCore")
    if core_cls:
        spawn(core_cls, (-1400, 0, 0), label="PowerCore")
    else:
        log_warn("DeadfallPowerCore class not found (is the C++ module compiled?)")

    pad_cls = load_game_class("/Script/Deadfall.DeadfallBuildPad")
    if pad_cls:
        for index, pad_label, loc, yaw in PAD_SPECS:
            pad = spawn(pad_cls, loc, rotator(yaw=yaw),
                        label="BuildPad_{}_{}".format(index, pad_label.replace(" ", "")))
            if not pad:
                continue
            set_first(pad, ("pad_index", "PadIndex"), (index,))
            set_first(pad, ("pad_label", "PadLabel"),
                      (pad_label, unreal.Text(pad_label), unreal.Name(pad_label)))
            set_first(pad, ("mesh_yaw_offset", "MeshYawOffset"), (0.0,))
    else:
        log_warn("DeadfallBuildPad class not found (is the C++ module compiled?)")

    spawn(unreal.PlayerStart, (-2450, 0, 110), rotator(yaw=0.0), "PlayerStart")

    nav = spawn(unreal.NavMeshBoundsVolume, (200, 0, 200), label="NavMeshBounds")
    if nav:
        nav.set_actor_scale3d(unreal.Vector(42.0, 42.0, 6.0))

    vfx_cls = load_game_class("/Script/Deadfall.DeadfallVfxManager")
    if vfx_cls:
        spawn(vfx_cls, (0, 0, 0), label="DeadfallVfxManager")
    else:
        log_warn("DeadfallVfxManager class not found (GameMode will spawn it at BeginPlay)")

    storm_cls = load_game_class("/Script/Deadfall.DeadfallStormDirector")
    if storm_cls:
        spawn(storm_cls, (0, 0, 0), label="DeadfallStormDirector")
    else:
        log_warn("DeadfallStormDirector class not found (GameMode will spawn it at BeginPlay)")


def add_actor_tag(actor, tag_name):
    if not actor:
        return
    try:
        tags = list(actor.get_editor_property("tags") or [])
        t = unreal.Name(tag_name)
        if t not in tags:
            tags.append(t)
        actor.set_editor_property("tags", tags)
    except Exception:
        pass


def spawn_light(cls, label, loc, rot, rgb, intensity, units="CANDELAS", tag=None, **props):
    actor = spawn(cls, loc, rot, label)
    if not actor:
        return None
    if tag:
        add_actor_tag(actor, tag)
    comp = actor.root_component
    comp.set_mobility(unreal.ComponentMobility.MOVABLE)
    comp.set_light_color(color(*rgb))
    unit_enum = enum_value("LightUnits", units)
    if unit_enum is not None:
        try_set_prop(comp, "intensity_units", unit_enum)
    try_set_prop(comp, "intensity", intensity)
    for key, value in props.items():
        try_set_prop(comp, key, value)
    return actor


def build_post_process():
    ppv = spawn(unreal.PostProcessVolume, (0, 0, 0), label="PPV_Global")
    try_set_prop(ppv, "unbound", True)
    settings = ppv.get_editor_property("settings")
    values = {
        "dynamic_global_illumination_method": enum_value("DynamicGlobalIlluminationMethod", "LUMEN"),
        "reflection_method": enum_value("ReflectionMethod", "LUMEN"),
        "lumen_scene_lighting_quality": 1.5,
        "lumen_reflection_quality": 1.5,
        "bloom_intensity": 0.28,
        "vignette_intensity": 0.28,
        "auto_exposure_method": enum_value("AutoExposureMethod", "AEM_HISTOGRAM"),
        "auto_exposure_min_brightness": 0.0,
        "auto_exposure_max_brightness": 2.0,
        "auto_exposure_bias": 0.25,
        "color_saturation": unreal.Vector4(1.06, 1.06, 1.06, 1.0),
        "color_contrast": unreal.Vector4(1.05, 1.05, 1.05, 1.0),
    }
    for name, value in values.items():
        if value is None or not try_set_prop(settings, name, value):
            log_warn("PostProcess setting '{}' unavailable".format(name))
            continue
        try_set_prop(settings, "override_" + name, True)
    ppv.set_editor_property("settings", settings)


def build_lighting():
    # Low warm amber dusk sun (physically calibrated for UE5 Lumen + EV100 auto-exposure).
    spawn_light(unreal.DirectionalLight, "Sun_Dusk", (0, 0, 2000), rotator(pitch=-12.0, yaw=-35.0),
                (1.0, 0.72, 0.48), 3.8, units="LUX", tag="Sun_Dusk", atmosphere_sun_light=True,
                volumetric_scattering_intensity=1.2, cast_shadows=True)

    sky = spawn(unreal.SkyLight, (0, 0, 1500), label="SkyLight")
    add_actor_tag(sky, "SkyLight")
    sky_comp = sky.root_component
    sky_comp.set_mobility(unreal.ComponentMobility.MOVABLE)
    sky_comp.set_light_color(color(0.76, 0.85, 1.0))
    try_set_prop(sky_comp, "intensity", 1.15)
    try_set_prop(sky_comp, "lower_hemisphere_is_black", False)
    if not try_set_prop(sky_comp, "real_time_capture", True):
        hdri = load_asset(TEX_DIR + "/approaching_storm_2k")
        cubemap_source = enum_value("SkyLightSourceType", "SLS_SPECIFIED_CUBEMAP")
        if isinstance(hdri, unreal.TextureCube) and cubemap_source is not None:
            try_set_prop(sky_comp, "source_type", cubemap_source)
            try_set_prop(sky_comp, "cubemap", hdri)

    spawn(unreal.SkyAtmosphere, (0, 0, 0), label="SkyAtmosphere")
    try:
        spawn(unreal.VolumetricCloud, (0, 0, 0), label="VolumetricCloud")
    except Exception as exc:
        log_warn("VolumetricCloud unavailable: {}".format(exc))

    # Subtle dusk haze (NOT thick glowing fog).
    fog = spawn(unreal.ExponentialHeightFog, (0, 0, 150), label="HeightFog").root_component
    slate_blue = color(0.06, 0.09, 0.16)
    for name, value in (("fog_density", 0.004), ("fog_height_falloff", 0.35),
                        ("volumetric_fog", True),
                        ("volumetric_fog_scattering_distribution", 0.35),
                        ("volumetric_fog_distance", 9000.0)):
        try_set_prop(fog, name, value)
    if not try_set_prop(fog, "fog_inscattering_luminance", slate_blue):
        try_set_prop(fog, "fog_inscattering_color", slate_blue)

    build_post_process()

    # Six warm sodium-vapor streetlamps (realistic 1400 cd - no blinding blowout!).
    for x in (-1600, 0, 1600):
        for sign, side in ((-1, "W"), (1, "E")):
            pos = (x, sign * 1350, 680)
            spawn_light(unreal.SpotLight, "Streetlamp_{}_{}".format(side, x), pos,
                        look_at(pos, (x, sign * 800, 0)), (1.0, 0.64, 0.28), 1400.0,
                        units="CANDELAS", attenuation_radius=1800.0,
                        outer_cone_angle=62.0, inner_cone_angle=38.0,
                        source_radius=18.0, soft_source_radius=35.0,
                        volumetric_scattering_intensity=1.0)

    # Two cool quarantine searchlights on the gantry (calibrated 4200 cd).
    for index, (pos, target) in enumerate((((250, -520, 760), (-900, 0, 60)),
                                           ((250, 520, 760), (1200, 0, 60)))):
        spawn_light(unreal.SpotLight, "Searchlight_{}".format(index + 1), pos, look_at(pos, target),
                    (0.76, 0.88, 1.0), 4200.0, units="CANDELAS", tag="Searchlight",
                    volumetric_scattering_intensity=1.5, attenuation_radius=3400.0,
                    outer_cone_angle=26.0, inner_cone_angle=14.0,
                    source_radius=16.0, soft_source_radius=32.0)

    # Practical hero accent lights (balanced candelas for clean wet-asphalt reflections).
    practicals = [
        ("Cruiser_Red",    (950, -850, 210),    (1.0, 0.06, 0.05), 280.0, 650.0, "Cruiser_Red"),
        ("Cruiser_Blue",   (950, -790, 210),    (0.08, 0.25, 1.0), 280.0, 650.0, "Cruiser_Blue"),
        ("SedanFire_1",    (-1250, -1400, 130), (1.0, 0.42, 0.08), 580.0, 750.0, "SedanFire"),
        ("SedanFire_2",    (-1600, 1550, 130),  (1.0, 0.42, 0.08), 580.0, 750.0, "SedanFire"),
        ("Armory_Emerald", (-250, 1340, 220),   (0.12, 1.0, 0.45), 380.0, 700.0, None),
    ]
    for label, pos, rgb, intensity, radius, tag in practicals:
        spawn_light(unreal.PointLight, label, pos, None, rgb, intensity,
                    units="CANDELAS", tag=tag, attenuation_radius=radius,
                    source_radius=16.0, soft_source_radius=32.0)


def build_level(mats):
    open_fresh_level()
    world = get_editor_world()

    game_mode = load_game_class("/Script/Deadfall.DeadfallGameMode")
    settings = world.get_world_settings() if world else None
    if not (game_mode and settings and try_set_prop(settings, "default_game_mode", game_mode)):
        log_warn("Could not set DeadfallGameMode on WorldSettings")

    for step in (lambda: build_geometry(mats), build_gameplay, build_lighting):
        try:
            step()
        except Exception as exc:
            log_warn("Level build step failed: {}".format(exc))

    if not unreal.EditorLoadingAndSavingUtils.save_map(world, MAP_PATH):
        log_warn("save_map reported failure for {}".format(MAP_PATH))
    EAL.save_directory(GAME_ROOT, only_if_is_dirty=False, recursive=True)


# --------------------------------------------------------------------------

def main():
    log_info("Project root: {}".format(PROJECT_ROOT))
    ensure_dir(GAME_ROOT)
    import_all()
    mats = build_materials()
    build_level(mats)
    log_info("Map saved: {}".format(MAP_PATH))
    print("[DEADFALL SETUP COMPLETE]")


if __name__ == "__main__":
    main()
