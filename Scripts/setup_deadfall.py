"""DEADFALL one-shot project setup (UE 5.4 - 5.9, run inside the editor).

  1. Imports RawAssets/ into /Game/Deadfall/
  2. Builds the hero Lumen PBR materials
  3. Builds and saves /Game/Deadfall/Maps/Sector07_Main

Idempotent: re-running replaces assets and rebuilds the map from scratch.
Run via: Tools > Execute Python Script, or  -ExecutePythonScript=Scripts/setup_deadfall.py
"""

import os

import unreal

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RAW_ROOT = os.path.join(PROJECT_ROOT, "RawAssets")
GAME_ROOT = "/Game/Deadfall"
MAT_DIR = GAME_ROOT + "/Materials"
TEX_DIR = GAME_ROOT + "/Textures"
WORLD_DIR = GAME_ROOT + "/World"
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


def get_asset_subsystem():
    return _subsystem("EditorAssetSubsystem")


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


# --------------------------------------------------------------------------
# 2. Batch import RawAssets/ -> /Game/Deadfall/
# --------------------------------------------------------------------------

# (RawAssets subfolder, file names, skeletal?)
MESH_IMPORTS = [
    ("World", ["sector07_shell.glb", "hero_police_cruiser.glb", "hero_mrap_convoy.glb",
               "hero_burnt_sedan.glb", "hero_armory_station.glb", "hero_traffic_gantry.glb"], False),
    ("Defenses", ["SM_Barricade_Full.glb", "SM_Flamer_Base.glb", "SM_Flamer_Head.glb",
                  "SM_PowerCore_Base.glb", "SM_PowerCore_Rotor.glb", "SM_Sentry_Base.glb",
                  "SM_Sentry_Head.glb", "SM_Tesla_Full.glb"], False),
    ("Weapons", ["SM_FPS_M9.glb", "SM_FPS_MP7.glb", "SM_FPS_MK18.glb",
                 "SM_FPS_M870.glb", "SM_FPS_M249.glb", "SM_FPS_M110.glb"], False),
    ("Zombies", ["SK_Zombie_Walker.glb", "SK_Zombie_Runner.glb",
                 "SK_Zombie_Spitter.glb", "SK_Zombie_Brute.glb"], True),
]

# file name -> sRGB flag (colour maps True; data maps and HDRIs False)
TEXTURE_IMPORTS = {
    "asphalt.jpg": True, "brick.jpg": True, "concrete.jpg": True,
    "gunmetal.jpg": True, "rust_metal.jpg": True,
    "sector07_ao.jpg": False, "sector07_lightmap.jpg": False,
    "approaching_storm_2k.hdr": False, "industrial_sunset_02_puresky_2k.hdr": False,
}


def _skeletal_pipeline():
    """Interchange pipeline with skeletal meshes + animations explicitly enabled."""
    pipeline = unreal.InterchangeGenericAssetsPipeline()
    mesh = try_get_prop(pipeline, "mesh_pipeline")
    anim = try_get_prop(pipeline, "animation_pipeline")
    if mesh:
        try_set_prop(mesh, "import_skeletal_meshes", True)
    if anim:
        try_set_prop(anim, "import_animations", True)
    return pipeline


def _import_interchange(src, dest, skeletal):
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    source = unreal.InterchangeManager.create_source_data(src)
    params = unreal.ImportAssetParameters()
    try_set_prop(params, "is_automated", True)
    try_set_prop(params, "replace_existing", True)
    if skeletal:
        try:
            pipeline = _skeletal_pipeline()
            try:  # 5.4+: array of soft object paths
                params.override_pipelines.append(unreal.SoftObjectPath(pipeline.get_path_name()))
            except Exception:  # older: array of objects
                params.override_pipelines.append(pipeline)
        except Exception as exc:
            log_warn("Skeletal pipeline override unavailable, using defaults: {}".format(exc))
    return bool(manager.import_asset(dest, source, params))


def _import_legacy(src, dest):
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", src)
    task.set_editor_property("destination_path", dest)
    task.set_editor_property("destination_name", os.path.splitext(os.path.basename(src))[0])
    task.set_editor_property("automated", True)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("save", True)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    return bool(try_get_prop(task, "imported_object_paths"))


