# DEADFALL — Quarantine Sector 07

### Unreal Engine 5 Edition

The quarantine wall failed at dusk. You have a power core, a handful of blueprints, six guns and a storm rolling in.

**DEADFALL** is a round-based tower-defense FPS: build and upgrade defenses during the prep phase, then hold Sector 07 against walkers, runners, brutes and spitters. This edition rebuilds the game in Unreal Engine 5 with Lumen, Nanite, Virtual Shadow Maps and TSR — and one script sets up the whole project.

> Prefer the browser? Play the WebGPU edition: **https://idio94.github.io/deadfall-webgpu/**

---

## Quick Start (Windows / Lenovo Legion)

**Prerequisites**

| Requirement | Notes |
| --- | --- |
| **Unreal Engine 5.4 – 5.9** | Install from the Epic Games Launcher. The newest installed 5.x is picked automatically. |
| **Visual Studio 2022** | With the **"Game development with C++"** workload **and a Windows SDK** (Community edition is fine). |
| **Git** | To clone the repository. |
| **DX12 / Shader Model 6 GPU** | Any recent GeForce RTX Legion qualifies. |

**One line in PowerShell:**

```powershell
git clone https://github.com/idio94/deadfall-ue5.git; cd deadfall-ue5; .\setup_and_launch.ps1
```

If PowerShell answers *"running scripts is disabled on this system"*, run `.\setup_and_launch.bat` instead (or double-click it in Explorer). It starts the same script with the execution policy bypassed for that one run.

The first run compiles the C++ module and all shaders, so expect several minutes. Later runs skip the import and relaunch quickly.

**Flags**

| Flag | Effect |
| --- | --- |
| `-ForceImport` | Re-import all assets and rebuild `Sector07_Main` even if the map already exists. |
| `-SkipBuild` | Skip the C++ compile (fastest relaunch when the code has not changed). |
| `-SkipImport` | Never run the asset import / map assembly. |
| `-NoLaunch` | Build and import only; do not open the editor. |
| `-EnginePath <path>` | Use a specific engine, e.g. `-EnginePath "D:\Epic Games\UE_5.6"`, instead of auto-detection. |

```powershell
.\setup_and_launch.ps1 -SkipBuild                    # quick relaunch
.\setup_and_launch.ps1 -ForceImport                  # rebuild the map from RawAssets
.\setup_and_launch.bat -EnginePath "D:\UE_5.6"       # flags pass through the .bat too
```

The script works on Windows PowerShell 5.1 and PowerShell 7. It sets `"EngineAssociation"` in `Deadfall.uproject` to the detected engine version, so that one line may show up as a local change in `git status`.

---

## What `setup_and_launch.ps1` Builds Automatically

| Step | What happens |
| --- | --- |
| **Engine detection** | Finds the newest UE 5.x via `-EnginePath`, the common `Epic Games` install folders on `C:`/`D:`/`E:`, or the Windows Registry, then patches `EngineAssociation` to match. |
| **[1/3] C++ module compilation** | Builds `DeadfallEditor Win64 Development` with the engine's `Build.bat`. |
| **[2/3] Asset import + map assembly** | Runs `Scripts/setup_deadfall.py` inside the editor on your real GPU: |
| | • Batch-imports every GLB and texture in `RawAssets/` through **Interchange** |
| | • Generates the procedural **Lumen wet-asphalt / puddle** and **hologram** shaders |
| | • Assembles the **Sector 07** map with dusk storm lighting |
| **[3/3] Launch** | Opens the editor directly on `/Game/Deadfall/Maps/Sector07_Main`. Press **`Alt+P`** to Play-in-Editor. |

Step 2 only runs when `Content/Deadfall/Maps/Sector07_Main.umap` is missing or `-ForceImport` is passed. Everything it produces lives in `Content/Deadfall/`, which is git-ignored and rebuilt from `RawAssets/` on demand.

---

## Controls

