// DEADFALL UE5 - first-person tactical operator (the player pawn).

#include "DeadfallCharacter.h"

#include "Deadfall.h"
#include "DeadfallBuildPad.h"
#include "DeadfallDefense.h"
#include "DeadfallGameMode.h"
#include "DeadfallPowerCore.h"
#include "DeadfallSoundSynthesizer.h"
#include "DeadfallZombie.h"

#include "Camera/CameraComponent.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DeadfallVfx.h"
#include "Engine/EngineTypes.h"
#include "Engine/HitResult.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "UObject/ConstructorHelpers.h"

// Named (not anonymous) so nothing collides with other .cpp files in unity builds.
namespace DeadfallCharacterPrivate
{
	// ---- View -------------------------------------------------------------
	const float BaseFov = 74.f;
	const float BodycamFovBonus = 10.f;
	const float SprintFovBonus = 4.f;
	const float EyeHeightCm = 64.f;
	/** Eye height above the capsule centre while crouched. Stays below the crouched capsule top (56 cm). */
	const float CrouchEyeHeightCm = 40.f;
	const float CameraInterpSpeed = 12.f;
	const float DeathCameraDropCm = -95.f;
	const float AdsInterpSpeed = 14.f;

	// Relative to the camera (X forward, Y right, Z up).
	const FVector WeaponHipOffset(34.f, 18.f, -15.f);
	const FVector MuzzleLightOffset(85.f, 10.f, -6.f);
	const FVector FlashlightOffset(16.f, 14.f, -9.f);
	const FVector TracerLocalOffset(46.f, 0.f, 3.f);

	// ---- Look -------------------------------------------------------------
	/** Degrees per mouse axis unit at MouseSensitivity 1 (the classic engine yaw / pitch scale). */
	const float MouseDegreesPerUnit = 2.5f;
	const float AdsLookScale = 0.6f;
	const float RecoilApplySpeed = 28.f;

	// ---- Movement ---------------------------------------------------------
	const float WalkSpeed = 520.f;
	const float SprintSpeed = 790.f;
	const float AdsWalkSpeed = 300.f;
	const float CrouchSpeed = 250.f;
	const float CrouchedHalfHeightCm = 56.f;
	const float StaminaDrainPerSec = 20.f;
	const float StaminaRegenPerSec = 16.f;
	const float StaminaRegenDelay = 0.9f;
	const float StaminaRecoverThreshold = 25.f;
	const float FallRescueZ = -1500.f;

	// ---- Damage -----------------------------------------------------------
	const float ArmorAbsorbFactor = 0.65f;
	const int32 StartFrags = 2;

	// ---- Weapons ----------------------------------------------------------
	const float MuzzleFlashSeconds = 0.06f;
	const float MuzzleFlashCd = 360.f;
	const float MuzzleLightRadiusCm = 900.f;
	const float EquipSeconds = 0.28f;
	const float SemiBufferSeconds = 0.18f;
	const float BloomRecoveryDegPerSec = 5.f;
	const float MaxBloomDeg = 3.5f;
	const float HeadshotHeightFactor = 0.45f;
	const float DefaultZombieHalfHeightCm = 88.f;
	const int32 MaxCorpsePasses = 4;

	const FColor TracerColor(255, 225, 90);
	const FColor ImpactColor(255, 240, 190);
	const FColor BloodColor(200, 20, 20);

	// ---- Grenades ---------------------------------------------------------
	const float FragFuseSeconds = 1.6f;
	const float FragDamage = 260.f;
	const float FragRadiusCm = 650.f;
	/** Damage multiplier at the very edge of the blast radius. */
	const float FragEdgeDamageFactor = 0.4f;
	const float FragThrowSpeed = 1650.f;
	const float FragThrowLoft = 0.18f;
	const float FragThrowCooldown = 0.75f;
	const float FragCollisionRadiusCm = 7.f;
	const float FragRestitution = 0.35f;
	const float FragFriction = 0.7f;
	const float FragGravity = 980.f;
	const float FragVisualScale = 0.11f;
	const float BlastFlashCd = 4200.f;
	const float BlastFlashRadiusCm = 2200.f;
	const float BlastFlashSeconds = 0.4f;

	const FLinearColor BlastColor(1.f, 0.5f, 0.12f);
	const FLinearColor FragBodyColor(0.05f, 0.09f, 0.04f);
	const FColor FragTrailColor(255, 150, 50);
	const FColor BlastOuterColor(255, 110, 20);
	const FColor BlastInnerColor(255, 230, 90);

	// ---- Hover ------------------------------------------------------------
	const float HoverRangeCm = 1100.f;
	const float HoverMinDot = 0.76f;
	const float ArmoryRangeCm = 450.f;
	/** Heights (cm above the actor origin) sampled along a pad / the core, so aiming at any part of it counts. */
	const float PadHoverHeights[] = { 25.f, 95.f, 165.f };
	const float CoreHoverHeights[] = { 60.f, 140.f, 220.f };

	/**
	 * How well the aim ray lines up with a vertical column of sample points above Base.
	 * Returns -1 if every sample is out of range or off-axis, otherwise a score where higher is better
	 * (alignment first, with a small bonus for being closer).
	 */
	float ScoreHoverColumn(const FVector& Eye, const FVector& AimDir, const FVector& Base, const float* Heights, int32 NumHeights)
	{
		float Best = -1.f;
		for (int32 Index = 0; Index < NumHeights; ++Index)
		{
			const FVector ToPoint = Base + FVector(0.f, 0.f, Heights[Index]) - Eye;
			const float Dist = static_cast<float>(ToPoint.Size());
			if (Dist > HoverRangeCm)
			{
				continue;
			}

			const float Dot = Dist > 1.f ? static_cast<float>(FVector::DotProduct(AimDir, ToPoint / Dist)) : 1.f;
			if (Dot > HoverMinDot)
			{
				Best = FMath::Max(Best, Dot - 0.1f * (Dist / HoverRangeCm));
			}
		}
		return Best;
	}

	/** ADS field of view as a fraction of the hipfire field of view. */
	float GetAdsFovScale(EDeadfallWeaponId Id)
	{
		switch (Id)
		{
		case EDeadfallWeaponId::M9:   return 0.86f;
		case EDeadfallWeaponId::MP7:  return 0.82f;
		case EDeadfallWeaponId::MK18: return 0.76f;
		case EDeadfallWeaponId::M870: return 0.86f;
		case EDeadfallWeaponId::M249: return 0.78f;
		case EDeadfallWeaponId::M110: return 0.45f;
		default:                      return 0.8f;
		}
	}

	/**
	 * View-model pivot while aiming, relative to the camera (X forward, Y right, Z up).
	 * Z is minus the height of the sight / optic centre measured on each weapon mesh, so the sight line
	 * lands on the middle of the screen. Every sight sits on the mesh centre line, hence Y = 0.
	 */
	FVector GetWeaponAdsOffset(EDeadfallWeaponId Id)
	{
		switch (Id)
		{
		case EDeadfallWeaponId::M9:   return FVector(28.f, 0.f, -5.2f);  // Gun_Tritium centre Z = +5.2 cm
		case EDeadfallWeaponId::MP7:  return FVector(26.f, 0.f, -9.8f);  // Gun_Lens centre Z = +9.8 cm
		case EDeadfallWeaponId::MK18: return FVector(28.f, 0.f, -11.5f); // Gun_Lens centre Z = +11.5 cm
		case EDeadfallWeaponId::M870: return FVector(30.f, 0.f, -7.4f);  // Gun_Tritium centre Z = +7.4 cm
		case EDeadfallWeaponId::M249: return FVector(28.f, 0.f, -12.2f); // Gun_Lens centre Z = +12.2 cm
		case EDeadfallWeaponId::M110: return FVector(28.f, 0.f, -11.8f); // Gun_GlassDark scope centre Z = +11.8 cm
		default:                      return FVector(28.f, 0.f, -10.f);
		}
	}

	/** Muzzle flash brightness relative to the carbine. */
	float GetMuzzleFlashScale(EDeadfallWeaponId Id)
	{
		switch (Id)
		{
		case EDeadfallWeaponId::M9:   return 0.8f;
		case EDeadfallWeaponId::MP7:  return 0.85f;
		case EDeadfallWeaponId::M870: return 1.8f;
		case EDeadfallWeaponId::M249: return 1.2f;
		case EDeadfallWeaponId::M110: return 1.6f;
		default:                      return 1.f;
		}
	}

	/** Length in cm of the stand-in box shown while a weapon mesh has not been imported yet. */
	float GetPlaceholderLengthCm(EDeadfallWeaponId Id)
	{
		switch (Id)
		{
		case EDeadfallWeaponId::M9:   return 20.f;
		case EDeadfallWeaponId::MP7:  return 36.f;
		case EDeadfallWeaponId::MK18: return 55.f;
		case EDeadfallWeaponId::M870: return 70.f;
		case EDeadfallWeaponId::M249: return 76.f;
		case EDeadfallWeaponId::M110: return 82.f;
		default:                      return 50.f;
		}
	}

	bool IsEnginePlaceholder(const UStaticMesh* Mesh)
	{
		return Mesh && Mesh->GetPathName().StartsWith(TEXT("/Engine/"));
	}
}

// ============================================================================
// Construction
// ============================================================================

