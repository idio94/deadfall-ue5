// DEADFALL - Quarantine Sector 07

#include "Deadfall.h"

#include "Animation/AnimSequence.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY(LogDeadfall);

IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultGameModuleImpl, Deadfall, "Deadfall");

namespace DeadfallAssetsPrivate
{
	/**
	 * Accepts "/Game/Foo/Bar" or "/Game/Foo/Bar.Bar" and produces the long package name
	 * ("/Game/Foo/Bar") plus the full object path ("/Game/Foo/Bar.Bar").
	 */
	static bool ResolveAssetPath(const FString& InPath, FString& OutPackageName, FString& OutObjectPath)
	{
		const FString Path = InPath.TrimStartAndEnd();
		if (Path.IsEmpty() || !Path.StartsWith(TEXT("/")))
		{
			return false;
		}

		int32 DotIndex = INDEX_NONE;
		if (Path.FindChar(TEXT('.'), DotIndex))
		{
			OutPackageName = Path.Left(DotIndex);
			OutObjectPath = Path;
		}
		else
		{
			int32 SlashIndex = INDEX_NONE;
			if (!Path.FindLastChar(TEXT('/'), SlashIndex) || SlashIndex >= Path.Len() - 1)
			{
				return false;
			}

			OutPackageName = Path;
			OutObjectPath = Path + TEXT(".") + Path.Mid(SlashIndex + 1);
		}

		return FPackageName::IsValidLongPackageName(OutPackageName);
	}

	/** Loads an asset by path, returning nullptr (without load warnings) when its package does not exist. */
	template <typename AssetType>
	static AssetType* LoadExact(const FString& InPath)
	{
		FString PackageName;
		FString ObjectPath;
		if (!ResolveAssetPath(InPath, PackageName, ObjectPath))
		{
			return nullptr;
		}

		// Checking the package first keeps missing content silent instead of spamming load errors.
		if (!FPackageName::DoesPackageExist(PackageName))
		{
			return nullptr;
		}

		return LoadObject<AssetType>(nullptr, *ObjectPath);
	}

	/**
	 * Searches InFolder (recursively) through the asset registry for an asset of AssetType whose
	 * name matches InNameHint, case-insensitive. An exact name match wins; otherwise the shortest
	 * name containing the hint is used (ties broken alphabetically) so results are deterministic.
	 */
	template <typename AssetType>
	static AssetType* FindInFolder(const FString& InFolder, const FString& InNameHint)
	{
		FString Folder = InFolder.TrimStartAndEnd();
		Folder.RemoveFromEnd(TEXT("/"));

		const FString NameHint = InNameHint.TrimStartAndEnd();

		if (Folder.IsEmpty() || NameHint.IsEmpty() || !FPackageName::IsValidPath(Folder + TEXT("/")))
		{
			return nullptr;
		}

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

#if WITH_EDITOR
		// Asset discovery is asynchronous in the editor; make sure this folder is indexed before querying it.
		// (Already-scanned folders are skipped, so repeated calls are cheap.)
		const TArray<FString> ScanPaths = { Folder };
		AssetRegistry.ScanPathsSynchronous(ScanPaths);
#endif

		FARFilter Filter;
		Filter.PackagePaths.Add(FName(*Folder));
		Filter.ClassPaths.Add(AssetType::StaticClass()->GetClassPathName());
		Filter.bRecursivePaths = true;
		Filter.bRecursiveClasses = true;

		TArray<FAssetData> Candidates;
		AssetRegistry.GetAssets(Filter, Candidates);

		const FAssetData* Best = nullptr;
		FString BestName;

		for (const FAssetData& Candidate : Candidates)
		{
			const FString CandidateName = Candidate.AssetName.ToString();

			if (CandidateName.Equals(NameHint, ESearchCase::IgnoreCase))
			{
				Best = &Candidate;
				break;
			}

			if (!CandidateName.Contains(NameHint, ESearchCase::IgnoreCase))
			{
				continue;
			}

			const bool bIsBetter =
				Best == nullptr
				|| CandidateName.Len() < BestName.Len()
				|| (CandidateName.Len() == BestName.Len() && CandidateName.Compare(BestName, ESearchCase::IgnoreCase) < 0);

			if (bIsBetter)
			{
				Best = &Candidate;
				BestName = CandidateName;
			}
		}

		return Best != nullptr ? Cast<AssetType>(Best->GetAsset()) : nullptr;
	}
}

