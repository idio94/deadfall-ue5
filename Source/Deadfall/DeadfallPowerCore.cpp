// DEADFALL - Quarantine Sector 07

#include "DeadfallPowerCore.h"

#include "Deadfall.h"
#include "DeadfallTypes.h"

#include "Components/BoxComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Scene.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace DeadfallPowerCorePrivate
{
	// --- Balance ------------------------------------------------------------------------------

	constexpr float BaseCoreMaxHp = 1000.f;
	constexpr float ShieldUpgradeHpBonus = 250.f;
	constexpr float UnderAttackSeconds = 3.0f;

	// --- Presentation -------------------------------------------------------------------------

	constexpr float AmberHpRatio = 0.55f;
	constexpr float CrimsonHpRatio = 0.30f;

	constexpr float CoreLightIntensity = 6000.f; // candelas
	constexpr float CoreLightRadius = 1800.f;
	constexpr float DestroyedLightScale = 0.08f;

	/** Rotor speed at 100% HP, in degrees per second. */
	constexpr float RotorMaxYawSpeed = 140.f;

	constexpr float CrimsonPulseHz = 1.6f;
	constexpr float HitFlashDecayPerSecond = 3.5f;
	constexpr float ColorInterpSpeed = 5.f;

	/** The engine cylinder is 100 cm wide: 5.2 gives a 260 cm radius ring. */
	constexpr float RingBaseScale = 5.2f;
	constexpr float RingScalePerLevel = 0.12f;
	constexpr float RingThicknessScale = 0.02f;
	constexpr float RingHeight = 4.f;

	const FVector RotorLocation(0.f, 0.f, 165.f);
	const FVector LightLocation(0.f, 0.f, 220.f);
	const FVector ColliderExtent(135.f, 135.f, 160.f);
	const FVector ColliderLocation(0.f, 0.f, 160.f);

	// Placeholder layout, used only while the real art is missing (engine basic shapes are
	// 100 cm and centred on their pivot).
	const FVector PlaceholderBaseLocation(0.f, 0.f, 70.f);
	const FVector PlaceholderBaseScale(2.4f, 2.4f, 1.4f);
	const FVector PlaceholderRotorScale(1.7f, 0.45f, 0.45f);

	const FLinearColor CoreCyan(0.0f, 0.85f, 1.0f);
	const FLinearColor CoreAmber(1.0f, 0.62f, 0.08f);
	const FLinearColor CoreCrimson(1.0f, 0.05f, 0.08f);
	const FLinearColor PlaceholderBaseColor(0.05f, 0.06f, 0.075f);

	const FName TintParameterName(TEXT("Color"));

	bool IsEngineShape(const UStaticMesh* Mesh)
	{
		return Mesh != nullptr && Mesh->GetPathName().StartsWith(TEXT("/Engine/"));
	}
}