ADeadfallCharacter::ADeadfallCharacter()
{
	using namespace DeadfallCharacterPrivate;

	PrimaryActorTick.bCanEverTick = true;

	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = true;
	bUseControllerRotationRoll = false;

	GetCapsuleComponent()->InitCapsuleSize(36.f, 88.f);

	// First person only: the inherited body mesh stays empty.
	if (USkeletalMeshComponent* BodyMesh = GetMesh())
	{
		BodyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		BodyMesh->SetCastShadow(false);
	}

	if (UCharacterMovementComponent* Move = GetCharacterMovement())
	{
		Move->MaxWalkSpeed = WalkSpeed;
		Move->MaxWalkSpeedCrouched = CrouchSpeed;
		Move->MaxAcceleration = 3200.f;
		Move->BrakingDecelerationWalking = 2400.f;
		Move->GroundFriction = 8.f;
		Move->JumpZVelocity = 430.f;
		Move->AirControl = 0.35f;
		Move->bOrientRotationToMovement = false;
		Move->bCanWalkOffLedgesWhenCrouching = true;
		Move->SetCrouchedHalfHeight(CrouchedHalfHeightCm);
		Move->GetNavAgentPropertiesRef().bCanCrouch = true;
	}

	// ---- Camera -----------------------------------------------------------
	FirstPersonCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FirstPersonCamera"));
	FirstPersonCamera->SetupAttachment(GetCapsuleComponent());
	FirstPersonCamera->SetRelativeLocation(FVector(0.f, 0.f, EyeHeightCm));
	FirstPersonCamera->bUsePawnControlRotation = true;
	FirstPersonCamera->SetFieldOfView(BaseFov);

	// ---- View model -------------------------------------------------------
	WeaponPivot = CreateDefaultSubobject<USceneComponent>(TEXT("WeaponPivot"));
	WeaponPivot->SetupAttachment(FirstPersonCamera);
	WeaponPivot->SetRelativeLocation(WeaponHipOffset);

	WeaponMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WeaponMesh"));
	WeaponMesh->SetupAttachment(WeaponPivot);
	WeaponMesh->SetMobility(EComponentMobility::Movable);
	WeaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	WeaponMesh->SetGenerateOverlapEvents(false);
	WeaponMesh->SetCanEverAffectNavigation(false);
	WeaponMesh->SetCastShadow(false);

	// ---- Muzzle flash -----------------------------------------------------
	MuzzleLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("MuzzleLight"));
	MuzzleLight->SetupAttachment(FirstPersonCamera);
	MuzzleLight->SetRelativeLocation(MuzzleLightOffset);
	MuzzleLight->SetMobility(EComponentMobility::Movable);
	MuzzleLight->IntensityUnits = ELightUnits::Candelas;
	MuzzleLight->Intensity = 0.f;
	MuzzleLight->AttenuationRadius = MuzzleLightRadiusCm;
	MuzzleLight->LightColor = FColor(255, 172, 72); // warm amber
	MuzzleLight->CastShadows = false;
	MuzzleLight->SetVisibility(false);

	// ---- Flashlight -------------------------------------------------------
	Flashlight = CreateDefaultSubobject<USpotLightComponent>(TEXT("Flashlight"));
	Flashlight->SetupAttachment(FirstPersonCamera);
	Flashlight->SetRelativeLocation(FlashlightOffset);
	Flashlight->SetMobility(EComponentMobility::Movable);
	// Unitless on purpose: 18000 is tuned on the classic engine intensity scale, not in candelas.
	Flashlight->IntensityUnits = ELightUnits::Unitless;
	Flashlight->Intensity = 18000.f;
	Flashlight->AttenuationRadius = 4500.f;
	Flashlight->InnerConeAngle = 14.f;
	Flashlight->OuterConeAngle = 28.f;
	Flashlight->LightColor = FColor(255, 236, 205); // warm LED
	Flashlight->VolumetricScatteringIntensity = 2.2f;
	Flashlight->CastShadows = true;
	Flashlight->SetVisibility(false);

	// ---- Bodycam grade ----------------------------------------------------
	BodycamPP = CreateDefaultSubobject<UPostProcessComponent>(TEXT("BodycamPP"));
	BodycamPP->SetupAttachment(GetCapsuleComponent());
	BodycamPP->bUnbound = true;
	BodycamPP->BlendWeight = 0.f;
	{
		FPostProcessSettings& PP = BodycamPP->Settings;

		// Cooler CMOS cast. A white point below the 6500 K default pushes the image toward blue.
		PP.bOverride_WhiteTemp = true;
		PP.WhiteTemp = 5600.f;
		PP.bOverride_ColorGain = true;
		PP.ColorGain = FVector4(0.95f, 1.0f, 1.07f, 1.0f);

		PP.bOverride_ColorSaturation = true;
		PP.ColorSaturation = FVector4(0.72f, 0.72f, 0.72f, 1.0f);
		PP.bOverride_ColorContrast = true;
		PP.ColorContrast = FVector4(1.08f, 1.08f, 1.08f, 1.0f);

		PP.bOverride_FilmGrainIntensity = true;
		PP.FilmGrainIntensity = 0.32f;

		PP.bOverride_VignetteIntensity = true;
		PP.VignetteIntensity = 0.58f;

		PP.bOverride_SceneFringeIntensity = true;
		PP.SceneFringeIntensity = 1.8f;
		PP.bOverride_ChromaticAberrationStartOffset = true;
		PP.ChromaticAberrationStartOffset = 0.2f;
	}

	// ---- Engine content (hard references so it is always cooked) ----------
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereFinder.Succeeded())
	{
		GrenadeMesh = SphereFinder.Object;
	}
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ShapeMaterialFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (ShapeMaterialFinder.Succeeded())
	{
		ShapeMaterial = ShapeMaterialFinder.Object;
	}

	// The loadout is valid from construction on, so the HUD and the armory can read it at any time.
	ResetLoadout();
}

void ADeadfallCharacter::BeginPlay()
{
	Super::BeginPlay();

	RefreshWeaponMesh();
	SetFlashlight(bFlashlightOn);
	SetBodycamMode(bBodycamMode);
}

void ADeadfallCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ClearTransientEffects();

	Super::EndPlay(EndPlayReason);
}

// ============================================================================
// Input
// ============================================================================

void ADeadfallCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	if (!PlayerInputComponent)
	{
		return;
	}

	// Direct key bindings: no input assets and no project input mappings are needed.
	// WASD and sprint are polled in Tick (see UpdateMovement).

	// Combat.
	PlayerInputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &ADeadfallCharacter::OnFirePressed);
	PlayerInputComponent->BindKey(EKeys::LeftMouseButton, IE_Released, this, &ADeadfallCharacter::OnFireReleased);
	PlayerInputComponent->BindKey(EKeys::RightMouseButton, IE_Pressed, this, &ADeadfallCharacter::OnAdsPressed);
	PlayerInputComponent->BindKey(EKeys::RightMouseButton, IE_Released, this, &ADeadfallCharacter::OnAdsReleased);

	PlayerInputComponent->BindAxisKey(EKeys::MouseX, this, &ADeadfallCharacter::OnLookYaw);
	PlayerInputComponent->BindAxisKey(EKeys::MouseY, this, &ADeadfallCharacter::OnLookPitch);

	PlayerInputComponent->BindKey(EKeys::R, IE_Pressed, this, &ADeadfallCharacter::OnReloadPressed);
	PlayerInputComponent->BindKey(EKeys::F, IE_Pressed, this, &ADeadfallCharacter::OnFlashlightPressed);
	PlayerInputComponent->BindKey(EKeys::G, IE_Pressed, this, &ADeadfallCharacter::OnGrenadePressed);

	// Weapons.
	PlayerInputComponent->BindKey(EKeys::One, IE_Pressed, this, &ADeadfallCharacter::OnWeaponSlot1);
	PlayerInputComponent->BindKey(EKeys::Two, IE_Pressed, this, &ADeadfallCharacter::OnWeaponSlot2);
	PlayerInputComponent->BindKey(EKeys::Three, IE_Pressed, this, &ADeadfallCharacter::OnWeaponSlot3);
	PlayerInputComponent->BindKey(EKeys::Four, IE_Pressed, this, &ADeadfallCharacter::OnWeaponSlot4);
	PlayerInputComponent->BindKey(EKeys::Five, IE_Pressed, this, &ADeadfallCharacter::OnWeaponSlot5);
	PlayerInputComponent->BindKey(EKeys::Six, IE_Pressed, this, &ADeadfallCharacter::OnWeaponSlot6);
	PlayerInputComponent->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &ADeadfallCharacter::OnWeaponPrev);
	PlayerInputComponent->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &ADeadfallCharacter::OnWeaponNext);

	// Tower defense.
	PlayerInputComponent->BindKey(EKeys::E, IE_Pressed, this, &ADeadfallCharacter::OnInteractPressed);
	PlayerInputComponent->BindKey(EKeys::X, IE_Pressed, this, &ADeadfallCharacter::OnCycleBlueprintPressed);
	PlayerInputComponent->BindKey(EKeys::H, IE_Pressed, this, &ADeadfallCharacter::OnRepairPressed);
	PlayerInputComponent->BindKey(EKeys::V, IE_Pressed, this, &ADeadfallCharacter::OnSellPressed);

	// Flow.
	PlayerInputComponent->BindKey(EKeys::Tab, IE_Pressed, this, &ADeadfallCharacter::OnMenuPressed);
	PlayerInputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &ADeadfallCharacter::OnEscapePressed);
	PlayerInputComponent->BindKey(EKeys::Enter, IE_Pressed, this, &ADeadfallCharacter::OnSkipPrepPressed);
	PlayerInputComponent->BindKey(EKeys::B, IE_Pressed, this, &ADeadfallCharacter::OnOpticsPressed);

	// Stance.
	PlayerInputComponent->BindKey(EKeys::SpaceBar, IE_Pressed, this, &ADeadfallCharacter::OnJumpPressed);
	PlayerInputComponent->BindKey(EKeys::SpaceBar, IE_Released, this, &ADeadfallCharacter::OnJumpReleased);
	PlayerInputComponent->BindKey(EKeys::LeftControl, IE_Pressed, this, &ADeadfallCharacter::OnCrouchPressed);
	PlayerInputComponent->BindKey(EKeys::LeftControl, IE_Released, this, &ADeadfallCharacter::OnCrouchReleased);
	PlayerInputComponent->BindKey(EKeys::C, IE_Pressed, this, &ADeadfallCharacter::OnCrouchPressed);
	PlayerInputComponent->BindKey(EKeys::C, IE_Released, this, &ADeadfallCharacter::OnCrouchReleased);
}

void ADeadfallCharacter::OnFirePressed()
{
	using namespace DeadfallCharacterPrivate;

	if (IsGameplayBlocked())
	{
		return;
	}
	bFireHeld = true;
	bDryFireNotified = false;
	SemiShotBuffer = SemiBufferSeconds;
}

void ADeadfallCharacter::OnFireReleased()
{
	bFireHeld = false;
}

void ADeadfallCharacter::OnAdsPressed()
{
	if (!IsGameplayBlocked())
	{
		bAdsHeld = true;
	}
}

void ADeadfallCharacter::OnAdsReleased()
{
	bAdsHeld = false;
}

void ADeadfallCharacter::OnLookYaw(float Value)
{
	using namespace DeadfallCharacterPrivate;

	if (Value == 0.f || IsGameplayBlocked())
	{
		return;
	}
	AddLookDegrees(Value * MouseDegreesPerUnit * MouseSensitivity * (bIsAds ? AdsLookScale : 1.f), 0.f);
}