def import_file(src, dest, skeletal=False):
    """Import one file: Interchange first, AssetImportTask as fallback."""
    if not os.path.isfile(src):
        log_warn("Missing source file, skipped: {}".format(src))
        return False
    try:
        if _import_interchange(src, dest, skeletal):
            log_info("Imported (Interchange) {} -> {}".format(os.path.basename(src), dest))
            return True
    except Exception as exc:
        log_warn("Interchange failed for {}: {}".format(os.path.basename(src), exc))
    try:
        if _import_legacy(src, dest):
            log_info("Imported (AssetImportTask) {} -> {}".format(os.path.basename(src), dest))
            return True
    except Exception as exc:
        log_warn("AssetImportTask failed for {}: {}".format(os.path.basename(src), exc))
    log_warn("Import FAILED: {}".format(src))
    return False


def import_all():
    for sub, files, skeletal in MESH_IMPORTS:
        dest = "{}/{}".format(GAME_ROOT, sub)
        ensure_dir(dest)
        for name in files:
            import_file(os.path.join(RAW_ROOT, sub, name), dest, skeletal)

    ensure_dir(TEX_DIR)
    for name, srgb in TEXTURE_IMPORTS.items():
        if not import_file(os.path.join(RAW_ROOT, "Textures", name), TEX_DIR):
            continue
        path = "{}/{}".format(TEX_DIR, os.path.splitext(name)[0])
        tex = load_asset(path)
        if tex:
            try_set_prop(tex, "srgb", srgb)
            EAL.save_asset(path)


def find_static_meshes(folder_path, base_name):
    """Resolve the StaticMesh(es) an imported glTF produced.

    Checks, in order: the exact asset <folder>/<base_name>, a subfolder
    <folder>/<base_name>/, then any StaticMesh in <folder> whose name starts
    with base_name - so single-mesh and multi-mesh imports both resolve.
    """
    exact = "{}/{}".format(folder_path, base_name)
    mesh = load_asset(exact)
    if isinstance(mesh, unreal.StaticMesh):
        return [mesh]

    def meshes_in(directory, recursive, prefix=""):
        found = []
        for asset_path in sorted(EAL.list_assets(directory, recursive=recursive, include_folder=False)):
            asset_name = asset_path.split("/")[-1].split(".")[0]
            if not asset_name.lower().startswith(prefix.lower()):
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
        return meshes_in(folder_path, False, base_name)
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
    if existing is not None:  # wrong type (e.g. an old material instance)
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
    """Tiled RGB sample of /Game/Deadfall/Textures/<tex_name> (flat colour if missing)."""
    tex = load_asset("{}/{}".format(TEX_DIR, tex_name))
    if not isinstance(tex, unreal.Texture):
        log_warn("Texture '{}' missing; {} uses a flat colour".format(tex_name, mat.get_name()))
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
    asphalt = texture_rgb(mat, "asphalt", 20.0, "TileScale", fallback=(0.05, 0.05, 0.055))

    # World-space puddle mask: clamp((noise - (1 - PuddleCoverage)) * 4), so a
    # higher PuddleCoverage means more standing water.
    noise = expr(mat, "Noise", scale=0.0022, levels=4, output_min=0.0, output_max=1.0)
    connect(expr(mat, "WorldPosition"), noise, "Position")
    threshold = expr(mat, "OneMinus")
    connect(scalar_param(mat, "PuddleCoverage", 0.48), threshold, "")
    mask = expr(mat, "Clamp", min_default=0.0, max_default=1.0)
    connect(binop(mat, "Multiply", binop(mat, "Subtract", noise, threshold), 4.0), mask, "")

    # Porosity darkening: wet asphalt absorbs more light.
    base = expr(mat, "LinearInterpolate")
    connect(asphalt, base, "A")
    connect(binop(mat, "Multiply", asphalt, 0.42), base, "B")
    connect(mask, base, "Alpha")
    to_property(base, "MP_BASE_COLOR")

    # Dry 0.58 -> mirror-wet 0.04 for sharp Lumen reflections in puddles.
    rough = expr(mat, "LinearInterpolate", const_a=0.58, const_b=0.04)
    connect(mask, rough, "Alpha")
    to_property(rough, "MP_ROUGHNESS")
    to_property(constant(mat, 0.65), "MP_SPECULAR")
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
    boost = scalar_param(mat, "EmissiveBoost", 3.5)
    fresnel = expr(mat, "Fresnel", exponent=2.2, base_reflect_fraction=0.25)

    # Scanlines: sin(worldZ * 0.08 + time * 2) remapped from -1..1 to 0.78..1.0.
    world_z = expr(mat, "ComponentMask", r=False, g=False, b=True, a=False)
    connect(expr(mat, "WorldPosition"), world_z, "")
    phase = binop(mat, "Add", binop(mat, "Multiply", world_z, 0.08),
                  binop(mat, "Multiply", expr(mat, "Time"), 2.0))
    sine = expr(mat, "Sine", period=6.283185)
    connect(phase, sine, "")
    scanline = binop(mat, "Add", binop(mat, "Multiply", sine, 0.11), 0.89)

    # Emissive = Color * EmissiveBoost * scanline * (0.4 + 0.6 * fresnel)
    rim = binop(mat, "Add", binop(mat, "Multiply", fresnel, 0.6), 0.4)
    glow = binop(mat, "Multiply", binop(mat, "Multiply", tint, boost), scanline)
    to_property(binop(mat, "Multiply", glow, rim), "MP_EMISSIVE_COLOR")

    # Opacity = Opacity * (0.35 + 0.65 * fresnel)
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
        log_warn("MIC {} failed ({}); building a standalone material".format(name, exc))
        return build_hologram(name, rgba)


