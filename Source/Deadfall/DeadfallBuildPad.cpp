// DEADFALL UE5 - build pad.

#include "DeadfallBuildPad.h"

#include "Deadfall.h"
#include "DeadfallDefense.h"
#include "DeadfallTypes.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace DeadfallPad
{
	/** M_Hologram_Cyan is looked up in these folders, in order. */
	const TCHAR* const HologramPaths[] =
	{
		TEXT("/Game/Deadfall/Materials/M_Hologram_Cyan")
	};

	const FLinearColor IdleCyan(0.10f, 0.55f, 0.75f);
	const FLinearColor Emerald(0.06f, 0.92f, 0.42f);
	const FLinearColor Crimson(1.0f, 0.10f, 0.12f);
	const FLinearColor SelectedAmber(1.0f, 0.68f, 0.18f);
	const FLinearColor OccupiedDim(0.04f, 0.16f, 0.24f);

	constexpr int32 NumSlots = 4;

	/**
	 * Stand-in for one defense type while its art is missing. Engine basic shapes are 100 cm and
	 * centred on their pivot, so each one is scaled and lifted to sit on the pad.
	 */
	struct FGhostPlaceholder
	{
		const TCHAR* Shape;
		FVector Scale;
		float Z;
	};

	const FGhostPlaceholder& GetGhostPlaceholder(int32 Slot)
	{
		static const FGhostPlaceholder Placeholders[NumSlots] =
		{
			{ TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), FVector(0.7f, 0.7f, 1.2f), 60.f },   // Sentry
			{ TEXT("/Engine/BasicShapes/Cube.Cube"), FVector(2.2f, 0.4f, 1.1f), 55.f },           // Barricade
			{ TEXT("/Engine/BasicShapes/Cone.Cone"), FVector(0.8f, 0.8f, 1.2f), 60.f },           // Flamer
			{ TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), FVector(0.45f, 0.45f, 2.0f), 100.f } // Tesla
		};
		return Placeholders[FMath::Clamp(Slot, 0, NumSlots - 1)];
	}

	/** Maps the shared enum onto a table index without assuming its numeric values. */
	int32 SlotForType(EDeadfallDefenseType Type)
	{
		switch (Type)
		{
		case EDeadfallDefenseType::Barricade:
			return 1;
		case EDeadfallDefenseType::Flamer:
			return 2;
		case EDeadfallDefenseType::Tesla:
			return 3;
		case EDeadfallDefenseType::Sentry:
		default:
			return 0;
		}
	}

	bool IsPlaceholder(const UStaticMesh* Mesh)
	{
		return Mesh && Mesh->GetPathName().StartsWith(TEXT("/Engine/"));
	}

	const TArray<FName>& TintParams()
	{
		static const TArray<FName> Params =
		{
			FName(TEXT("Color")),
			FName(TEXT("BaseColor")),
			FName(TEXT("EmissiveColor")),
			FName(TEXT("GlowColor")),
			FName(TEXT("Tint"))
		};
		return Params;
	}

	/** True if the material exposes at least one colour parameter this pad knows how to drive. */
	bool HasTintParam(const UMaterialInterface* Material)
	{
		if (!Material)
		{
			return false;
		}

		FLinearColor Unused;
		for (const FName& Param : TintParams())
		{
			if (Material->GetVectorParameterValue(FHashedMaterialParameterInfo(Param), Unused))
			{
				return true;
			}
		}
		return false;
	}

	void ApplyTint(UMaterialInstanceDynamic* Mid, const FLinearColor& Color)
	{
		if (!Mid)
		{
			return;
		}
		for (const FName& Param : TintParams())
		{
			Mid->SetVectorParameterValue(Param, Color);
		}
		Mid->SetScalarParameterValue(FName(TEXT("Opacity")), Color.A);
	}
}