| Input | Action |
| --- | --- |
| `W` `A` `S` `D` | Move |
| `Shift` | Sprint |
| `Space` | Jump |
| `Ctrl` / `C` | Crouch |
| `LMB` | Fire |
| `RMB` | Aim down sights |
| `R` | Reload (or Restart on Game Over) |
| `1` – `6` / `Scroll` | Select / cycle weapon |
| `G` | Throw frag grenade |
| `F` | Flashlight |
| `B` | Bodycam CMOS optics |
| `E` | Build / Upgrade / Armory |
| `X` | Cycle blueprint |
| `H` | Repair |
| `V` | Sell |
| `Tab` | Tactical Command menu |
| `Enter` | Skip prep phase |
| `Esc` | Close menu |

---

## Project Architecture

```text
deadfall-ue5/
├── Deadfall.uproject            Project descriptor (Python + Editor Scripting plugins enabled)
├── setup_and_launch.ps1         1-click setup: detect engine → compile → import → launch
├── setup_and_launch.bat         Double-click wrapper for the .ps1
├── Source/Deadfall/             C++ gameplay module (game mode, player, weapons, zombies, defenses, VFX, storm, UI)
├── Scripts/setup_deadfall.py    Editor Python: Interchange import, shader generation, map assembly
├── RawAssets/                   Source art, imported on first run
│   ├── World/                   Sector 07 shell + hero props (cruiser, MRAP convoy, armory, gantry…)
│   ├── Defenses/                Power core, sentry, flamer, tesla, barricade (moving parts pre-split)
│   ├── Weapons/                 First-person M9, MP7, MK18, M870, M249, M110
│   ├── Zombies/                 Rigged + animated walker, runner, brute, spitter
│   └── Textures/                Surface textures + HDRI skies
├── Tools/export_ue5_assets.py   Blender script that prepares RawAssets/ from the WebGPU edition
└── Config/                      DX12 + SM6, Lumen GI/reflections, Nanite, Virtual Shadow Maps, TSR
```

---

## Optional AAA+ Upgrades (Fab / Megascans / Niagara)

The project is complete out of the box with pooled Lumen-emissive 3D combat VFX (`DeadfallVfx`: bullet tracers, sparks, blood bursts, frag fireballs/shockwaves, sentry lasers, flamer jets, Tesla lightning, Spitter acid), dynamic dusk storm rain/lightning/thunder & animated practical lights (`DeadfallStormDirector`: police strobes, flickering sedan fires with rising embers, sweeping searchlights), and physical boulevard streetlamps, road markings and Jersey barriers. These swaps push it further:

- **Megascans surfaces.** Grab a wet asphalt or cracked concrete surface from **Fab** (Quixel Megascans) and use it in place of the procedural `M_WetAsphalt_Lumen` on the street meshes. Keep roughness low in the puddle areas so Lumen reflections still catch the storm sky.
- **Niagara particle polish.** The built-in pooled emissive VFX render in both PIE and Shipping builds with zero external assets. You can optionally layer Niagara smoke/debris emitters on top of explosions and gun muzzles.
- **Hardware Ray Tracing on RTX Legion GPUs.** Lumen runs in software mode by default so the project works on any DX12 GPU. On an RTX 30/40/50-series card, change one line in `Config/DefaultEngine.ini` and restart the editor:

  ```ini
  r.Lumen.HardwareRayTracing=True
  ```

  `r.RayTracing=True` is already set, so the ray tracing shaders are compiled and ready.

Keep your own additions outside `Content/Deadfall/`: that folder is git-ignored, and `-ForceImport` regenerates it and may overwrite manual edits.

---

## Troubleshooting

| Symptom | Fix |
| --- | --- |
| *"No usable Unreal Engine 5.x installation was found"* | Install UE 5.4 – 5.9 from the Epic Games Launcher, or pass `-EnginePath`. |
| Step 1 fails | Open the Visual Studio Installer and add **"Game development with C++"** plus a Windows 10/11 SDK. |
| Step 2 fails | Read `Saved\Logs\Deadfall.log`, fix the cause, then re-run with `-ForceImport`. |
| Editor opens on an empty level | The map was never built. Run `.\setup_and_launch.ps1 -ForceImport`. |

---

**Also available:** the original WebGPU edition, playable in the browser at **https://idio94.github.io/deadfall-webgpu/**