def build_emissive_glow():
    mat = create_or_load_material("M_Emissive_Glow")
    try_set_prop(mat, "shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    tint = vector_param(mat, "Color", color(0.2, 0.85, 1.0))
    to_property(binop(mat, "Multiply", tint, scalar_param(mat, "Intensity", 6.0)), "MP_EMISSIVE_COLOR")
    finish_material(mat)
    return mat


def build_surface(name, tex_name, tile, roughness, metallic=None, fallback=(0.3, 0.3, 0.3)):
    """Simple opaque PBR surface: tiled base colour + constant roughness/metallic."""
    mat = create_or_load_material(name)
    to_property(texture_rgb(mat, tex_name, tile, fallback=fallback), "MP_BASE_COLOR")
    to_property(constant(mat, roughness), "MP_ROUGHNESS")
    if metallic is not None:
        to_property(constant(mat, metallic), "MP_METALLIC")
    finish_material(mat)
    return mat


def build_materials():
    ensure_dir(MAT_DIR)
    mats = {}
    builders = [
        ("asphalt", build_wet_asphalt),
        ("holo_cyan", lambda: build_hologram("M_Hologram_Cyan", (0.22, 0.85, 1.0, 1.0))),
        ("glow", build_emissive_glow),
        ("concrete", lambda: build_surface("M_Concrete_Wall", "concrete", 6.0, 0.85)),
        ("powercore", lambda: build_surface("M_PowerCore_Fallback", "gunmetal", 1.0, 0.32,
                                            metallic=0.85, fallback=(0.12, 0.13, 0.14))),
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


# --------------------------------------------------------------------------
# 4. Level: /Game/Deadfall/Maps/Sector07_Main
# --------------------------------------------------------------------------

# Verbatim from DeadfallTypes.h::GetPadSpecs(): (PadIndex, PadLabel, location, MeshYawOffset)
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

# (mesh base name, label, location cm, yaw) - armory matches DeadfallConfig::ArmoryLocation
HERO_PROPS = [
    ("sector07_shell",      "Sector07_Shell",   (0, 0, 0),           0.0),
    ("hero_traffic_gantry", "Hero_Gantry",      (250, 0, 0),         0.0),
    ("hero_police_cruiser", "Hero_Cruiser",     (950, -850, 0),     15.0),
    ("hero_mrap_convoy",    "Hero_MRAP",        (1400, 1150, 0),   -22.0),
    ("hero_burnt_sedan",    "Hero_BurntSedan1", (-1250, -1400, 0),  38.0),
    ("hero_burnt_sedan",    "Hero_BurntSedan2", (-1600, 1550, 0), -142.0),
    ("hero_armory_station", "Hero_Armory",      (-250, 1450, 0),   -90.0),
]


def rotator(pitch=0.0, yaw=0.0, roll=0.0):
    # Keyword args on purpose: unreal.Rotator's positional order is (roll, pitch, yaw).
    return unreal.Rotator(roll=roll, pitch=pitch, yaw=yaw)


def look_at(src, dst):
    return unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*src), unreal.Vector(*dst))