void ADeadfallCharacter::OnLookPitch(float Value)
{
	using namespace DeadfallCharacterPrivate;

	if (Value == 0.f || IsGameplayBlocked())
	{
		return;
	}
	// MouseY is positive when the mouse moves away from the player, which looks up.
	AddLookDegrees(0.f, Value * MouseDegreesPerUnit * MouseSensitivity * (bIsAds ? AdsLookScale : 1.f));
}

void ADeadfallCharacter::OnReloadPressed()
{
	ADeadfallGameMode* GM = GetDeadfallGameMode();
	if (GM && (bIsDead || GM->GetGamePhase() == EDeadfallGamePhase::GameOver))
	{
		GM->RestartRun();
		return;
	}

	if (!IsGameplayBlocked())
	{
		StartReload();
	}
}

void ADeadfallCharacter::OnFlashlightPressed()
{
	if (!IsGameplayBlocked())
	{
		SetFlashlight(!bFlashlightOn);
	}
}

void ADeadfallCharacter::OnGrenadePressed()
{
	if (IsGameplayBlocked() || GrenadeCooldown > 0.f)
	{
		return;
	}

	if (FragCount <= 0)
	{
		if (ADeadfallGameMode* GM = GetDeadfallGameMode())
		{
			GM->ShowToast(FString(TEXT("NO FRAG GRENADES - RESTOCK AT THE ARMORY")), true);
		}
		return;
	}

	ThrowGrenade();
}

void ADeadfallCharacter::OnWeaponSlot1() { HandleWeaponSlot(0); }
void ADeadfallCharacter::OnWeaponSlot2() { HandleWeaponSlot(1); }
void ADeadfallCharacter::OnWeaponSlot3() { HandleWeaponSlot(2); }
void ADeadfallCharacter::OnWeaponSlot4() { HandleWeaponSlot(3); }
void ADeadfallCharacter::OnWeaponSlot5() { HandleWeaponSlot(4); }
void ADeadfallCharacter::OnWeaponSlot6() { HandleWeaponSlot(5); }

void ADeadfallCharacter::OnWeaponNext()
{
	if (!IsGameplayBlocked())
	{
		CycleWeapon(1);
	}
}

void ADeadfallCharacter::OnWeaponPrev()
{
	if (!IsGameplayBlocked())
	{
		CycleWeapon(-1);
	}
}

void ADeadfallCharacter::OnInteractPressed()
{
	ADeadfallGameMode* GM = GetDeadfallGameMode();
	if (!GM || IsGameplayBlocked())
	{
		return;
	}

	switch (CurrentHover.Kind)
	{
	case EDeadfallHoverKind::EmptyPad:
		GM->PlaceDefenseOnPad(CurrentHover.PadIndex, GM->GetSelectedBlueprint());
		break;

	case EDeadfallHoverKind::Defense:
		GM->UpgradeDefenseOnPad(CurrentHover.PadIndex);
		break;

	case EDeadfallHoverKind::Armory:
		GM->ToggleCommandMenu(0);
		break;

	case EDeadfallHoverKind::PowerCore:
		// Repairs spend credits, so they stay on their own key.
		GM->ShowToast(FString(TEXT("POWER CORE - PRESS [H] TO REPAIR")), false);
		break;

	default:
		break;
	}
}

void ADeadfallCharacter::OnCycleBlueprintPressed()
{
	ADeadfallGameMode* GM = GetDeadfallGameMode();
	if (GM && !bIsDead && GM->GetGamePhase() != EDeadfallGamePhase::GameOver)
	{
		GM->CycleBlueprint(1);
	}
}

void ADeadfallCharacter::OnRepairPressed()
{
	ADeadfallGameMode* GM = GetDeadfallGameMode();
	if (!GM || IsGameplayBlocked())
	{
		return;
	}

	// An aimed defense comes first. Otherwise the key patches up the power core, from anywhere.
	if (CurrentHover.Kind == EDeadfallHoverKind::Defense)
	{
		GM->RepairDefenseOnPad(CurrentHover.PadIndex);
		return;
	}

	const ADeadfallPowerCore* Core = GM->GetPowerCore();
	const bool bCoreDamaged = IsValid(Core) && Core->CoreHp < Core->CoreMaxHp;
	if (bCoreDamaged || CurrentHover.Kind == EDeadfallHoverKind::PowerCore)
	{
		GM->RepairCore();
	}
	else
	{
		GM->ShowToast(FString(TEXT("NOTHING TO REPAIR")), false);
	}
}

void ADeadfallCharacter::OnSellPressed()
{
	ADeadfallGameMode* GM = GetDeadfallGameMode();
	if (GM && !IsGameplayBlocked() && CurrentHover.Kind == EDeadfallHoverKind::Defense)
	{
		GM->SellDefenseOnPad(CurrentHover.PadIndex);
	}
}

void ADeadfallCharacter::OnMenuPressed()
{
	if (ADeadfallGameMode* GM = GetDeadfallGameMode())
	{
		GM->ToggleCommandMenu(-1);
	}
}

void ADeadfallCharacter::OnEscapePressed()
{
	ADeadfallGameMode* GM = GetDeadfallGameMode();
	if (GM && GM->IsCommandMenuOpen())
	{
		GM->ToggleCommandMenu(-1);
	}
}

void ADeadfallCharacter::OnSkipPrepPressed()
{
	if (ADeadfallGameMode* GM = GetDeadfallGameMode())
	{
		GM->SkipPrepPhase();
	}
}

void ADeadfallCharacter::OnOpticsPressed()
{
	SetBodycamMode(!bBodycamMode);

	if (ADeadfallGameMode* GM = GetDeadfallGameMode())
	{
		GM->ShowToast(FString(bBodycamMode ? TEXT("OPTICS: BODYCAM") : TEXT("OPTICS: CINEMA")), false);
	}
}

void ADeadfallCharacter::OnJumpPressed()
{
	if (IsGameplayBlocked())
	{
		return;
	}

	// Standing up comes first: a crouched character cannot jump.
	if (bIsCrouched)
	{
		UnCrouch();
	}
	else
	{
		Jump();
	}
}

void ADeadfallCharacter::OnJumpReleased()
{
	StopJumping();
}

void ADeadfallCharacter::OnCrouchPressed()
{
	if (!IsGameplayBlocked())
	{
		Crouch();
	}
}

void ADeadfallCharacter::OnCrouchReleased()
{
	UnCrouch();
}

// ============================================================================
// Tick
// ============================================================================

void ADeadfallCharacter::Tick(float DeltaSeconds)
{
	using namespace DeadfallCharacterPrivate;

	Super::Tick(DeltaSeconds);

	ADeadfallGameMode* GM = GetDeadfallGameMode();
	APlayerController* PC = Cast<APlayerController>(GetController());

	const bool bCanAct = PC != nullptr && !IsGameplayBlocked();
	if (bCanAct && PC)
	{
		// The mouse buttons are polled every frame, like WASD: the held state can never get stuck when a
		// press or release event is dropped (PIE focus changes, the command menu closing mid-click).
		bAdsHeld = PC->IsInputKeyDown(EKeys::RightMouseButton);

		const bool bPolledFire = PC->IsInputKeyDown(EKeys::LeftMouseButton);
		bFireHeld = bPolledFire;
		if (bPolledFire && !bPrevPolledFireDown)
		{
			// Press edge: queue a semi-auto shot even if the BindKey press event never arrived.
			// OnFirePressed does the same, which also covers taps shorter than one frame.
			bDryFireNotified = false;
			SemiShotBuffer = SemiBufferSeconds;
		}
		bPrevPolledFireDown = bPolledFire;

		static bool bLoggedAdsOnce = false;
		if (bAdsHeld && !bLoggedAdsOnce)
		{
			bLoggedAdsOnce = true;
			UE_LOG(LogDeadfall, Log, TEXT("ADeadfallCharacter: first ADS with %s - AdsOffset=(%s) FovScale=%.2f"),
				*GetCurrentWeaponConfig().Name.ToString(),
				*GetWeaponAdsOffset(CurrentWeaponId).ToString(),
				GetAdsFovScale(CurrentWeaponId));
		}
	}
	else
	{
		// Never keep firing or aiming behind a menu or a game-over screen.
		// Track the physical button state so closing the menu mid-click does not fire a stray shot.
		bFireHeld = false;
		bAdsHeld = false;
		bPrevPolledFireDown = PC != nullptr && PC->IsInputKeyDown(EKeys::LeftMouseButton);
		SemiShotBuffer = 0.f;
	}

	UpdateMovement(DeltaSeconds, PC, bCanAct);
	UpdateWeapon(DeltaSeconds, bCanAct);
	UpdateRecoil(DeltaSeconds);
	UpdateViewModel(DeltaSeconds);
	UpdateHover(GM, bCanAct);
	UpdateGrenades(DeltaSeconds);
	UpdateBlastFlashes(DeltaSeconds);
}

void ADeadfallCharacter::UpdateMovement(float DeltaSeconds, APlayerController* PC, bool bCanAct)
{
	using namespace DeadfallCharacterPrivate;

	UCharacterMovementComponent* Move = GetCharacterMovement();
	if (!Move)
	{
		return;
	}

	// Keys are polled every frame, so movement never depends on key-repeat or event ordering.
	float Forward = 0.f;
	float Right = 0.f;
	bool bSprintKey = false;
	if (bCanAct && PC)
	{
		Forward = (PC->IsInputKeyDown(EKeys::W) ? 1.f : 0.f) - (PC->IsInputKeyDown(EKeys::S) ? 1.f : 0.f);
		Right = (PC->IsInputKeyDown(EKeys::D) ? 1.f : 0.f) - (PC->IsInputKeyDown(EKeys::A) ? 1.f : 0.f);
		bSprintKey = PC->IsInputKeyDown(EKeys::LeftShift);
	}

	// Sprint: forward only, and never while aiming, shooting or crouching.
	const bool bShooting = bFireHeld || SemiShotBuffer > 0.f;
	const bool bWantsSprint = bSprintKey && Forward > 0.f && !bIsCrouched && !bAdsHeld && !bShooting;
	bIsSprinting = bWantsSprint && !bStaminaExhausted && Stamina > 0.f && Move->IsMovingOnGround();

	if (bIsSprinting)
	{
		Stamina = FMath::Max(0.f, Stamina - StaminaDrainPerSec * DeltaSeconds);
		StaminaRegenTimer = StaminaRegenDelay;
		if (Stamina <= 0.f)
		{
			bStaminaExhausted = true;
			bIsSprinting = false;
		}
	}
	else
	{
		StaminaRegenTimer = FMath::Max(0.f, StaminaRegenTimer - DeltaSeconds);
		if (StaminaRegenTimer <= 0.f)
		{
			Stamina = FMath::Min(MaxStamina, Stamina + StaminaRegenPerSec * DeltaSeconds);
		}
		if (Stamina >= StaminaRecoverThreshold)
		{
			bStaminaExhausted = false;
		}
	}

	Move->MaxWalkSpeed = bIsSprinting ? SprintSpeed : (bAdsHeld ? AdsWalkSpeed : WalkSpeed);

	if (Forward != 0.f || Right != 0.f)
	{
		const FRotator YawRotation(0.f, GetAimRotation().Yaw, 0.f);
		const FRotationMatrix YawMatrix(YawRotation);
		const FVector Direction = (YawMatrix.GetUnitAxis(EAxis::X) * Forward + YawMatrix.GetUnitAxis(EAxis::Y) * Right).GetSafeNormal();
		AddMovementInput(Direction, 1.f);
	}

	// Safety nets: stay inside the arena, and never fall out of the world.
	FVector Location = GetActorLocation();
	const double Limit = static_cast<double>(DeadfallConfig::ArenaLimitCm);
	if (Location.Z < static_cast<double>(FallRescueZ))
	{
		Move->StopMovementImmediately();
		SetActorLocation(DeadfallConfig::PlayerSpawn, false, nullptr, ETeleportType::TeleportPhysics);
	}
	else if (FMath::Abs(Location.X) > Limit || FMath::Abs(Location.Y) > Limit)
	{
		Location.X = FMath::Clamp(Location.X, -Limit, Limit);
		Location.Y = FMath::Clamp(Location.Y, -Limit, Limit);
		SetActorLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
	}
}