ADeadfallBuildPad::ADeadfallBuildPad()
{
	PrimaryActorTick.bCanEverTick = false;

	// Hard references to engine content so it is always cooked.
	static ConstructorHelpers::FObjectFinder<UStaticMesh> DiscFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ShapeMaterialFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (ShapeMaterialFinder.Succeeded())
	{
		FallbackMaterial = ShapeMaterialFinder.Object;
	}

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	PadRingMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PadRingMesh"));
	PadRingMesh->SetupAttachment(SceneRoot);
	PadRingMesh->SetRelativeLocation(FVector(0.f, 0.f, 0.8f));
	PadRingMesh->SetRelativeScale3D(FVector(2.6f, 2.6f, 0.02f));
	PadRingMesh->SetMobility(EComponentMobility::Movable);
	PadRingMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PadRingMesh->SetGenerateOverlapEvents(false);
	PadRingMesh->SetCanEverAffectNavigation(false);
	PadRingMesh->SetCastShadow(false);
	if (DiscFinder.Succeeded())
	{
		PadRingMesh->SetStaticMesh(DiscFinder.Object);
	}
	if (FallbackMaterial)
	{
		PadRingMesh->SetMaterial(0, FallbackMaterial);
	}

	GhostMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("GhostMesh"));
	GhostMesh->SetupAttachment(SceneRoot);
	GhostMesh->SetMobility(EComponentMobility::Movable);
	GhostMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	GhostMesh->SetGenerateOverlapEvents(false);
	GhostMesh->SetCanEverAffectNavigation(false);
	GhostMesh->SetCastShadow(false);
	GhostMesh->SetVisibility(false);
}

void ADeadfallBuildPad::BeginPlay()
{
	Super::BeginPlay();

	RefreshVisuals();
}

void ADeadfallBuildPad::SetPadInfo(int32 InIndex, const FString& InLabel)
{
	PadIndex = InIndex;
	PadLabel = InLabel;
}

void ADeadfallBuildPad::SetHovered(bool bHovered, EDeadfallDefenseType SelectedType, bool bCanAfford)
{
	const int32 Slot = DeadfallPad::SlotForType(SelectedType);

	if (bVisualsValid
		&& bHovered == bIsHovered
		&& bCanAfford == bHoverAffordable
		&& Slot == HoverSlot
		&& IsOccupied() == bLastOccupied)
	{
		return;
	}

	bIsHovered = bHovered;
	bHoverAffordable = bCanAfford;
	HoverType = SelectedType;
	HoverSlot = Slot;
	RefreshVisuals();
}

bool ADeadfallBuildPad::IsOccupied() const
{
	return IsValid(DeployedDefense);
}