def spawn(source, loc, rot=None, label=None):
    """Spawn from an actor class or an asset (StaticMesh -> StaticMeshActor)."""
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
    """Open an empty Sector07_Main: wipe it if it exists, otherwise create it."""
    ensure_dir(GAME_ROOT + "/Maps")
    level_sub = get_level_subsystem()
    if EAL.does_asset_exist(MAP_PATH) and level_sub and level_sub.load_level(MAP_PATH):
        # Rebuild in place - a loaded map cannot be deleted/overwritten by new_level.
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


def spawn_box(label, loc, scale, material):
    """Scaled engine cube (100 cm) with blocking collision."""
    cube = EAL.load_asset("/Engine/BasicShapes/Cube")
    actor = spawn(cube, loc, label=label)
    if not actor:
        return None
    actor.set_actor_scale3d(unreal.Vector(*scale))
    comp = actor.static_mesh_component
    comp.set_collision_profile_name("BlockAll")
    if material:
        comp.set_material(0, material)
    return actor


def build_geometry(mats):
    # 80 m x 80 m deck: 20 cm thick cube centred at Z=-10 so the top sits at Z=0.
    spawn_box("Deck_WetAsphalt", (0, 0, -10), (80.0, 80.0, 0.2), mats.get("asphalt"))

    # Perimeter walls: 450 cm tall, 80 cm thick, at X/Y = +-4000.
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
            # Per-poly collision so the player/AI collide with the real hull shape.
            body = try_get_prop(mesh, "body_setup")
            if body and complex_flag is not None:
                try_set_prop(body, "collision_trace_flag", complex_flag)
            suffix = "" if len(meshes) == 1 else "_{:02d}".format(index)
            actor = spawn(mesh, loc, rotator(yaw=yaw), label + suffix)
            if actor:
                actor.static_mesh_component.set_collision_profile_name("BlockAll")


def set_first(obj, names, values):
    """Try every name/value combination until one sticks."""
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
            pad = spawn(pad_cls, loc, rotator(yaw=yaw), label="BuildPad_{}_{}".format(index, pad_label.replace(" ", "")))
            if not pad:
                continue
            set_first(pad, ("pad_index", "PadIndex"), (index,))
            set_first(pad, ("pad_label", "PadLabel"),
                      (pad_label, unreal.Text(pad_label), unreal.Name(pad_label)))
            set_first(pad, ("mesh_yaw_offset", "MeshYawOffset"), (0.0,))
    else:
        log_warn("DeadfallBuildPad class not found (is the C++ module compiled?)")

    # Matches DeadfallConfig::PlayerSpawn.
    spawn(unreal.PlayerStart, (-2450, 0, 110), rotator(yaw=0.0), "PlayerStart")

    # Default brush is a 200 cm cube -> 84 m x 84 m x 12 m.
    nav = spawn(unreal.NavMeshBoundsVolume, (200, 0, 200), label="NavMeshBounds")
    if nav:
        nav.set_actor_scale3d(unreal.Vector(42.0, 42.0, 6.0))