void ADeadfallCharacter::UpdateWeapon(float DeltaSeconds, bool bCanAct)
{
	using namespace DeadfallCharacterPrivate;

	const FDeadfallWeaponConfig& Cfg = GetCurrentWeaponConfig();

	// Keeping at most one frame of overshoot lets high fire rates hold their RPM at low frame rates.
	FireCooldown = FMath::Max(FireCooldown - DeltaSeconds, -DeltaSeconds);
	EquipTimer = FMath::Max(0.f, EquipTimer - DeltaSeconds);
	GrenadeCooldown = FMath::Max(0.f, GrenadeCooldown - DeltaSeconds);
	SemiShotBuffer = FMath::Max(0.f, SemiShotBuffer - DeltaSeconds);

	// ---- Reload -----------------------------------------------------------
	if (bIsReloading)
	{
		ReloadElapsed += DeltaSeconds;
		ReloadProgress = FMath::Clamp(ReloadElapsed / FMath::Max(Cfg.ReloadTime, 0.05f), 0.f, 1.f);
		if (ReloadProgress >= 1.f)
		{
			FinishReload();
		}
	}

	bIsAds = bCanAct && bAdsHeld && !bIsReloading && !bIsSprinting && EquipTimer <= 0.f;

	// ---- Spread -----------------------------------------------------------
	const UCharacterMovementComponent* Move = GetCharacterMovement();
	const bool bAirborne = Move && Move->IsFalling();
	const float MoveAlpha = FMath::Clamp(static_cast<float>(GetVelocity().Size2D()) / WalkSpeed, 0.f, 1.5f);

	float BaseSpread = Cfg.SpreadDeg;
	if (bIsAds)
	{
		// Buckshot stays a wide pattern even down the sights.
		BaseSpread *= Cfg.Pellets > 1 ? 0.8f : 0.35f;
	}
	else if (bIsCrouched)
	{
		BaseSpread *= 0.8f;
	}
	BaseSpread += MoveAlpha * (bIsAds ? 0.25f : 0.9f);
	if (bAirborne)
	{
		BaseSpread += 1.5f;
	}

	SpreadBloom = FMath::Max(0.f, SpreadBloom - BloomRecoveryDegPerSec * DeltaSeconds);
	CurrentSpreadDeg = BaseSpread + SpreadBloom;

	// ---- Trigger ----------------------------------------------------------
	const bool bTrigger = Cfg.bFullAuto ? bFireHeld : (SemiShotBuffer > 0.f);
	if (!bCanAct || !bTrigger || bIsReloading || EquipTimer > 0.f || FireCooldown > 0.f)
	{
		return;
	}

	if (GetAmmoInMag() > 0)
	{
		FireShot(Cfg);
		return;
	}

	// Empty magazine: reload if possible, otherwise complain once per trigger pull.
	SemiShotBuffer = 0.f;
	if (!StartReload() && !bDryFireNotified)
	{
		bDryFireNotified = true;
		if (ADeadfallGameMode* GM = GetDeadfallGameMode())
		{
			GM->ShowToast(FString(TEXT("OUT OF AMMO - RESUPPLY AT THE ARMORY")), true);
		}
	}
}

void ADeadfallCharacter::UpdateRecoil(float DeltaSeconds)
{
	using namespace DeadfallCharacterPrivate;

	if (FMath::IsNearlyZero(PendingRecoilPitch) && FMath::IsNearlyZero(PendingRecoilYaw))
	{
		return;
	}

	// The kick is fed in over a few frames, so it reads as a punch instead of a teleport.
	float Alpha = FMath::Clamp(DeltaSeconds * RecoilApplySpeed, 0.f, 1.f);
	if (FMath::Abs(PendingRecoilPitch) < 0.02f && FMath::Abs(PendingRecoilYaw) < 0.02f)
	{
		Alpha = 1.f;
	}

	AddLookDegrees(PendingRecoilYaw * Alpha, PendingRecoilPitch * Alpha);
	PendingRecoilPitch *= (1.f - Alpha);
	PendingRecoilYaw *= (1.f - Alpha);
}

void ADeadfallCharacter::UpdateViewModel(float DeltaSeconds)
{
	using namespace DeadfallCharacterPrivate;

	const UCharacterMovementComponent* Move = GetCharacterMovement();
	const bool bGrounded = Move && Move->IsMovingOnGround();
	const float Speed2D = static_cast<float>(GetVelocity().Size2D());
	const float MoveAlpha = bGrounded ? FMath::Clamp(Speed2D / WalkSpeed, 0.f, 1.5f) : 0.f;

	AdsAlpha = FMath::FInterpTo(AdsAlpha, bIsAds ? 1.f : 0.f, DeltaSeconds, AdsInterpSpeed);
	SprintAlpha = FMath::FInterpTo(SprintAlpha, bIsSprinting ? 1.f : 0.f, DeltaSeconds, 9.f);
	WeaponKick = FMath::FInterpTo(WeaponKick, 0.f, DeltaSeconds, 13.f);

	// ---- Camera -----------------------------------------------------------
	CrouchCameraOffset = FMath::FInterpTo(CrouchCameraOffset, 0.f, DeltaSeconds, CameraInterpSpeed);
	DeathCameraDrop = FMath::FInterpTo(DeathCameraDrop, bIsDead ? DeathCameraDropCm : 0.f, DeltaSeconds, 4.f);
	const float EyeZ = bIsCrouched ? CrouchEyeHeightCm : EyeHeightCm;
	FirstPersonCamera->SetRelativeLocation(FVector(0.f, 0.f, EyeZ + CrouchCameraOffset + DeathCameraDrop));

	const float HipFov = BaseFov + (bBodycamMode ? BodycamFovBonus : 0.f) + SprintFovBonus * SprintAlpha;
	const float AdsFov = HipFov * GetAdsFovScale(CurrentWeaponId);
	FirstPersonCamera->SetFieldOfView(FMath::Lerp(HipFov, AdsFov, AdsAlpha));

	// ---- Weapon -----------------------------------------------------------
	BobTime += DeltaSeconds * Speed2D * 0.022f;
	if (BobTime > 1000.f)
	{
		BobTime -= 1000.f;
	}
	const float BobAmp = 1.1f * MoveAlpha * (1.f - 0.85f * AdsAlpha);
	const float Breath = FMath::Sin(static_cast<float>(GetWorld()->GetTimeSeconds()) * 1.6f) * 0.25f * (1.f - 0.7f * AdsAlpha);

	const float ReloadAlpha = bIsReloading ? FMath::Sin(UE_PI * ReloadProgress) : 0.f;
	const float EquipAlpha = FMath::Clamp(EquipTimer / EquipSeconds, 0.f, 1.f);

	FVector PivotLocation = FMath::Lerp(WeaponHipOffset, GetWeaponAdsOffset(CurrentWeaponId), AdsAlpha);
	PivotLocation += FVector(-6.f * WeaponKick, 0.f, 0.8f * WeaponKick);
	PivotLocation += FVector(0.f, FMath::Sin(BobTime) * BobAmp, FMath::Cos(BobTime * 2.f) * BobAmp * 0.5f + Breath);
	PivotLocation += FVector(-3.f, 2.f, -13.f) * ReloadAlpha;
	PivotLocation += FVector(0.f, 0.f, -18.f) * EquipAlpha;
	PivotLocation += FVector(-3.f, -5.f, -5.f) * SprintAlpha;

	const FRotator PivotRotation(
		3.5f * WeaponKick - 22.f * ReloadAlpha - 30.f * EquipAlpha - 10.f * SprintAlpha,
		-24.f * SprintAlpha,
		18.f * ReloadAlpha);

	WeaponPivot->SetRelativeLocationAndRotation(PivotLocation, PivotRotation);

	// The M110 scope glass is opaque, so the rifle is hidden once the eye is in the scope and the HUD
	// draws the scope picture instead (ADeadfallHUD uses the same 0.62 threshold).
	const bool bHideForScope = (CurrentWeaponId == EDeadfallWeaponId::M110 && AdsAlpha > 0.62f);
	WeaponMesh->SetVisibility(!bIsDead && !bHideForScope);

	// ---- Muzzle flash decay -----------------------------------------------
	if (MuzzleFlashRemaining > 0.f)
	{
		MuzzleFlashRemaining -= DeltaSeconds;
		if (MuzzleFlashRemaining <= 0.f)
		{
			MuzzleFlashRemaining = 0.f;
			MuzzleLight->SetIntensity(0.f);
			MuzzleLight->SetVisibility(false);
		}
		else
		{
			MuzzleLight->SetIntensity(MuzzleFlashPeak * (MuzzleFlashRemaining / MuzzleFlashSeconds));
		}
	}
}