ADeadfallPowerCore::ADeadfallPowerCore()
{
	using namespace DeadfallPowerCorePrivate;

	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> RingMeshFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> TintMaterialFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	TintSourceMaterial = TintMaterialFinder.Succeeded() ? TintMaterialFinder.Object : nullptr;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	// The collider is the only thing that blocks: the meshes are purely visual, so swapping
	// placeholder shapes for real art never changes how the core plays.
	BaseMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BaseMesh"));
	BaseMesh->SetupAttachment(SceneRoot);
	BaseMesh->SetMobility(EComponentMobility::Movable);
	BaseMesh->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	BaseMesh->SetGenerateOverlapEvents(false);

	RotorMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("RotorMesh"));
	RotorMesh->SetupAttachment(SceneRoot);
	RotorMesh->SetMobility(EComponentMobility::Movable);
	RotorMesh->SetRelativeLocation(RotorLocation);
	RotorMesh->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	RotorMesh->SetGenerateOverlapEvents(false);

	ShieldRingMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ShieldRingMesh"));
	ShieldRingMesh->SetupAttachment(SceneRoot);
	ShieldRingMesh->SetMobility(EComponentMobility::Movable);
	ShieldRingMesh->SetRelativeLocation(FVector(0.f, 0.f, RingHeight));
	ShieldRingMesh->SetRelativeScale3D(FVector(RingBaseScale, RingBaseScale, RingThicknessScale));
	ShieldRingMesh->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	ShieldRingMesh->SetGenerateOverlapEvents(false);
	ShieldRingMesh->SetCastShadow(false);
	if (RingMeshFinder.Succeeded())
	{
		ShieldRingMesh->SetStaticMesh(RingMeshFinder.Object);
	}
	if (TintSourceMaterial)
	{
		ShieldRingMesh->SetMaterial(0, TintSourceMaterial);
	}

	// Movable, shadow-casting and fairly large so Lumen picks it up as a real-time bounce
	// source and the wet asphalt gets a soft, readable highlight instead of a pin-prick.
	CoreLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("CoreLight"));
	CoreLight->SetupAttachment(SceneRoot);
	CoreLight->SetMobility(EComponentMobility::Movable);
	CoreLight->SetRelativeLocation(LightLocation);
	CoreLight->IntensityUnits = ELightUnits::Candelas;
	CoreLight->Intensity = CoreLightIntensity;
	CoreLight->AttenuationRadius = CoreLightRadius;
	CoreLight->LightColor = CoreCyan.ToFColor(true);
	CoreLight->SourceRadius = 28.f;
	CoreLight->SoftSourceRadius = 60.f;
	CoreLight->IndirectLightingIntensity = 1.5f;
	CoreLight->VolumetricScatteringIntensity = 1.5f;
	CoreLight->CastShadows = true;

	CoreCollider = CreateDefaultSubobject<UBoxComponent>(TEXT("CoreCollider"));
	CoreCollider->SetupAttachment(SceneRoot);
	CoreCollider->InitBoxExtent(ColliderExtent);
	CoreCollider->SetRelativeLocation(ColliderLocation);
	CoreCollider->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	CoreCollider->SetGenerateOverlapEvents(false);

	DisplayColor = CoreCyan;
	LastTintColor = CoreCyan;
}

void ADeadfallPowerCore::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	// Runs for spawned cores and for cores placed in the editor (so the art shows up in the
	// viewport and MeshYawOffset can be tuned live). Content is resolved here rather than in
	// the constructor so the class default object never touches /Game content at module load.
	ApplyMeshes();
}

void ADeadfallPowerCore::BeginPlay()
{
	Super::BeginPlay();

	// Cores loaded from a saved level do not re-run OnConstruction at runtime.
	if (!bMeshesResolved)
	{
		ApplyMeshes();
	}

	CreateTintMaterials();
	UpdateVisuals(0.f, true);
}

void ADeadfallPowerCore::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Drop whatever the owner captured so nothing can call back into a dead object.
	OnCoreHitAlert = nullptr;
	OnCoreDestroyed = nullptr;

	Super::EndPlay(EndPlayReason);
}

void ADeadfallPowerCore::Tick(float DeltaSeconds)
{
	using namespace DeadfallPowerCorePrivate;

	Super::Tick(DeltaSeconds);

	if (CoreUnderAttackTimer > 0.f)
	{
		CoreUnderAttackTimer = FMath::Max(0.f, CoreUnderAttackTimer - DeltaSeconds);
	}

	if (HitFlash > 0.f)
	{
		HitFlash = FMath::Max(0.f, HitFlash - DeltaSeconds * HitFlashDecayPerSecond);
	}

	// The rotor winds down with the core: full speed at 100% HP, dead still at 0.
	RotorYaw = FMath::Fmod(RotorYaw + RotorMaxYawSpeed * GetHpRatio() * DeltaSeconds, 360.f);
	if (RotorMesh)
	{
		RotorMesh->SetRelativeRotation(FRotator(0.f, MeshYawOffset + RotorYaw, 0.f));
	}

	UpdateVisuals(DeltaSeconds, false);
}