def spawn_light(cls, label, loc, rot, rgb, intensity, **props):
    """Spawn a movable light and configure its component."""
    actor = spawn(cls, loc, rot, label)
    comp = actor.root_component
    comp.set_mobility(unreal.ComponentMobility.MOVABLE)
    comp.set_light_color(color(*rgb))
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
        "lumen_scene_lighting_quality": 2.0,
        "lumen_reflection_quality": 1.5,
        "bloom_intensity": 0.55,
        "vignette_intensity": 0.32,
        "auto_exposure_min_brightness": -0.8,
        "auto_exposure_max_brightness": 1.8,
        "color_saturation": unreal.Vector4(1.08, 1.08, 1.08, 1.0),
        "color_contrast": unreal.Vector4(1.06, 1.06, 1.06, 1.0),
    }
    for name, value in values.items():
        if value is None or not try_set_prop(settings, name, value):
            log_warn("PostProcess setting '{}' unavailable".format(name))
            continue
        try_set_prop(settings, "override_" + name, True)
    ppv.set_editor_property("settings", settings)


def build_lighting():
    # Low amber dusk sun (pitch -14, yaw -32).
    spawn_light(unreal.DirectionalLight, "Sun_Dusk", (0, 0, 2000), rotator(pitch=-14.0, yaw=-32.0),
                (1.0, 0.72, 0.50), 4.2, atmosphere_sun_light=True,
                volumetric_scattering_intensity=2.4)

    # Real-time captured sky; the HDRI cubemap is kept as the specified-cubemap fallback.
    sky = spawn(unreal.SkyLight, (0, 0, 1500), label="SkyLight")
    sky_comp = sky.root_component
    sky_comp.set_mobility(unreal.ComponentMobility.MOVABLE)
    sky_comp.set_light_color(color(0.76, 0.84, 1.0))
    try_set_prop(sky_comp, "intensity", 1.35)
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

    fog = spawn(unreal.ExponentialHeightFog, (0, 0, 150), label="HeightFog").root_component
    slate_blue = color(0.16, 0.22, 0.34)
    for name, value in (("fog_density", 0.012), ("fog_height_falloff", 0.25),
                        ("volumetric_fog", True),
                        ("volumetric_fog_scattering_distribution", 0.45),
                        ("volumetric_fog_distance", 12000.0)):
        try_set_prop(fog, name, value)
    # Property was renamed across engine versions.
    if not try_set_prop(fog, "fog_inscattering_luminance", slate_blue):
        try_set_prop(fog, "fog_inscattering_color", slate_blue)

    build_post_process()

    # Six sodium-vapour streetlamps down both flanks, tilted in toward the boulevard.
    for x in (-1600, 0, 1600):
        for sign, side in ((-1, "W"), (1, "E")):
            pos = (x, sign * 1350, 680)
            spawn_light(unreal.SpotLight, "Streetlamp_{}_{}".format(side, x), pos,
                        look_at(pos, (x, sign * 800, 0)), (1.0, 0.62, 0.24), 90000.0,
                        attenuation_radius=2400.0, outer_cone_angle=62.0, inner_cone_angle=38.0)

    # Two quarantine searchlights on the gantry cutting through the volumetric fog.
    for index, (pos, target) in enumerate((((250, -520, 760), (-900, 0, 60)),
                                           ((250, 520, 760), (1200, 0, 60)))):
        spawn_light(unreal.SpotLight, "Searchlight_{}".format(index + 1), pos, look_at(pos, target),
                    (0.72, 0.88, 1.0), 220000.0, volumetric_scattering_intensity=4.5,
                    attenuation_radius=4500.0, outer_cone_angle=24.0, inner_cone_angle=14.0)

    # Practical hero lights: (label, location, colour, intensity, radius)
    practicals = [
        ("Cruiser_Red",   (950, -850, 210),    (1.0, 0.05, 0.05), 9000.0,  900.0),
        ("Cruiser_Blue",  (950, -790, 210),    (0.08, 0.2, 1.0),  9000.0,  900.0),
        ("SedanFire_1",   (-1250, -1400, 120), (1.0, 0.42, 0.08), 14000.0, 1100.0),
        ("SedanFire_2",   (-1600, 1550, 120),  (1.0, 0.42, 0.08), 14000.0, 1100.0),
        ("Armory_Emerald", (-250, 1340, 220),  (0.1, 1.0, 0.45),  8000.0,  900.0),
    ]
    for label, pos, rgb, intensity, radius in practicals:
        spawn_light(unreal.PointLight, label, pos, None, rgb, intensity, attenuation_radius=radius)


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