void ADeadfallCharacter::UpdateHover(ADeadfallGameMode* GM, bool bCanAct)
{
	using namespace DeadfallCharacterPrivate;

	FDeadfallHoverInfo NewHover;

	if (!GM)
	{
		CurrentHover = NewHover;
		return;
	}

	const int32 Credits = GM->GetCredits();
	const EDeadfallDefenseType Selected = GM->GetSelectedBlueprint();
	const FDeadfallDefenseConfig& SelectedCfg = DeadfallConfig::GetDefenseConfig(Selected);
	const bool bCanAffordSelected = Credits >= SelectedCfg.Price;
	const TArray<TObjectPtr<ADeadfallBuildPad>>& Pads = GM->GetBuildPads();

	ADeadfallBuildPad* HoveredPad = nullptr;

	if (bCanAct)
	{
		const FVector Eye = FirstPersonCamera->GetComponentLocation();
		const FVector AimDir = GetAimDirection();

		// Aim cone: the best-aligned pad or the power core wins.
		float BestScore = -1.f;
		for (const TObjectPtr<ADeadfallBuildPad>& PadPtr : Pads)
		{
			ADeadfallBuildPad* Pad = PadPtr.Get();
			if (!IsValid(Pad))
			{
				continue;
			}

			const float Score = ScoreHoverColumn(Eye, AimDir, Pad->GetActorLocation(), PadHoverHeights, static_cast<int32>(UE_ARRAY_COUNT(PadHoverHeights)));
			if (Score > BestScore)
			{
				BestScore = Score;
				HoveredPad = Pad;
			}
		}

		ADeadfallPowerCore* Core = GM->GetPowerCore();
		bool bCoreHovered = false;
		if (IsValid(Core))
		{
			const float Score = ScoreHoverColumn(Eye, AimDir, Core->GetActorLocation(), CoreHoverHeights, static_cast<int32>(UE_ARRAY_COUNT(CoreHoverHeights)));
			if (Score > BestScore)
			{
				BestScore = Score;
				HoveredPad = nullptr;
				bCoreHovered = true;
			}
		}

		if (bCoreHovered)
		{
			NewHover.Kind = EDeadfallHoverKind::PowerCore;
			NewHover.DefenseLevel = Core->CoreLevel;
			NewHover.Hp = Core->CoreHp;
			NewHover.MaxHp = Core->CoreMaxHp;
			NewHover.UpgradeCost = DeadfallConfig::CoreUpgradeCost;
			NewHover.RepairCost = DeadfallConfig::CoreRepairCost;
			NewHover.bNeedsRepair = Core->CoreHp < Core->CoreMaxHp;
			NewHover.bCanUpgrade = Core->CoreLevel < DeadfallConfig::CoreMaxLevel;
			NewHover.bCanAfford = Credits >= DeadfallConfig::CoreRepairCost;
			NewHover.Label = INVTEXT("EVAC POWER CORE");
		}
		else if (HoveredPad)
		{
			NewHover.PadIndex = HoveredPad->PadIndex;
			NewHover.Label = FText::FromString(HoveredPad->PadLabel);

			const ADeadfallDefense* Defense = HoveredPad->IsOccupied() ? HoveredPad->DeployedDefense.Get() : nullptr;
			if (Defense)
			{
				NewHover.Kind = EDeadfallHoverKind::Defense;
				NewHover.DefenseType = Defense->DefenseType;
				NewHover.DefenseLevel = Defense->Level;
				NewHover.Hp = Defense->Hp;
				NewHover.MaxHp = Defense->MaxHp;
				NewHover.UpgradeCost = Defense->GetUpgradeCost();
				NewHover.RepairCost = DeadfallConfig::DefenseRepairCost;
				NewHover.SellRefund = Defense->GetSellRefund();
				NewHover.bNeedsRepair = Defense->NeedsRepair();
				NewHover.bCanUpgrade = NewHover.UpgradeCost > 0;
				NewHover.bCanAfford = NewHover.bCanUpgrade && Credits >= NewHover.UpgradeCost;
			}
			else
			{
				NewHover.Kind = EDeadfallHoverKind::EmptyPad;
				NewHover.DefenseType = Selected;
				NewHover.MaxHp = SelectedCfg.MaxHp;
				NewHover.bCanAfford = bCanAffordSelected;
			}
		}
		else if (FVector::Dist2D(GetActorLocation(), DeadfallConfig::ArmoryLocation) <= static_cast<double>(ArmoryRangeCm))
		{
			// The armory is a walk-up terminal: being close is enough.
			NewHover.Kind = EDeadfallHoverKind::Armory;
			NewHover.bCanAfford = true;
			NewHover.Label = INVTEXT("ARMORY");
		}
	}

	CurrentHover = NewHover;

	// Every pad is told its state each frame (SetHovered early-outs when nothing changed).
	for (const TObjectPtr<ADeadfallBuildPad>& PadPtr : Pads)
	{
		ADeadfallBuildPad* Pad = PadPtr.Get();
		if (IsValid(Pad))
		{
			Pad->SetHovered(Pad == HoveredPad, Selected, bCanAffordSelected);
		}
	}
}

// ============================================================================
// Shooting
// ============================================================================

void ADeadfallCharacter::FireShot(const FDeadfallWeaponConfig& Cfg)
{
	using namespace DeadfallCharacterPrivate;

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	int32& Mag = AmmoInMag.FindOrAdd(CurrentWeaponId);
	Mag = FMath::Max(0, Mag - 1);

	FireCooldown = FMath::Max(FireCooldown, -World->GetDeltaSeconds()) + 60.f / FMath::Max(Cfg.RPM, 1.f);
	SemiShotBuffer = 0.f;

	// The control rotation is used rather than the camera component's, which is one frame behind.
	const FRotator AimRotation = GetAimRotation();
	const FVector AimDir = AimRotation.Vector();
	const FVector Start = FirstPersonCamera->GetComponentLocation();
	const FVector TracerStart = Start + AimRotation.RotateVector(FMath::Lerp(WeaponHipOffset, GetWeaponAdsOffset(CurrentWeaponId), AdsAlpha) + TracerLocalOffset);

	const float HalfAngleRad = FMath::DegreesToRadians(FMath::Max(CurrentSpreadDeg, 0.f));
	const FString WeaponName = Cfg.Name.ToString();
	const int32 NumPellets = FMath::Max(Cfg.Pellets, 1);

	bool bAnyHit = false;
	bool bAnyHeadshot = false;
	bool bAnyKill = false;

	for (int32 Pellet = 0; Pellet < NumPellets; ++Pellet)
	{
		const FVector Dir = HalfAngleRad > UE_KINDA_SMALL_NUMBER ? FMath::VRandCone(AimDir, HalfAngleRad) : AimDir;
		const FVector End = Start + Dir * Cfg.RangeCm;
		FVector TracerEnd = End;

		// Complex trace, so bullets stop on the visible surface of the level art.
		FCollisionQueryParams Params(FName(TEXT("DeadfallShot")), /*bTraceComplex=*/ true, this);

		for (int32 Pass = 0; Pass < MaxCorpsePasses; ++Pass)
		{
			FHitResult Hit;
			if (!World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params))
			{
				break;
			}

			ADeadfallZombie* Zombie = Cast<ADeadfallZombie>(Hit.GetActor());
			if (Zombie && !Zombie->IsAlive())
			{
				// Corpses do not soak up bullets: trace again without this one.
				Params.AddIgnoredActor(Zombie);
				continue;
			}

			TracerEnd = Hit.ImpactPoint;

			if (Zombie)
			{
				float HalfHeight = Zombie->GetSimpleCollisionHalfHeight();
				if (HalfHeight < 20.f)
				{
					HalfHeight = DefaultZombieHalfHeightCm;
				}

				const bool bHeadBone = Hit.BoneName.ToString().Contains(TEXT("head"), ESearchCase::IgnoreCase);
				const bool bHeadshot = bHeadBone
					|| Hit.ImpactPoint.Z > Zombie->GetActorLocation().Z + static_cast<double>(HalfHeight * HeadshotHeightFactor);

				// Base pellet damage only: ApplyZombieDamage applies the headshot and armour multipliers
				// itself, so scaling by Cfg.HeadshotMult here would count the headshot bonus twice.
				Zombie->ApplyZombieDamage(Cfg.Damage, bHeadshot, Hit.ImpactPoint, Dir, /*bFromTurret=*/ false, WeaponName);

				bAnyHit = true;
				bAnyHeadshot |= bHeadshot;
				// Kill detection goes through IsAlive(), so it does not depend on ApplyZombieDamage's return value.
				bAnyKill |= !Zombie->IsAlive();

				if (ADeadfallGameMode* VfxGM = GetDeadfallGameMode())
				{
					if (ADeadfallVfxManager* Vfx = VfxGM->GetVfx())
					{
						const FLinearColor BloodLin(BloodColor);
						Vfx->SpawnOrb(Hit.ImpactPoint, 5.f, bHeadshot ? 34.f : 24.f, BloodLin, bHeadshot ? 7.5f : 5.5f, 0.18f, Hit.ImpactNormal * 90.f + FVector(0.f, 0.f, 40.f));
					}
				}
			}
			else
			{
				if (ADeadfallGameMode* VfxGM = GetDeadfallGameMode())
				{
					if (ADeadfallVfxManager* Vfx = VfxGM->GetVfx())
					{
						const FLinearColor SparkLin(ImpactColor);
						Vfx->SpawnOrb(Hit.ImpactPoint, 3.5f, 12.f, SparkLin, 12.f, 0.10f, Hit.ImpactNormal * 120.f);
						Vfx->SpawnBeam(Hit.ImpactPoint, Hit.ImpactPoint + Hit.ImpactNormal * FMath::FRandRange(18.f, 36.f), 0.7f, SparkLin, 14.f, 0.08f);
						Vfx->SpawnFlashLight(Hit.ImpactPoint + Hit.ImpactNormal * 6.f, SparkLin, 180.f, 220.f, 0.06f);
					}
				}
			}
			break;
		}

		if (ADeadfallGameMode* VfxGM = GetDeadfallGameMode())
		{
			if (ADeadfallVfxManager* Vfx = VfxGM->GetVfx())
			{
				Vfx->SpawnBeam(TracerStart, TracerEnd, NumPellets > 1 ? 0.65f : 1.0f, FLinearColor(TracerColor), 14.0f, 0.055f);
			}
		}
	}

	// ---- Feedback ---------------------------------------------------------
	ADeadfallGameMode* GM = GetDeadfallGameMode();
	UDeadfallSoundSynthesizer* Synth = GM ? GM->GetSoundSynth() : nullptr;

	if (Synth)
	{
		Synth->PlayWeaponShot(CurrentWeaponId);
	}
	if (GM)
	{
		GM->RecordShot(bAnyHit);
		if (bAnyHit)
		{
			GM->NotifyHitmarker(bAnyHeadshot, bAnyKill);
		}
	}
	if (Synth && bAnyHit)
	{
		Synth->PlayHitmarker(bAnyHeadshot, bAnyKill);
	}

	TriggerMuzzleFlash(GetMuzzleFlashScale(CurrentWeaponId));

	// ---- Recoil -----------------------------------------------------------
	const float StanceScale = (bIsAds ? 0.7f : 1.f) * (bIsCrouched ? 0.85f : 1.f);
	const float PitchKick = Cfg.RecoilPitchDeg * StanceScale;
	PendingRecoilPitch += PitchKick;
	PendingRecoilYaw += PitchKick * FMath::FRandRange(-0.4f, 0.4f);

	SpreadBloom = FMath::Min(MaxBloomDeg, SpreadBloom + FMath::Min(Cfg.RecoilPitchDeg * 0.3f, 1.2f) * (bIsAds ? 0.5f : 1.f));
	WeaponKick = FMath::Min(2.f, WeaponKick + 0.45f + Cfg.RecoilPitchDeg * 0.22f);

	// Last round out: reload straight away if there is anything left to load.
	if (Mag <= 0)
	{
		StartReload();
	}
}