// -------------------------------------------------------------------------------------------------
// Queries
// -------------------------------------------------------------------------------------------------

float ADeadfallPowerCore::GetHpRatio() const
{
	return CoreMaxHp > 0.f ? FMath::Clamp(CoreHp / CoreMaxHp, 0.f, 1.f) : 0.f;
}

FLinearColor ADeadfallPowerCore::GetStateColor() const
{
	using namespace DeadfallPowerCorePrivate;

	const float Ratio = GetHpRatio();
	if (Ratio < CrimsonHpRatio)
	{
		return CoreCrimson;
	}
	if (Ratio < AmberHpRatio)
	{
		return CoreAmber;
	}
	return CoreCyan;
}

// -------------------------------------------------------------------------------------------------
// Actions
// -------------------------------------------------------------------------------------------------

bool ADeadfallPowerCore::TakeCoreDamage(float Amount)
{
	using namespace DeadfallPowerCorePrivate;

	if (IsDestroyed())
	{
		return true;
	}

	if (Amount <= 0.f)
	{
		return false;
	}

	CoreHp = FMath::Max(0.f, CoreHp - Amount);
	CoreUnderAttackTimer = UnderAttackSeconds;
	HitFlash = 1.0f;

	const bool bDestroyedNow = IsDestroyed();

	if (OnCoreHitAlert)
	{
		OnCoreHitAlert();
	}

	if (bDestroyedNow)
	{
		UE_LOG(LogDeadfall, Log, TEXT("Power Core destroyed (shield level %d)."), CoreLevel);

		if (OnCoreDestroyed)
		{
			OnCoreDestroyed();
		}
	}

	// Re-read the state: a callback is allowed to call ResetCore.
	return IsDestroyed();
}

bool ADeadfallPowerCore::RepairCore(int32& InOutCredits, FString& OutMessage)
{
	if (IsDestroyed())
	{
		OutMessage = TEXT("POWER CORE OFFLINE");
		return false;
	}

	if (CoreHp >= CoreMaxHp)
	{
		OutMessage = TEXT("POWER CORE AT FULL INTEGRITY");
		return false;
	}

	if (InOutCredits < DeadfallConfig::CoreRepairCost)
	{
		OutMessage = FString::Printf(TEXT("INSUFFICIENT CREDITS - CORE REPAIR COSTS %d"), DeadfallConfig::CoreRepairCost);
		return false;
	}

	const float HpBefore = CoreHp;

	InOutCredits -= DeadfallConfig::CoreRepairCost;
	CoreHp = FMath::Min(CoreMaxHp, CoreHp + DeadfallConfig::CoreRepairAmount);

	OutMessage = FString::Printf(TEXT("POWER CORE REPAIRED  +%d HP"), FMath::RoundToInt(CoreHp - HpBefore));
	return true;
}

bool ADeadfallPowerCore::UpgradeCoreShield(int32& InOutCredits, FString& OutMessage)
{
	using namespace DeadfallPowerCorePrivate;

	if (IsDestroyed())
	{
		OutMessage = TEXT("POWER CORE OFFLINE");
		return false;
	}

	if (CoreLevel >= DeadfallConfig::CoreMaxLevel)
	{
		OutMessage = TEXT("CORE SHIELD AT MAX LEVEL");
		return false;
	}

	if (InOutCredits < DeadfallConfig::CoreUpgradeCost)
	{
		OutMessage = FString::Printf(TEXT("INSUFFICIENT CREDITS - SHIELD UPGRADE COSTS %d"), DeadfallConfig::CoreUpgradeCost);
		return false;
	}

	InOutCredits -= DeadfallConfig::CoreUpgradeCost;
	++CoreLevel;
	CoreMaxHp += ShieldUpgradeHpBonus;
	CoreHp = FMath::Min(CoreMaxHp, CoreHp + ShieldUpgradeHpBonus);

	OutMessage = FString::Printf(TEXT("CORE SHIELD UPGRADED TO LV %d  +%d MAX HP"), CoreLevel, FMath::RoundToInt(ShieldUpgradeHpBonus));
	return true;
}