namespace DeadfallAssets
{
	UStaticMesh* LoadStaticMesh(const FString& ExactPath, const FString& FolderFallback, const FString& NameHint, const TCHAR* BasicShapeFallback)
	{
		if (UStaticMesh* Mesh = DeadfallAssetsPrivate::LoadExact<UStaticMesh>(ExactPath))
		{
			return Mesh;
		}

		if (UStaticMesh* Mesh = DeadfallAssetsPrivate::FindInFolder<UStaticMesh>(FolderFallback, NameHint))
		{
			UE_LOG(LogDeadfall, Log, TEXT("LoadStaticMesh: '%s' not found, using '%s' (matched hint '%s' in '%s')."),
				*ExactPath, *Mesh->GetPathName(), *NameHint, *FolderFallback);
			return Mesh;
		}

		if (BasicShapeFallback != nullptr && *BasicShapeFallback != TEXT('\0'))
		{
			if (UStaticMesh* Mesh = DeadfallAssetsPrivate::LoadExact<UStaticMesh>(FString(BasicShapeFallback)))
			{
				UE_LOG(LogDeadfall, Log, TEXT("LoadStaticMesh: '%s' (hint '%s') not found, using basic shape '%s'."),
					*ExactPath, *NameHint, BasicShapeFallback);
				return Mesh;
			}
		}

		UE_LOG(LogDeadfall, Warning, TEXT("LoadStaticMesh: no mesh available for '%s' (hint '%s' in '%s')."),
			*ExactPath, *NameHint, *FolderFallback);
		return nullptr;
	}

	USkeletalMesh* LoadSkeletalMesh(const FString& ExactPath, const FString& FolderFallback, const FString& NameHint)
	{
		if (USkeletalMesh* Mesh = DeadfallAssetsPrivate::LoadExact<USkeletalMesh>(ExactPath))
		{
			return Mesh;
		}

		if (USkeletalMesh* Mesh = DeadfallAssetsPrivate::FindInFolder<USkeletalMesh>(FolderFallback, NameHint))
		{
			UE_LOG(LogDeadfall, Log, TEXT("LoadSkeletalMesh: '%s' not found, using '%s' (matched hint '%s' in '%s')."),
				*ExactPath, *Mesh->GetPathName(), *NameHint, *FolderFallback);
			return Mesh;
		}

		// Not an error: callers are expected to fall back to procedural capsules.
		UE_LOG(LogDeadfall, Verbose, TEXT("LoadSkeletalMesh: '%s' (hint '%s' in '%s') is absent."),
			*ExactPath, *NameHint, *FolderFallback);
		return nullptr;
	}

	UAnimSequence* LoadAnimSequence(const FString& Folder, const FString& NameContains)
	{
		UAnimSequence* Sequence = DeadfallAssetsPrivate::FindInFolder<UAnimSequence>(Folder, NameContains);
		if (Sequence == nullptr)
		{
			UE_LOG(LogDeadfall, Verbose, TEXT("LoadAnimSequence: nothing matching '%s' in '%s'."), *NameContains, *Folder);
		}

		return Sequence;
	}

	UMaterialInterface* LoadMaterial(const FString& ExactPath)
	{
		UMaterialInterface* Material = DeadfallAssetsPrivate::LoadExact<UMaterialInterface>(ExactPath);
		if (Material == nullptr)
		{
			UE_LOG(LogDeadfall, Verbose, TEXT("LoadMaterial: '%s' is absent."), *ExactPath);
		}

		return Material;
	}
}