void ADeadfallCharacter::TriggerMuzzleFlash(float Scale)
{
	using namespace DeadfallCharacterPrivate;

	MuzzleFlashRemaining = MuzzleFlashSeconds;
	MuzzleFlashPeak = MuzzleFlashCd * Scale;
	MuzzleLight->SetIntensity(MuzzleFlashPeak);
	MuzzleLight->SetVisibility(true);
}

bool ADeadfallCharacter::StartReload()
{
	if (bIsDead || bIsReloading)
	{
		return false;
	}

	const FDeadfallWeaponConfig& Cfg = GetCurrentWeaponConfig();
	if (GetAmmoInMag() >= Cfg.MagSize || GetAmmoReserve() <= 0)
	{
		return false;
	}

	bIsReloading = true;
	ReloadElapsed = 0.f;
	ReloadProgress = 0.f;

	if (UDeadfallSoundSynthesizer* Synth = GetSoundSynth())
	{
		Synth->PlayReload();
	}
	return true;
}

void ADeadfallCharacter::FinishReload()
{
	const FDeadfallWeaponConfig& Cfg = GetCurrentWeaponConfig();

	int32& Mag = AmmoInMag.FindOrAdd(CurrentWeaponId);
	int32& Reserve = AmmoReserve.FindOrAdd(CurrentWeaponId);

	const int32 Loaded = FMath::Clamp(Cfg.MagSize - Mag, 0, FMath::Max(Reserve, 0));
	Mag += Loaded;
	Reserve -= Loaded;

	CancelReload();
}

void ADeadfallCharacter::CancelReload()
{
	bIsReloading = false;
	ReloadElapsed = 0.f;
	ReloadProgress = 0.f;
}

// ============================================================================
// Loadout
// ============================================================================

void ADeadfallCharacter::ResetLoadout()
{
	OwnedWeapons.Reset();
	AmmoInMag.Reset();
	AmmoReserve.Reset();

	for (const FDeadfallWeaponConfig& Cfg : DeadfallConfig::GetWeaponConfigs())
	{
		AmmoInMag.Add(Cfg.Id, Cfg.bStartsOwned ? Cfg.MagSize : 0);
		AmmoReserve.Add(Cfg.Id, Cfg.bStartsOwned ? Cfg.ReserveStart : 0);
		if (Cfg.bStartsOwned)
		{
			OwnedWeapons.Add(Cfg.Id);
		}
	}

	// The carbine is the primary; the sidearm is the fallback if the table ever changes.
	CurrentWeaponId = OwnedWeapons.Contains(EDeadfallWeaponId::MK18) ? EDeadfallWeaponId::MK18 : EDeadfallWeaponId::M9;

	CancelReload();
	FireCooldown = 0.f;
	EquipTimer = 0.f;
	SemiShotBuffer = 0.f;
	SpreadBloom = 0.f;
	CurrentSpreadDeg = GetCurrentWeaponConfig().SpreadDeg;
}

bool ADeadfallCharacter::IsWeaponOwned(EDeadfallWeaponId Id) const
{
	return OwnedWeapons.Contains(Id);
}

int32 ADeadfallCharacter::GetAmmoInMag() const
{
	const int32* Found = AmmoInMag.Find(CurrentWeaponId);
	return Found ? *Found : 0;
}

int32 ADeadfallCharacter::GetAmmoReserve() const
{
	const int32* Found = AmmoReserve.Find(CurrentWeaponId);
	return Found ? *Found : 0;
}

bool ADeadfallCharacter::UnlockWeapon(EDeadfallWeaponId Id, bool bAutoEquip)
{
	if (static_cast<int32>(Id) >= static_cast<int32>(EDeadfallWeaponId::Count) || OwnedWeapons.Contains(Id))
	{
		return false;
	}

	const FDeadfallWeaponConfig& Cfg = DeadfallConfig::GetWeaponConfig(Id);
	OwnedWeapons.Add(Id);
	AmmoInMag.Add(Id, Cfg.MagSize);
	AmmoReserve.Add(Id, Cfg.ReserveStart);

	if (bAutoEquip)
	{
		SwitchWeapon(Id);
	}

	UE_LOG(LogDeadfall, Log, TEXT("Weapon unlocked: %s"), *Cfg.Name.ToString());
	return true;
}

bool ADeadfallCharacter::SwitchWeapon(EDeadfallWeaponId Id)
{
	using namespace DeadfallCharacterPrivate;

	if (!OwnedWeapons.Contains(Id))
	{
		return false;
	}
	if (Id == CurrentWeaponId)
	{
		return true;
	}

	CancelReload();
	CurrentWeaponId = Id;
	EquipTimer = EquipSeconds;
	SemiShotBuffer = 0.f;
	SpreadBloom = 0.f;
	RefreshWeaponMesh();
	return true;
}

void ADeadfallCharacter::HandleWeaponSlot(int32 SlotIndex)
{
	if (IsGameplayBlocked() || SlotIndex < 0 || SlotIndex >= static_cast<int32>(EDeadfallWeaponId::Count))
	{
		return;
	}

	// Slots follow the enum order (FDeadfallWeaponConfig::Slot is SlotIndex + 1).
	const EDeadfallWeaponId Id = static_cast<EDeadfallWeaponId>(SlotIndex);
	if (SwitchWeapon(Id))
	{
		return;
	}

	if (ADeadfallGameMode* GM = GetDeadfallGameMode())
	{
		const FDeadfallWeaponConfig& Cfg = DeadfallConfig::GetWeaponConfig(Id);
		GM->ShowToast(FString::Printf(TEXT("%s LOCKED - BUY IT AT THE ARMORY [TAB]"), *Cfg.Name.ToString()), true);
	}
}

void ADeadfallCharacter::CycleWeapon(int32 Direction)
{
	const int32 Count = static_cast<int32>(EDeadfallWeaponId::Count);
	const int32 Current = static_cast<int32>(CurrentWeaponId);
	const int32 Step = Direction >= 0 ? 1 : -1;

	for (int32 Offset = 1; Offset < Count; ++Offset)
	{
		const int32 Index = ((Current + Step * Offset) % Count + Count) % Count;
		const EDeadfallWeaponId Candidate = static_cast<EDeadfallWeaponId>(Index);
		if (OwnedWeapons.Contains(Candidate))
		{
			SwitchWeapon(Candidate);
			return;
		}
	}
}

void ADeadfallCharacter::RefreshWeaponMesh()
{
	using namespace DeadfallCharacterPrivate;

	const FDeadfallWeaponConfig& Cfg = GetCurrentWeaponConfig();

	UStaticMesh* LoadedMesh = nullptr;
	if (const TObjectPtr<UStaticMesh>* Cached = WeaponMeshCache.Find(CurrentWeaponId))
	{
		LoadedMesh = Cached->Get();
	}
	else
	{
		LoadedMesh = DeadfallAssets::LoadStaticMesh(Cfg.AssetPath, DeadfallConfig::WeaponAssetFolder, Cfg.AssetHint, TEXT("/Engine/BasicShapes/Cube.Cube"));
		WeaponMeshCache.Add(CurrentWeaponId, LoadedMesh);

		if (!LoadedMesh)
		{
			UE_LOG(LogDeadfall, Warning, TEXT("ADeadfallCharacter: no first-person mesh for %s"), *Cfg.Name.ToString());
		}
	}

	WeaponMesh->SetStaticMesh(LoadedMesh);

	if (IsEnginePlaceholder(LoadedMesh))
	{
		// Engine cubes are 100 cm and centred: shape one into a gun-sized box that starts at the pivot.
		const float LengthCm = GetPlaceholderLengthCm(CurrentWeaponId);
		WeaponMesh->SetRelativeScale3D(FVector(LengthCm / 100.f, 0.05f, 0.11f));
		WeaponMesh->SetRelativeLocation(FVector(LengthCm * 0.5f - 8.f, 0.f, 0.f));
		WeaponMesh->SetRelativeRotation(FRotator::ZeroRotator);
	}
	else
	{
		// Imported art: the measured import correction puts the muzzle on +X, the tuning offset is added on top.
		const float ForwardYawOffset = DeadfallAssets::GetNormalizedAssetForwardYawOffset();
		const FRotator AppliedRotation(
			WeaponMeshRotationOffset.Pitch,
			WeaponMeshRotationOffset.Yaw + ForwardYawOffset,
			WeaponMeshRotationOffset.Roll);

		WeaponMesh->SetRelativeScale3D(WeaponMeshScale);
		WeaponMesh->SetRelativeLocation(FVector::ZeroVector);
		WeaponMesh->SetRelativeRotation(AppliedRotation);

		if (LoadedMesh)
		{
			const FBox WeaponBox = LoadedMesh->GetBoundingBox();
			UE_LOG(LogDeadfall, Log, TEXT("ADeadfallCharacter: weapon mesh '%s' bounds Min=(%s) Max=(%s) forwardYaw=%.1f tuning=(%s) -> applied rotation (%s)"),
				*LoadedMesh->GetName(), *WeaponBox.Min.ToString(), *WeaponBox.Max.ToString(),
				ForwardYawOffset, *WeaponMeshRotationOffset.ToString(), *AppliedRotation.ToString());
		}
	}

	WeaponMesh->SetHiddenInGame(false);
	WeaponMesh->SetVisibility(!bIsDead);
}