void ADeadfallPowerCore::ResetCore()
{
	using namespace DeadfallPowerCorePrivate;

	CoreMaxHp = BaseCoreMaxHp;
	CoreHp = BaseCoreMaxHp;
	CoreLevel = 1;
	CoreUnderAttackTimer = 0.f;
	HitFlash = 0.f;
	PulseTime = 0.f;

	UpdateVisuals(0.f, true);
}

// -------------------------------------------------------------------------------------------------
// Presentation
// -------------------------------------------------------------------------------------------------

void ADeadfallPowerCore::ApplyMeshes()
{
	using namespace DeadfallPowerCorePrivate;

	bMeshesResolved = true;

	if (BaseMesh)
	{
		UStaticMesh* BaseAsset = DeadfallAssets::LoadStaticMesh(
			TEXT("/Game/Deadfall/Defenses/SM_PowerCore_Base"),
			DeadfallConfig::DefenseAssetFolder,
			TEXT("SM_PowerCore_Base"),
			TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));

		bBaseIsPlaceholder = IsEngineShape(BaseAsset);
		BaseMesh->SetStaticMesh(BaseAsset);
		BaseMesh->SetRelativeLocationAndRotation(
			bBaseIsPlaceholder ? PlaceholderBaseLocation : FVector::ZeroVector,
			FRotator(0.f, MeshYawOffset, 0.f));
		BaseMesh->SetRelativeScale3D(bBaseIsPlaceholder ? PlaceholderBaseScale : FVector::OneVector);
	}

	if (RotorMesh)
	{
		UStaticMesh* RotorAsset = DeadfallAssets::LoadStaticMesh(
			TEXT("/Game/Deadfall/Defenses/SM_PowerCore_Rotor"),
			DeadfallConfig::DefenseAssetFolder,
			TEXT("SM_PowerCore_Rotor"),
			TEXT("/Engine/BasicShapes/Cube.Cube"));

		bRotorIsPlaceholder = IsEngineShape(RotorAsset);
		RotorMesh->SetStaticMesh(RotorAsset);
		RotorMesh->SetRelativeLocationAndRotation(RotorLocation, FRotator(0.f, MeshYawOffset + RotorYaw, 0.f));
		RotorMesh->SetRelativeScale3D(bRotorIsPlaceholder ? PlaceholderRotorScale : FVector::OneVector);
	}

	if (ShieldRingMesh)
	{
		UMaterialInterface* Hologram = DeadfallAssets::LoadMaterial(TEXT("/Game/Deadfall/Materials/M_Hologram_Cyan"));

		bRingUsesHologram = Hologram != nullptr;
		if (Hologram)
		{
			ShieldRingMesh->SetMaterial(0, Hologram);
		}
		else if (TintSourceMaterial)
		{
			// Tinted cyan through a dynamic instance once the game starts (see CreateTintMaterials).
			ShieldRingMesh->SetMaterial(0, TintSourceMaterial);
		}
	}

	if (bBaseIsPlaceholder || bRotorIsPlaceholder)
	{
		UE_LOG(LogDeadfall, Verbose, TEXT("Power Core art missing - using placeholder shapes (base: %s, rotor: %s)."),
			bBaseIsPlaceholder ? TEXT("placeholder") : TEXT("ok"),
			bRotorIsPlaceholder ? TEXT("placeholder") : TEXT("ok"));
	}
}