ADeadfallDefense* ADeadfallBuildPad::PlaceDefense(EDeadfallDefenseType Type)
{
	if (IsOccupied())
	{
		UE_LOG(LogDeadfall, Warning, TEXT("Build pad %d (%s) is already occupied."), PadIndex, *PadLabel);
		return nullptr;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	FActorSpawnParameters Params;
	Params.Owner = this;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// Apply MeshYawOffset consistently so the spawned defense matches the ghost preview.
	const FVector SpawnLoc = GetActorLocation();
	const FRotator SpawnRot = GetActorRotation() + FRotator(0.f, MeshYawOffset, 0.f);

	ADeadfallDefense* Def = World->SpawnActor<ADeadfallDefense>(ADeadfallDefense::StaticClass(), SpawnLoc, SpawnRot, Params);
	if (!Def)
	{
		UE_LOG(LogDeadfall, Warning, TEXT("Build pad %d (%s) failed to spawn a defense."), PadIndex, *PadLabel);
		return nullptr;
	}

	Def->InitDefense(Type, PadIndex);
	Def->OnDestroyed.AddDynamic(this, &ADeadfallBuildPad::HandleDefenseDestroyed);
	DeployedDefense = Def;

	RefreshVisuals();
	return Def;
}

void ADeadfallBuildPad::ClearDefense()
{
	ADeadfallDefense* Def = DeployedDefense.Get();
	DeployedDefense = nullptr;

	if (IsValid(Def))
	{
		Def->OnDestroyed.RemoveDynamic(this, &ADeadfallBuildPad::HandleDefenseDestroyed);
		Def->Destroy();
	}

	RefreshVisuals();
}

void ADeadfallBuildPad::HandleDefenseDestroyed(AActor* DestroyedActor)
{
	if (DestroyedActor && DeployedDefense.Get() == DestroyedActor)
	{
		DeployedDefense = nullptr;
		RefreshVisuals();
	}
}

void ADeadfallBuildPad::EnsureMaterials()
{
	if (PadRingMID && GhostMID)
	{
		return;
	}

	// The ring and ghost carry gameplay information in their colour, so the hologram material is
	// only used if it can actually be tinted. Otherwise both use the engine BasicShapeMaterial.
	UMaterialInterface* BaseMaterial = nullptr;
	for (const TCHAR* HologramPath : DeadfallPad::HologramPaths)
	{
		UMaterialInterface* Hologram = DeadfallAssets::LoadMaterial(HologramPath);
		if (DeadfallPad::HasTintParam(Hologram))
		{
			BaseMaterial = Hologram;
			break;
		}
	}
	if (!BaseMaterial)
	{
		BaseMaterial = FallbackMaterial;
	}
	if (!BaseMaterial)
	{
		return;
	}

	if (!PadRingMID)
	{
		PadRingMID = UMaterialInstanceDynamic::Create(BaseMaterial, this);
		PadRingMesh->SetMaterial(0, PadRingMID);
	}
	if (!GhostMID)
	{
		GhostMID = UMaterialInstanceDynamic::Create(BaseMaterial, this);
	}
}

void ADeadfallBuildPad::RefreshVisuals()
{
	EnsureMaterials();

	const bool bOccupied = IsOccupied();
	bLastOccupied = bOccupied;
	bVisualsValid = true;

	const bool bShowGhost = bIsHovered && !bOccupied;
	if (bShowGhost)
	{
		if (GhostSlotShown != HoverSlot)
		{
			GhostSlotShown = HoverSlot;

			UStaticMesh* Mesh = ResolveGhostMesh(HoverType, HoverSlot);
			GhostMesh->SetStaticMesh(Mesh);

			if (DeadfallPad::IsPlaceholder(Mesh))
			{
				const DeadfallPad::FGhostPlaceholder& Placeholder = DeadfallPad::GetGhostPlaceholder(HoverSlot);
				GhostMesh->SetRelativeScale3D(Placeholder.Scale);
				GhostMesh->SetRelativeLocation(FVector(0.f, 0.f, Placeholder.Z));
			}
			else
			{
				GhostMesh->SetRelativeScale3D(FVector::OneVector);
				GhostMesh->SetRelativeLocation(FVector::ZeroVector);
			}

			if (GhostMID)
			{
				const int32 NumMaterials = GhostMesh->GetNumMaterials();
				for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
				{
					GhostMesh->SetMaterial(MaterialIndex, GhostMID);
				}
			}
		}

		GhostMesh->SetRelativeRotation(FRotator(0.f, MeshYawOffset, 0.f));

		FLinearColor GhostTint = bHoverAffordable ? DeadfallPad::Emerald : DeadfallPad::Crimson;
		GhostTint.A = 0.55f;
		DeadfallPad::ApplyTint(GhostMID, GhostTint);
	}
	GhostMesh->SetVisibility(bShowGhost);

	FLinearColor RingColor = DeadfallPad::IdleCyan;
	if (bOccupied)
	{
		RingColor = bIsHovered ? DeadfallPad::SelectedAmber : DeadfallPad::OccupiedDim;
	}
	else if (bIsHovered)
	{
		RingColor = bHoverAffordable ? DeadfallPad::Emerald : DeadfallPad::Crimson;
	}
	RingColor.A = 0.6f;
	DeadfallPad::ApplyTint(PadRingMID, RingColor);
}

UStaticMesh* ADeadfallBuildPad::ResolveGhostMesh(EDeadfallDefenseType Type, int32 Slot)
{
	if (const TObjectPtr<UStaticMesh>* Cached = GhostMeshCache.Find(Slot))
	{
		return Cached->Get();
	}

	// Same base mesh the defense itself loads, so the preview always matches what gets built.
	// Two-part turrets (Sentry, Flamer) preview their base only.
	const FDeadfallDefenseConfig& Config = DeadfallConfig::GetDefenseConfig(Type);
	UStaticMesh* Mesh = DeadfallAssets::LoadStaticMesh(
		Config.BaseAssetPath,
		DeadfallConfig::DefenseAssetFolder,
		Config.BaseHint,
		DeadfallPad::GetGhostPlaceholder(Slot).Shape);

	GhostMeshCache.Add(Slot, Mesh);
	return Mesh;
}