// ============================================================================
// Grenades
// ============================================================================

void ADeadfallCharacter::ThrowGrenade()
{
	using namespace DeadfallCharacterPrivate;

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	--FragCount;
	GrenadeCooldown = FragThrowCooldown;

	const FRotator AimRotation = GetAimRotation();
	const FVector AimDir = AimRotation.Vector();
	const FVector Eye = FirstPersonCamera->GetComponentLocation();

	// Released from the right hand, unless a wall is in the way.
	FVector Start = Eye + AimRotation.RotateVector(FVector(45.f, 16.f, -12.f));
	FCollisionQueryParams Params(FName(TEXT("DeadfallFragThrow")), /*bTraceComplex=*/ true, this);
	FHitResult Blocked;
	if (World->LineTraceSingleByChannel(Blocked, Eye, Start, ECC_Visibility, Params))
	{
		Start = Eye + AimDir * 8.f;
	}

	FGrenadeSim Frag;
	Frag.Location = Start;
	Frag.Velocity = (AimDir + FVector(0.f, 0.f, FragThrowLoft)).GetSafeNormal() * FragThrowSpeed + GetVelocity() * 0.6f;
	Frag.FuseRemaining = FragFuseSeconds;

	// Visual only: the flight itself is simulated in UpdateGrenades.
	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (AStaticMeshActor* Visual = World->SpawnActor<AStaticMeshActor>(Start, FRotator::ZeroRotator, SpawnParams))
	{
		if (UStaticMeshComponent* VisualMesh = Visual->GetStaticMeshComponent())
		{
			VisualMesh->SetMobility(EComponentMobility::Movable);
			VisualMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			VisualMesh->SetGenerateOverlapEvents(false);
			VisualMesh->SetCanEverAffectNavigation(false);
			VisualMesh->SetCastShadow(false);
			VisualMesh->SetStaticMesh(GrenadeMesh);

			if (ShapeMaterial)
			{
				if (UMaterialInstanceDynamic* BodyMaterial = UMaterialInstanceDynamic::Create(ShapeMaterial, Visual))
				{
					BodyMaterial->SetVectorParameterValue(FName(TEXT("Color")), FragBodyColor);
					VisualMesh->SetMaterial(0, BodyMaterial);
				}
			}
		}
		Visual->SetActorScale3D(FVector(FragVisualScale));
		Frag.Visual = Visual;
	}

	Grenades.Add(Frag);
}

void ADeadfallCharacter::UpdateGrenades(float DeltaSeconds)
{
	using namespace DeadfallCharacterPrivate;

	UWorld* World = GetWorld();
	if (!World || Grenades.Num() == 0)
	{
		return;
	}

	FCollisionQueryParams Params(FName(TEXT("DeadfallFrag")), /*bTraceComplex=*/ true, this);
	const FCollisionShape Shape = FCollisionShape::MakeSphere(FragCollisionRadiusCm);

	// Detonations run after the loop: they can kill things, and nothing should touch Grenades meanwhile.
	TArray<FVector, TInlineAllocator<4>> Blasts;

	for (int32 Index = Grenades.Num() - 1; Index >= 0; --Index)
	{
		FGrenadeSim& Frag = Grenades[Index];

		Frag.FuseRemaining -= DeltaSeconds;
		if (Frag.FuseRemaining <= 0.f)
		{
			Blasts.Add(Frag.Location);
			if (AStaticMeshActor* Visual = Frag.Visual.Get())
			{
				Visual->Destroy();
			}
			Grenades.RemoveAtSwap(Index);
			continue;
		}

		const FVector OldLocation = Frag.Location;
		Frag.Velocity.Z -= FragGravity * DeltaSeconds;
		FVector NewLocation = OldLocation + Frag.Velocity * DeltaSeconds;

		FHitResult Hit;
		bool bBounced = false;
		FVector Normal = FVector::UpVector;

		if (World->SweepSingleByChannel(Hit, OldLocation, NewLocation, FQuat::Identity, ECC_Visibility, Shape, Params) && !Hit.bStartPenetrating)
		{
			NewLocation = Hit.Location + Hit.ImpactNormal * 0.5f;
			Normal = Hit.ImpactNormal;
			bBounced = true;
		}
		else if (NewLocation.Z < static_cast<double>(FragCollisionRadiusCm))
		{
			// Ground plane fallback (the arena floor is at Z = 0), in case the floor art has no collision.
			NewLocation.Z = FragCollisionRadiusCm;
			bBounced = true;
		}

		if (bBounced)
		{
			const FVector NormalVelocity = Normal * FVector::DotProduct(Frag.Velocity, Normal);
			const FVector TangentVelocity = Frag.Velocity - NormalVelocity;
			Frag.Velocity = TangentVelocity * FragFriction - NormalVelocity * FragRestitution;

			// Come to rest on walkable ground instead of jittering.
			if (Normal.Z > 0.6 && Frag.Velocity.SizeSquared() < FMath::Square(60.0))
			{
				Frag.Velocity = FVector::ZeroVector;
			}
		}

		Frag.Location = NewLocation;
		if (AStaticMeshActor* Visual = Frag.Visual.Get())
		{
			Visual->SetActorLocation(NewLocation);
		}
		if (ADeadfallGameMode* VfxGM = GetDeadfallGameMode())
		{
			if (ADeadfallVfxManager* Vfx = VfxGM->GetVfx())
			{
				Vfx->SpawnBeam(OldLocation, NewLocation, 1.2f, FLinearColor(FragTrailColor), 9.0f, 0.16f);
			}
		}
	}

	for (const FVector& Blast : Blasts)
	{
		ExplodeGrenade(Blast);
	}
}

void ADeadfallCharacter::ExplodeGrenade(const FVector& Location)
{
	using namespace DeadfallCharacterPrivate;

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// ---- Flash (standalone light, faded in UpdateBlastFlashes) -------------
	const FVector FlashLocation = Location + FVector(0.f, 0.f, 40.f);
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (APointLight* Flash = World->SpawnActor<APointLight>(FlashLocation, FRotator::ZeroRotator, SpawnParams))
	{
		if (UPointLightComponent* FlashLight = Cast<UPointLightComponent>(Flash->GetLightComponent()))
		{
			FlashLight->IntensityUnits = ELightUnits::Candelas;
			FlashLight->SetMobility(EComponentMobility::Movable);
			FlashLight->SetCastShadows(false);
			FlashLight->SetAttenuationRadius(BlastFlashRadiusCm);
			FlashLight->SetLightColor(BlastColor);
			FlashLight->SetIntensity(BlastFlashCd);
			FlashLight->MarkRenderStateDirty();
		}
		// Backstop in case this character goes away before the fade finishes.
		Flash->SetLifeSpan(BlastFlashSeconds + 0.5f);

		FBlastFlash& Entry = BlastFlashes.AddDefaulted_GetRef();
		Entry.Light = Flash;
		Entry.Age = 0.f;
	}

	ADeadfallGameMode* GM = GetDeadfallGameMode();
	if (ADeadfallVfxManager* Vfx = GM ? GM->GetVfx() : nullptr)
	{
		const FLinearColor FireCore(1.0f, 0.65f, 0.16f, 1.0f);
		const FLinearColor FireOuter(1.0f, 0.24f, 0.04f, 1.0f);
		Vfx->SpawnOrb(Location, 25.f, 190.f, FireCore, 18.f, 0.32f, FVector(0.f, 0.f, 70.f));
		Vfx->SpawnShockwave(Location + FVector(0.f, 0.f, 10.f), 30.f, 340.f, FireOuter, 14.f, 0.36f);
		Vfx->SpawnFlashLight(Location + FVector(0.f, 0.f, 45.f), FireCore, 4200.f, 1100.f, 0.28f);
		for (int32 EmberIdx = 0; EmberIdx < 4; ++EmberIdx)
		{
			const float Angle = (static_cast<float>(EmberIdx) / 4.f) * 2.f * PI + FMath::FRandRange(-0.4f, 0.4f);
			const FVector EmberVel(FMath::Cos(Angle) * FMath::FRandRange(220.f, 380.f), FMath::Sin(Angle) * FMath::FRandRange(220.f, 380.f), FMath::FRandRange(180.f, 320.f));
			Vfx->SpawnOrb(Location, 10.f, 3.f, FireOuter, 14.f, FMath::FRandRange(0.28f, 0.48f), EmberVel);
		}
	}

	UDeadfallSoundSynthesizer* Synth = GM ? GM->GetSoundSynth() : nullptr;
	if (Synth)
	{
		Synth->PlayExplosion(Location);
	}

	// ---- Radial damage ----------------------------------------------------
	// Gathered first: a dying zombie may be destroyed, which must not happen under the iterator.
	TArray<ADeadfallZombie*> InRange;
	for (TActorIterator<ADeadfallZombie> It(World); It; ++It)
	{
		ADeadfallZombie* Zombie = *It;
		if (IsValid(Zombie) && Zombie->IsAlive()
			&& FVector::DistSquared(Location, Zombie->GetChestLocation()) <= FMath::Square(static_cast<double>(FragRadiusCm)))
		{
			InRange.Add(Zombie);
		}
	}

	bool bAnyHit = false;
	bool bAnyKill = false;
	const FString SourceName(TEXT("FRAG"));

	for (ADeadfallZombie* Zombie : InRange)
	{
		if (!IsValid(Zombie) || !Zombie->IsAlive())
		{
			continue;
		}

		const FVector Chest = Zombie->GetChestLocation();
		const float Dist = static_cast<float>(FVector::Dist(Location, Chest));
		const float Damage = FragDamage * FMath::Lerp(1.f, FragEdgeDamageFactor, FMath::Clamp(Dist / FragRadiusCm, 0.f, 1.f));

		FVector HitDir = (Chest - Location).GetSafeNormal();
		if (HitDir.IsNearlyZero())
		{
			HitDir = FVector::UpVector;
		}

		Zombie->ApplyZombieDamage(Damage, /*bHeadshot=*/ false, Chest, HitDir, /*bFromTurret=*/ false, SourceName);

		bAnyHit = true;
		bAnyKill |= !Zombie->IsAlive();
	}

	if (bAnyHit)
	{
		if (GM)
		{
			GM->NotifyHitmarker(false, bAnyKill);
		}
		if (Synth)
		{
			Synth->PlayHitmarker(false, bAnyKill);
		}
	}

	// A close blast rattles the view (no self damage).
	const float OwnDist = static_cast<float>(FVector::Dist(Location, GetActorLocation()));
	if (!bIsDead && OwnDist < FragRadiusCm * 1.5f)
	{
		const float Shake = 1.f - OwnDist / (FragRadiusCm * 1.5f);
		PendingRecoilPitch += 2.2f * Shake;
		PendingRecoilYaw += FMath::FRandRange(-1.6f, 1.6f) * Shake;
	}
}