UMaterialInstanceDynamic* ADeadfallPowerCore::MakeTintMaterial(UStaticMeshComponent* Component, const FLinearColor& Color)
{
	using namespace DeadfallPowerCorePrivate;

	if (Component == nullptr || TintSourceMaterial == nullptr)
	{
		return nullptr;
	}

	UMaterialInstanceDynamic* Tint = UMaterialInstanceDynamic::Create(TintSourceMaterial, this);
	if (Tint)
	{
		Tint->SetVectorParameterValue(TintParameterName, Color);
		Component->SetMaterial(0, Tint);
	}
	return Tint;
}

void ADeadfallPowerCore::CreateTintMaterials()
{
	using namespace DeadfallPowerCorePrivate;

	// Dynamic instances are only ever made at runtime, so they never end up saved into a level.
	// Real art keeps its own materials: only the fallback ring and placeholder shapes are tinted.
	ShieldRingTint = bRingUsesHologram ? nullptr : MakeTintMaterial(ShieldRingMesh, CoreCyan);
	RotorTint = bRotorIsPlaceholder ? MakeTintMaterial(RotorMesh, CoreCyan) : nullptr;
	BaseTint = bBaseIsPlaceholder ? MakeTintMaterial(BaseMesh, PlaceholderBaseColor) : nullptr;

	LastTintColor = CoreCyan;
}

void ADeadfallPowerCore::UpdateVisuals(float DeltaSeconds, bool bSnap)
{
	using namespace DeadfallPowerCorePrivate;

	const FLinearColor TargetColor = GetStateColor();
	DisplayColor = bSnap ? TargetColor : FMath::CInterpTo(DisplayColor, TargetColor, DeltaSeconds, ColorInterpSpeed);

	// --- Light ----------------------------------------------------------------------------------

	float IntensityScale = 1.f;
	if (IsDestroyed())
	{
		// Dead core: a faint, steady ember.
		IntensityScale = DestroyedLightScale;
		PulseTime = 0.f;
	}
	else if (GetHpRatio() < CrimsonHpRatio)
	{
		// Critical: slow alarm pulse.
		PulseTime = FMath::Fmod(PulseTime + DeltaSeconds, 1.f / CrimsonPulseHz);
		const float Pulse = 0.5f + 0.5f * FMath::Sin(PulseTime * CrimsonPulseHz * UE_TWO_PI);
		IntensityScale = FMath::Lerp(0.35f, 1.15f, Pulse);
	}
	else
	{
		PulseTime = 0.f;
	}

	// Every hit kicks the light brighter and whiter for a moment.
	IntensityScale += HitFlash * 0.75f;
	const FLinearColor LightColor = FMath::Lerp(DisplayColor, FLinearColor::White, HitFlash * 0.6f);

	if (CoreLight)
	{
		CoreLight->SetIntensity(CoreLightIntensity * IntensityScale);
		CoreLight->SetLightColor(LightColor, true);
	}

	// --- Shield ring ----------------------------------------------------------------------------

	if (ShieldRingMesh)
	{
		// The ring widens with each shield level.
		const float RingScale = RingBaseScale * (1.f + RingScalePerLevel * static_cast<float>(FMath::Max(0, CoreLevel - 1)));
		const FVector NewScale(RingScale, RingScale, RingThicknessScale);
		if (!ShieldRingMesh->GetRelativeScale3D().Equals(NewScale, 0.001f))
		{
			ShieldRingMesh->SetRelativeScale3D(NewScale);
		}
	}

	// --- Tints ----------------------------------------------------------------------------------

	if ((ShieldRingTint || RotorTint) && (bSnap || !LastTintColor.Equals(DisplayColor, 0.002f)))
	{
		LastTintColor = DisplayColor;

		if (ShieldRingTint)
		{
			ShieldRingTint->SetVectorParameterValue(TintParameterName, DisplayColor);
		}
		if (RotorTint)
		{
			RotorTint->SetVectorParameterValue(TintParameterName, DisplayColor);
		}
	}
}
