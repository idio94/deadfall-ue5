// DEADFALL - Quarantine Sector 07

#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

class UAnimSequence;
class UMaterialInterface;
class USkeletalMesh;
class UStaticMesh;

DEADFALL_API DECLARE_LOG_CATEGORY_EXTERN(LogDeadfall, Log, All);

/**
 * Resilient asset loaders.
 *
 * None of these assert or emit load warnings when content is missing: they check that the
 * package exists before loading it, so the game stays playable (with placeholder shapes)
 * while art is still being imported.
 *
 * Paths may be given either as a package path ("/Game/Deadfall/Defenses/SM_Sentry_Base")
 * or as a full object path ("/Game/Deadfall/Defenses/SM_Sentry_Base.SM_Sentry_Base").
 */
namespace DeadfallAssets
{
	/**
	 * Loads a static mesh, trying in order:
	 *   1. ExactPath
	 *   2. any UStaticMesh under FolderFallback (recursive) whose name matches NameHint (case-insensitive)
	 *   3. BasicShapeFallback (an engine basic shape; pass nullptr to disable)
	 * Returns nullptr only if every step fails.
	 */
	DEADFALL_API UStaticMesh* LoadStaticMesh(
		const FString& ExactPath,
		const FString& FolderFallback,
		const FString& NameHint,
		const TCHAR* BasicShapeFallback = TEXT("/Engine/BasicShapes/Cube.Cube"));

	/**
	 * Loads a skeletal mesh from ExactPath, then from FolderFallback by NameHint (case-insensitive).
	 * Returns nullptr if absent so callers can fall back to procedural capsules.
	 */
	DEADFALL_API USkeletalMesh* LoadSkeletalMesh(
		const FString& ExactPath,
		const FString& FolderFallback,
		const FString& NameHint);

	/**
	 * Scans the asset registry for a UAnimSequence under Folder (recursive) whose name contains
	 * NameContains (case-insensitive). Returns nullptr if absent.
	 */
	DEADFALL_API UAnimSequence* LoadAnimSequence(const FString& Folder, const FString& NameContains);

	/** Loads a material or material instance from ExactPath. Returns nullptr if absent. */
	DEADFALL_API UMaterialInterface* LoadMaterial(const FString& ExactPath);
}