void ADeadfallCharacter::UpdateBlastFlashes(float DeltaSeconds)
{
	using namespace DeadfallCharacterPrivate;

	for (int32 Index = BlastFlashes.Num() - 1; Index >= 0; --Index)
	{
		FBlastFlash& Entry = BlastFlashes[Index];
		APointLight* Flash = Entry.Light.Get();

		Entry.Age += DeltaSeconds;
		const float Remaining = 1.f - Entry.Age / BlastFlashSeconds;

		if (!Flash || Remaining <= 0.f)
		{
			if (Flash)
			{
				Flash->Destroy();
			}
			BlastFlashes.RemoveAtSwap(Index);
			continue;
		}

		if (UPointLightComponent* FlashLight = Cast<UPointLightComponent>(Flash->GetLightComponent()))
		{
			FlashLight->SetIntensity(BlastFlashCd * Remaining * Remaining);
		}
	}
}

void ADeadfallCharacter::ClearTransientEffects()
{
	for (FGrenadeSim& Frag : Grenades)
	{
		if (AStaticMeshActor* Visual = Frag.Visual.Get())
		{
			Visual->Destroy();
		}
	}
	Grenades.Reset();

	for (FBlastFlash& Entry : BlastFlashes)
	{
		if (APointLight* Flash = Entry.Light.Get())
		{
			Flash->Destroy();
		}
	}
	BlastFlashes.Reset();
}

// ============================================================================
// Health / supplies
// ============================================================================

void ADeadfallCharacter::TakePlayerDamage(float Amount, const FVector& SourceLocation)
{
	using namespace DeadfallCharacterPrivate;

	if (bIsDead || Amount <= 0.f)
	{
		return;
	}

	ADeadfallGameMode* GM = GetDeadfallGameMode();
	if (GM && GM->GetGamePhase() == EDeadfallGamePhase::GameOver)
	{
		return;
	}

	// Kevlar soaks 65% of the hit for as long as it lasts.
	const float Absorbed = FMath::Min(Armor, Amount * ArmorAbsorbFactor);
	Armor = FMath::Max(0.f, Armor - Absorbed);
	Health = FMath::Max(0.f, Health - (Amount - Absorbed));

	if (GM)
	{
		GM->NotifyDamageFlash(FMath::Clamp(Amount / 35.f, 0.25f, 1.f));
	}

	// Flinch away from the attacker.
	const float Strength = FMath::Clamp(Amount / 25.f, 0.3f, 1.5f);
	const FVector ToSource = (SourceLocation - GetActorLocation()).GetSafeNormal2D();
	const float Side = static_cast<float>(FVector::DotProduct(ToSource, GetActorRightVector()));
	PendingRecoilYaw += -Side * 1.6f * Strength;
	PendingRecoilPitch += 1.1f * Strength;

	if (Health <= 0.f)
	{
		Die();
	}
}

void ADeadfallCharacter::Die()
{
	if (bIsDead)
	{
		return;
	}

	bIsDead = true;
	bIsAds = false;
	bIsSprinting = false;
	bFireHeld = false;
	bAdsHeld = false;
	bPrevPolledFireDown = false;
	CancelReload();
	WeaponMesh->SetVisibility(false);

	UE_LOG(LogDeadfall, Log, TEXT("Operator down."));

	if (ADeadfallGameMode* GM = GetDeadfallGameMode())
	{
		GM->TriggerGameOver(FString(TEXT("OPERATOR KIA")));
	}
}

void ADeadfallCharacter::HealFull()
{
	if (!bIsDead)
	{
		Health = MaxHealth;
	}
}

void ADeadfallCharacter::AddArmorFull()
{
	if (!bIsDead)
	{
		Armor = MaxArmor;
	}
}

void ADeadfallCharacter::RefillAllAmmo()
{
	for (const EDeadfallWeaponId Id : OwnedWeapons)
	{
		const FDeadfallWeaponConfig& Cfg = DeadfallConfig::GetWeaponConfig(Id);
		AmmoInMag.Add(Id, Cfg.MagSize);

		// Never takes ammo away if the reserve somehow holds more than the starting amount.
		int32& Reserve = AmmoReserve.FindOrAdd(Id);
		Reserve = FMath::Max(Reserve, Cfg.ReserveStart);
	}

	CancelReload();
}

void ADeadfallCharacter::RestockFrags()
{
	FragCount = MaxFrags;
}

void ADeadfallCharacter::ResetPlayer()
{
	using namespace DeadfallCharacterPrivate;

	Health = MaxHealth;
	Armor = 0.f;
	Stamina = MaxStamina;
	FragCount = FMath::Min(StartFrags, MaxFrags);

	bIsDead = false;
	bIsAds = false;
	bIsSprinting = false;
	bFireHeld = false;
	bAdsHeld = false;
	bPrevPolledFireDown = false;
	bDryFireNotified = false;
	bStaminaExhausted = false;

	GrenadeCooldown = 0.f;
	StaminaRegenTimer = 0.f;
	PendingRecoilPitch = 0.f;
	PendingRecoilYaw = 0.f;
	AdsAlpha = 0.f;
	SprintAlpha = 0.f;
	WeaponKick = 0.f;
	CrouchCameraOffset = 0.f;
	DeathCameraDrop = 0.f;
	CurrentHover = FDeadfallHoverInfo();

	// Flashlight and optics are player preferences: they survive a restart.
	ClearTransientEffects();
	ResetLoadout();
	RefreshWeaponMesh();

	UnCrouch();
	if (UCharacterMovementComponent* Move = GetCharacterMovement())
	{
		Move->StopMovementImmediately();
	}

	// Spawn faces +X: toward the power core and the horde beyond it.
	SetActorLocationAndRotation(DeadfallConfig::PlayerSpawn, FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
	if (AController* OwnController = GetController())
	{
		OwnController->SetControlRotation(FRotator::ZeroRotator);
	}
}

// ============================================================================
// Stance / optics
// ============================================================================

void ADeadfallCharacter::OnStartCrouch(float HalfHeightAdjust, float ScaledHalfHeightAdjust)
{
	using namespace DeadfallCharacterPrivate;

	Super::OnStartCrouch(HalfHeightAdjust, ScaledHalfHeightAdjust);

	// The capsule centre just dropped by ScaledHalfHeightAdjust and the eye anchor switched to the
	// crouched height. Lifting the camera by both amounts keeps the view where it was; Tick then
	// eases it down.
	CrouchCameraOffset += ScaledHalfHeightAdjust + (EyeHeightCm - CrouchEyeHeightCm);
}

void ADeadfallCharacter::OnEndCrouch(float HalfHeightAdjust, float ScaledHalfHeightAdjust)
{
	using namespace DeadfallCharacterPrivate;

	Super::OnEndCrouch(HalfHeightAdjust, ScaledHalfHeightAdjust);

	CrouchCameraOffset -= ScaledHalfHeightAdjust + (EyeHeightCm - CrouchEyeHeightCm);
}

void ADeadfallCharacter::SetFlashlight(bool bOn)
{
	bFlashlightOn = bOn;
	Flashlight->SetVisibility(bOn);
}

void ADeadfallCharacter::SetBodycamMode(bool bBodycam)
{
	bBodycamMode = bBodycam;
	// Cinema = untouched image. Bodycam = the full grade set up in the constructor.
	BodycamPP->BlendWeight = bBodycam ? 1.0f : 0.f;
}

// ============================================================================
// Helpers
// ============================================================================

void ADeadfallCharacter::AddLookDegrees(float YawDeg, float PitchDeg)
{
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC)
	{
		return;
	}

	CalibrateLookScales(PC);

	if (YawDeg != 0.f)
	{
		AddControllerYawInput(YawDeg / LookYawDegPerUnit);
	}
	if (PitchDeg != 0.f)
	{
		AddControllerPitchInput(PitchDeg / LookPitchDegPerUnit);
	}
}

void ADeadfallCharacter::CalibrateLookScales(APlayerController* PC)
{
	if (bLookScalesCalibrated || !PC || PC->IsLookInputIgnored())
	{
		return;
	}

	// AddYawInput / AddPitchInput multiply by the legacy input scales (2.5 and -2.5 by default) unless
	// the project turns them off, in which case one unit is one degree and pitch is not inverted.
	// Measuring one unit of each keeps mouse look and recoil correct in degrees either way.
	const FRotator Saved = PC->RotationInput;
	PC->RotationInput = FRotator::ZeroRotator;
	PC->AddYawInput(1.f);
	PC->AddPitchInput(1.f);
	const float YawPerUnit = static_cast<float>(PC->RotationInput.Yaw);
	const float PitchPerUnit = static_cast<float>(PC->RotationInput.Pitch);
	PC->RotationInput = Saved;

	if (!FMath::IsNearlyZero(YawPerUnit))
	{
		LookYawDegPerUnit = YawPerUnit;
	}
	if (!FMath::IsNearlyZero(PitchPerUnit))
	{
		LookPitchDegPerUnit = PitchPerUnit;
	}
	bLookScalesCalibrated = true;
}

FRotator ADeadfallCharacter::GetAimRotation() const
{
	if (const AController* OwnController = GetController())
	{
		return OwnController->GetControlRotation();
	}
	return FirstPersonCamera->GetComponentRotation();
}

FVector ADeadfallCharacter::GetAimDirection() const
{
	return GetAimRotation().Vector();
}

bool ADeadfallCharacter::IsGameplayBlocked() const
{
	if (bIsDead)
	{
		return true;
	}

	ADeadfallGameMode* GM = GetDeadfallGameMode();
	return GM && (GM->GetGamePhase() == EDeadfallGamePhase::GameOver || GM->IsCommandMenuOpen());
}

ADeadfallGameMode* ADeadfallCharacter::GetDeadfallGameMode() const
{
	const UWorld* World = GetWorld();
	return World ? Cast<ADeadfallGameMode>(World->GetAuthGameMode()) : nullptr;
}

UDeadfallSoundSynthesizer* ADeadfallCharacter::GetSoundSynth() const
{
	ADeadfallGameMode* GM = GetDeadfallGameMode();
	return GM ? GM->GetSoundSynth() : nullptr;
}
