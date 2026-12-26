// DEADFALL UE5 - the infected: Walker, Runner, Spitter, Brute and the Alpha Juggernaut boss.

#include "DeadfallZombie.h"

#include "Deadfall.h"
#include "DeadfallDefense.h"
#include "DeadfallGameMode.h"
#include "DeadfallPowerCore.h"
#include "DeadfallSoundSynthesizer.h"

#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DeadfallVfx.h"
#include "Engine/EngineTypes.h"
#include "Engine/HitResult.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/Package.h"

// Named (not anonymous) so nothing collides with other .cpp files in unity builds.
namespace DeadfallZombiePrivate
{
	// --- Content ------------------------------------------------------------------------------

	const TCHAR* const ZombieAssetFolder = TEXT("/Game/Deadfall/Zombies");
	const FName TintParamName(TEXT("Color"));

	// --- Archetypes ---------------------------------------------------------------------------

	const float BossScale = 1.32f;
	const float BossBaseHp = 2200.f;
	const float BossHpPerWave = 350.f;
	const int32 BossHpWaveOffset = 5;
	const float HpGrowthPerWave = 0.07f;

	struct FArchetype
	{
		/** Imported mesh is SK_Zombie_<AssetName>. */
		const TCHAR* AssetName;
		float BaseHp;
		float Speed;
		float MeleeDamage;
		float MeleeRange;
		float MeleeInterval;
		float MeleeWindup;
		int32 Score;
		int32 Credits;
		float CapsuleRadius;
		float CapsuleHalfHeight;
		float TurnRateDeg;
		FLinearColor Body;
		FLinearColor Eyes;
	};

	/** Indexed by EDeadfallZombieType. The Alpha is a Brute scaled by BossScale. */
	const FArchetype& GetZombieArchetype(EDeadfallZombieType Type)
	{
		static const FArchetype Table[] =
		{
			{ TEXT("Walker"),  100.f,      210.f, 12.f, 175.f, 1.15f, 0.30f, 100,  80,  34.f, 92.f, 300.f,
				FLinearColor(0.33f, 0.42f, 0.30f), FLinearColor(1.f, 0.85f, 0.20f) },
			{ TEXT("Runner"),  70.f,       430.f, 9.f,  165.f, 0.85f, 0.22f, 125,  100, 30.f, 88.f, 480.f,
				FLinearColor(0.55f, 0.30f, 0.24f), FLinearColor(1.f, 0.50f, 0.10f) },
			{ TEXT("Spitter"), 95.f,       225.f, 8.f,  170.f, 1.30f, 0.30f, 150,  130, 34.f, 90.f, 320.f,
				FLinearColor(0.30f, 0.50f, 0.16f), FLinearColor(0.50f, 1.f, 0.10f) },
			{ TEXT("Brute"),   420.f,      165.f, 36.f, 265.f, 1.60f, 0.50f, 300,  250, 52.f, 118.f, 200.f,
				FLinearColor(0.36f, 0.30f, 0.40f), FLinearColor(1.f, 0.30f, 0.10f) },
			{ TEXT("Brute"),   BossBaseHp, 185.f, 42.f, 290.f, 1.50f, 0.50f, 2500, 800, 52.f * BossScale, 118.f * BossScale, 170.f,
				FLinearColor(0.20f, 0.05f, 0.06f), FLinearColor(1.f, 0.05f, 0.05f) }
		};

		const int32 Index = static_cast<int32>(Type);
		return Table[(Index >= 0 && Index < static_cast<int32>(UE_ARRAY_COUNT(Table))) ? Index : 0];
	}

	// --- Damage -------------------------------------------------------------------------------

	const float HeadshotMultiplier = 2.8f;
	const float BruteTorsoMultiplier = 0.7f;
	const float SlowSpeedFactor = 0.55f;
	const float PlayerAggroSeconds = 6.5f;

	// --- Targeting ----------------------------------------------------------------------------

	const float PlayerDetectRangeCm = 1050.f;
	const float DefenseSearchRangeCm = 440.f;
	const float DefenseReachPaddingCm = 60.f;
	const float CoreReachPaddingCm = 145.f;
	const float PlayerAimHeightCm = 30.f;
	const float DefenseAimHeightCm = 60.f;
	const float CoreAimHeightCm = 110.f;

	// --- Melee --------------------------------------------------------------------------------

	/** The zombie stops walking once it is this deep inside its reach. */
	const float HoldReachFactor = 0.85f;
	/** A swing still lands if the victim backed off by no more than this during the wind-up. */
	const float SwingReachLeniency = 1.2f;
	const float SwingReachPaddingCm = 25.f;
	const float MeleeHeightToleranceCm = 130.f;
	const float LungeRecoverySeconds = 0.25f;

	// --- Spitter ------------------------------------------------------------------------------

	const float SpitRangeCm = 1300.f;
	const float SpitHoldRangeCm = 950.f;
	const float SpitDamage = 16.f;
	const float SpitIntervalSeconds = 3.2f;
	const float SpitIntervalJitter = 0.35f;
	const float SpitRetrySeconds = 0.35f;
	const float AcidSpeedCmPerSec = 2600.f;
	const float AcidMinFlightSeconds = 0.18f;
	const float AcidMaxFlightSeconds = 0.6f;
	const float AcidArcFactor = 0.08f;
	const float AcidArcMaxCm = 90.f;
	const float AcidGlobRadiusCm = 11.f;
	const float AcidSplashRadiusCm = 150.f;
	const float AcidSplashHeightCm = 200.f;

	// --- Steering -----------------------------------------------------------------------------

	const float ProbeIntervalMin = 0.10f;
	const float ProbeIntervalMax = 0.16f;
	const float LookAheadRadiusFactor = 2.2f;
	const float LookAheadSeconds = 0.35f;
	const float SideProbeFactor = 0.85f;
	const float ProbeRadiusFactor = 0.8f;
	const float ProbeGroundClearanceCm = 4.f;
	const float ProbeHeadClearanceCm = 10.f;
	const float AvoidAnglesDeg[] = { 30.f, 55.f, 80.f, 110.f, 140.f };
	const float AvoidHoldSeconds = 0.45f;
	const float BoxedInAngleDeg = 150.f;
	const float SteerTurnRateDeg = 400.f;
	const float SeparationPaddingCm = 24.f;
	const float SeparationWeight = 0.6f;
	const float SeparationMaxHeightDeltaCm = 250.f;
	const float StuckSpeedMin = 25.f;
	const float StuckSpeedFraction = 0.15f;
	const float StuckSeconds = 0.9f;
	const float StuckAvoidAngleDeg = 85.f;
	const float StuckHoldSeconds = 0.8f;

	// --- Presentation -------------------------------------------------------------------------

	const float HitFlinchDecayPerSecond = 4.f;
	const float FlinchLeanDeg = 12.f;
	const float LungeLeanDeg = 22.f;
	const float WalkLeanDeg = 6.f;
	const float RunLeanDeg = 14.f;
	const float SwayDeg = 4.f;
	const float MeshHeightFit = 0.98f;
	const float IdleAnimRate = 0.2f;
	const float MaxAnimRate = 1.4f;
	const float VocalIntervalMin = 3.f;
	const float VocalIntervalMax = 8.f;
	const float EmberIntervalMin = 0.07f;
	const float EmberIntervalMax = 0.14f;

	// Lights (candelas).
	const float EyeLightCd = 40.f;
	const float EyeLightRadiusCm = 220.f;
	const float SlowLightCd = 350.f;
	const float SlowLightRadiusCm = 500.f;
	const float BurnLightCd = 900.f;
	const float BurnLightRadiusCm = 650.f;
	const float BossLightCd = 1400.f;
	const float BossLightRadiusCm = 900.f;
	const float BossPulseSpeed = 4.f;

	const FLinearColor BurnLightColor(1.f, 0.45f, 0.08f);
	const FLinearColor SlowLightColor(0.25f, 0.60f, 1.f);
	const FLinearColor BossLightColor(1.f, 0.04f, 0.06f);
	const FLinearColor CharTint(0.12f, 0.07f, 0.04f);
	const FLinearColor FrostTint(0.45f, 0.70f, 1.f);
	const FLinearColor HitFlashTint(1.f, 0.92f, 0.85f);
	const FLinearColor PaleSkinTint(0.62f, 0.66f, 0.55f);
	const FLinearColor AcidSacTint(0.55f, 1.f, 0.10f);
	const FLinearColor BossSpikeTint(0.90f, 0.05f, 0.05f);

	const FColor AcidColor(120, 255, 40);
	const FColor AcidCoreColor(210, 255, 120);
	const FColor BloodColor(150, 10, 10);
	const FColor ClawColor(235, 225, 200);
	const FColor EmberColors[3] = { FColor(255, 110, 20), FColor(255, 170, 30), FColor(255, 230, 90) };

	// --- Death --------------------------------------------------------------------------------

	const float DeathCollapseSeconds = 1.1f;
	const float DeathTiltDeg = 86.f;
	const float DeathSinkStartSeconds = 3.4f;
	const float DeathSinkSpeedCmPerSec = 40.f;
	const float CorpseLifeSeconds = 4.5f;

	// --- Helpers ------------------------------------------------------------------------------

	ADeadfallGameMode* FindDeadfallGameMode(const UObject* Context)
	{
		const UWorld* World = Context ? Context->GetWorld() : nullptr;
		return World ? Cast<ADeadfallGameMode>(World->GetAuthGameMode()) : nullptr;
	}

	float YawDegOf(const FVector& Dir)
	{
		return static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X)));
	}

	float StepYawToward(float CurrentYawDeg, float TargetYawDeg, float MaxStepDeg)
	{
		const float Delta = FMath::FindDeltaAngleDegrees(CurrentYawDeg, TargetYawDeg);
		return CurrentYawDeg + FMath::Clamp(Delta, -MaxStepDeg, MaxStepDeg);
	}

	FVector DirFromYawDeg(float YawDeg)
	{
		const float YawRad = FMath::DegreesToRadians(YawDeg);
		return FVector(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.f);
	}

	/** SK_Zombie_<Type>, checking its dedicated subfolder first, then anywhere under /Game/Deadfall/Zombies. */
	USkeletalMesh* LoadZombieMesh(EDeadfallZombieType Type)
	{
		const FString RootFolder(ZombieAssetFolder);

		// The Alpha has no art of its own: it is an oversized Brute unless a dedicated mesh shows up.
		TArray<FString, TInlineAllocator<2>> Names;
		if (Type == EDeadfallZombieType::AlphaBoss)
		{
			Names.Add(TEXT("Alpha"));
		}
		Names.Add(GetZombieArchetype(Type).AssetName);

		for (const FString& ShortName : Names)
		{
			const FString AssetName = FString::Printf(TEXT("SK_Zombie_%s"), *ShortName);
			const FString SubFolder = RootFolder + TEXT("/") + ShortName;

			if (USkeletalMesh* Found = DeadfallAssets::LoadSkeletalMesh(SubFolder + TEXT("/") + AssetName, SubFolder, AssetName))
			{
				return Found;
			}
			if (USkeletalMesh* Found = DeadfallAssets::LoadSkeletalMesh(RootFolder + TEXT("/") + AssetName, RootFolder, AssetName))
			{
				return Found;
			}
			if (USkeletalMesh* Found = DeadfallAssets::LoadSkeletalMesh(FString(), RootFolder, ShortName))
			{
				return Found;
			}
		}

		return nullptr;
	}

	/**
	 * Queries ALL UAnimSequence assets in the mesh's own folder (and /Game/Deadfall/Zombies recursively),
	 * filters strictly by matching Skeleton FIRST (so Walker/Runner/Spitter/Brute never steal each other's
	 * clips), and picks Run / Walk (with Idle as a last resort).
	 */
	UAnimSequence* FindLocomotionAnim(const USkeletalMesh* ForMesh, const FString& TypeName, bool bPreferRun)
	{
		if (!ForMesh || !ForMesh->GetSkeleton())
		{
			return nullptr;
		}

		const USkeleton* TargetSkeleton = ForMesh->GetSkeleton();
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

		TArray<FString, TInlineAllocator<2>> Folders;
		Folders.Add(FPackageName::GetLongPackagePath(ForMesh->GetOutermost()->GetName()));
		Folders.AddUnique(FString(ZombieAssetFolder));

		const FString Preferred[3] =
		{
			FString(bPreferRun ? TEXT("Run") : TEXT("Walk")),
			FString(bPreferRun ? TEXT("Walk") : TEXT("Run")),
			FString(TEXT("Idle"))
		};

		for (const FString& Folder : Folders)
		{
#if WITH_EDITOR
			const TArray<FString> ScanPaths = { Folder };
			AssetRegistry.ScanPathsSynchronous(ScanPaths);
#endif
			FARFilter Filter;
			Filter.PackagePaths.Add(FName(*Folder));
			Filter.ClassPaths.Add(UAnimSequence::StaticClass()->GetClassPathName());
			Filter.bRecursivePaths = true;
			Filter.bRecursiveClasses = true;

			TArray<FAssetData> Candidates;
			AssetRegistry.GetAssets(Filter, Candidates);

			TArray<UAnimSequence*> MatchingSkeleton;
			for (const FAssetData& Data : Candidates)
			{
				UAnimSequence* Seq = Cast<UAnimSequence>(Data.GetAsset());
				if (Seq && Seq->GetSkeleton() == TargetSkeleton)
				{
					MatchingSkeleton.Add(Seq);
				}
			}

			for (const FString& Gait : Preferred)
			{
				UAnimSequence* Best = nullptr;
				int32 BestScore = -1;
				for (UAnimSequence* Seq : MatchingSkeleton)
				{
					// Strip the type name so "Walker" does not falsely match "Walk" and "Runner" does not match "Run".
					const FString RawName = Seq->GetName();
					const FString Stripped = RawName.Replace(*TypeName, TEXT(""), ESearchCase::IgnoreCase);
					if (Stripped.Contains(TEXT("TPose"), ESearchCase::IgnoreCase) || Stripped.Contains(TEXT("T_Pose"), ESearchCase::IgnoreCase))
					{
						continue;
					}
					if (!Stripped.Contains(Gait, ESearchCase::IgnoreCase))
					{
						continue;
					}

					int32 Score = 10;
					if (RawName.Contains(TypeName, ESearchCase::IgnoreCase))
					{
						Score += 20;
					}
					if (RawName.Equals(Gait, ESearchCase::IgnoreCase) || RawName.EndsWith(TEXT("_") + Gait, ESearchCase::IgnoreCase))
					{
						Score += 10;
					}
					if (Score > BestScore)
					{
						BestScore = Score;
						Best = Seq;
					}
				}
				if (Best)
				{
					return Best;
				}
			}

			// Fallback: any non-TPose sequence sharing this exact skeleton.
			for (UAnimSequence* Seq : MatchingSkeleton)
			{
				if (!Seq->GetName().Contains(TEXT("TPose"), ESearchCase::IgnoreCase))
				{
					return Seq;
				}
			}
		}

		return nullptr;
	}
}

ADeadfallZombie::ADeadfallZombie()
{
	using namespace DeadfallZombiePrivate;

	PrimaryActorTick.bCanEverTick = true;

	// Steering feeds the movement component directly: no controller and no NavMesh needed.
	AutoPossessAI = EAutoPossessAI::Disabled;
	AutoPossessPlayer = EAutoReceiveInput::Disabled;
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	const FArchetype& Walker = GetZombieArchetype(EDeadfallZombieType::Walker);

	UCapsuleComponent* Capsule = GetCapsuleComponent();
	Capsule->InitCapsuleSize(Walker.CapsuleRadius, Walker.CapsuleHalfHeight);
	// The capsule is the hit volume: weapon and interaction traces on Visibility must stop on it.
	Capsule->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Capsule->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	Capsule->SetCanEverAffectNavigation(false);

	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->bRunPhysicsWithNoController = true;
	Move->bOrientRotationToMovement = false;
	Move->bUseControllerDesiredRotation = false;
	Move->MaxWalkSpeed = Walker.Speed;
	Move->MaxAcceleration = 1200.f;
	Move->BrakingDecelerationWalking = 1400.f;
	Move->GroundFriction = 8.f;
	Move->bCanWalkOffLedges = true;
	Move->SetWalkableFloorAngle(50.f);

	if (USkeletalMeshComponent* Body = GetMesh())
	{
		Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Body->SetGenerateOverlapEvents(false);
		Body->SetRelativeLocation(FVector(0.f, 0.f, -Walker.CapsuleHalfHeight));
		Body->SetRelativeRotation(FRotator(0.f, MeshYawOffset, 0.f));
	}

	FallbackRoot = CreateDefaultSubobject<USceneComponent>(TEXT("FallbackRoot"));
	FallbackRoot->SetupAttachment(Capsule);
	FallbackRoot->SetMobility(EComponentMobility::Movable);
	FallbackRoot->SetRelativeLocation(FVector(0.f, 0.f, -Walker.CapsuleHalfHeight));

	StatusLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("StatusLight"));
	StatusLight->SetupAttachment(Capsule);
	StatusLight->SetMobility(EComponentMobility::Movable);
	StatusLight->IntensityUnits = ELightUnits::Candelas;
	StatusLight->Intensity = 0.f;
	StatusLight->AttenuationRadius = EyeLightRadiusCm;
	StatusLight->CastShadows = false;
	StatusLight->SetVisibility(false);

	BossLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("BossLight"));
	BossLight->SetupAttachment(Capsule);
	BossLight->SetMobility(EComponentMobility::Movable);
	BossLight->IntensityUnits = ELightUnits::Candelas;
	BossLight->Intensity = 0.f;
	BossLight->AttenuationRadius = BossLightRadiusCm;
	BossLight->CastShadows = false;
	BossLight->SetLightColor(BossLightColor);
	BossLight->SetVisibility(false);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (CylinderFinder.Succeeded())
	{
		CylinderShape = CylinderFinder.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereFinder.Succeeded())
	{
		SphereShape = SphereFinder.Object;
	}
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> TintMaterialFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (TintMaterialFinder.Succeeded())
	{
		TintSourceMaterial = TintMaterialFinder.Object;
	}
}

// ============================================================================
// Setup
// ============================================================================

void ADeadfallZombie::InitZombie(EDeadfallZombieType InType, int32 WaveNumber)
{
	using namespace DeadfallZombiePrivate;

	ZombieType = InType < EDeadfallZombieType::Count ? InType : EDeadfallZombieType::Walker;

	const FArchetype& Arch = GetZombieArchetype(ZombieType);
	const int32 Wave = FMath::Max(WaveNumber, 1);

	// ---- Stats ------------------------------------------------------------
	if (IsBoss())
	{
		MaxHp = BossBaseHp + static_cast<float>(FMath::Max(0, Wave - BossHpWaveOffset)) * BossHpPerWave;
	}
	else
	{
		MaxHp = Arch.BaseHp * (1.0f + HpGrowthPerWave * static_cast<float>(FMath::Max(0, Wave - 1)));
	}
	Hp = MaxHp;

	MoveSpeed = Arch.Speed;
	AttackDamage = Arch.MeleeDamage;
	AttackRange = Arch.MeleeRange;
	AttackInterval = Arch.MeleeInterval;
	SwingWindupDuration = FMath::Max(Arch.MeleeWindup, 0.05f);
	ScoreValue = Arch.Score;
	CreditValue = Arch.Credits;
	BodyColor = Arch.Body;
	EyeColor = Arch.Eyes;

	// ---- Runtime state ----------------------------------------------------
	bAlive = true;
	BurnTimer = 0.f;
	BurnDps = 0.f;
	EmberTimer = 0.f;
	SlowTimer = 0.f;
	PlayerAggroTimer = 0.f;

	AttackCooldown = FMath::FRandRange(0.f, 0.4f);
	SwingWindup = 0.f;
	SwingReach = 0.f;
	SwingKind = ETargetKind::None;
	SwingActor.Reset();

	SpitCooldown = FMath::FRandRange(1.f, 2.5f);
	bSpitLineClear = false;
	bAcidInFlight = false;
	AcidElapsed = 0.f;
	AcidFlightTime = 0.f;
	AcidKind = ETargetKind::None;
	AcidVictim.Reset();

	SteerDir = GetActorForwardVector().GetSafeNormal2D();
	if (SteerDir.IsNearlyZero())
	{
		SteerDir = FVector::ForwardVector;
	}
	SeparationPush = FVector::ZeroVector;
	AvoidSide = 0.f;
	AvoidAngleDeg = 0.f;
	AvoidHoldTimer = 0.f;
	ProbeTimer = FMath::FRandRange(0.f, ProbeIntervalMax);
	StuckTimer = 0.f;
	SidePreference = FMath::RandBool() ? 1.f : -1.f;

	VocalTimer = FMath::FRandRange(0.5f, VocalIntervalMax);
	LungeTimer = 0.f;
	HitFlinch = 0.f;
	BossPulseTime = FMath::FRandRange(0.f, 3.f);

	LastHitDirection = FVector::ZeroVector;
	DeathTiltAxis = FVector::RightVector;
	DeathElapsed = 0.f;

	// ---- Capsule ----------------------------------------------------------
	UCapsuleComponent* Capsule = GetCapsuleComponent();
	const float OldHalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	Capsule->SetCapsuleSize(Arch.CapsuleRadius, Arch.CapsuleHalfHeight);
	Capsule->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);

	// Keep the feet where they were, so a taller capsule does not start buried in the floor.
	const float Lift = Capsule->GetScaledCapsuleHalfHeight() - OldHalfHeight;
	if (!FMath::IsNearlyZero(Lift))
	{
		AddActorWorldOffset(FVector(0.f, 0.f, Lift), false, nullptr, ETeleportType::TeleportPhysics);
	}

	// ---- Movement ---------------------------------------------------------
	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->MaxWalkSpeed = MoveSpeed;
	Move->MaxAcceleration = FMath::Max(900.f, MoveSpeed * 4.5f);
	Move->BrakingDecelerationWalking = FMath::Max(1200.f, MoveSpeed * 5.f);
	if (Move->MovementMode == MOVE_None)
	{
		Move->SetDefaultMovementMode();
	}

	// ---- Visuals ----------------------------------------------------------
	SetupVisuals();

	if (BossLight)
	{
		const bool bBoss = IsBoss();
		BossLight->SetRelativeLocation(FVector(0.f, 0.f, Capsule->GetScaledCapsuleHalfHeight() * 0.35f));
		BossLight->SetIntensity(bBoss ? BossLightCd : 0.f);
		BossLight->SetVisibility(bBoss);
	}

	if (StatusLight)
	{
		StatusLight->SetVisibility(false);
	}
	StatusLightMode = EStatusLightMode::Off;

	bInitialized = true;
	UpdateStatusLight();
	UpdateBodyPose();

	UE_LOG(LogDeadfall, Verbose, TEXT("Zombie spawned: %s wave=%d hp=%.0f speed=%.0f visual=%s"),
		*GetDisplayName(), Wave, MaxHp, MoveSpeed, bHasSkeletalVisual ? TEXT("skeletal") : TEXT("placeholder"));
}

void ADeadfallZombie::SetupVisuals()
{
	using namespace DeadfallZombiePrivate;

	ClearFallbackBody();

	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();

	if (FallbackRoot)
	{
		FallbackRoot->SetRelativeLocationAndRotation(FVector(0.f, 0.f, -HalfHeight), FQuat::Identity);
	}

	// Placeholder bodies never use this; the imported branch below adds the measured import correction.
	MeshBaseRotation = FRotator(0.f, MeshYawOffset, 0.f).Quaternion();
	LocomotionAnim = nullptr;
	bHasSkeletalVisual = false;
	AppliedLeanDeg = 0.f;
	AppliedAnimRate = 1.f;
	AppliedHitFlash = -1.f;

	USkeletalMeshComponent* Body = GetMesh();
	USkeletalMesh* BodyAsset = Body ? LoadZombieMesh(ZombieType) : nullptr;

	if (!BodyAsset)
	{
		// No imported art (yet): hide the skeletal component and stand in a readable placeholder.
		if (Body)
		{
			Body->SetSkeletalMeshAsset(nullptr);
			Body->SetVisibility(false);
			Body->SetComponentTickEnabled(false);
		}
		BuildFallbackBody();
		return;
	}

	// ---- Imported skeletal mesh -------------------------------------------
	// Zombies leave Blender facing the same way as the weapons, so the same measured correction turns them onto +X.
	const float ForwardYawOffset = DeadfallAssets::GetNormalizedAssetForwardYawOffset();
	MeshBaseRotation = FRotator(0.f, ForwardYawOffset + MeshYawOffset, 0.f).Quaternion();

	const FBoxSphereBounds AssetBounds = BodyAsset->GetBounds();
	float MeshScale = IsBoss() ? BossScale : 1.f;
	float FeetOffset = 0.f;

	if (bAutoFitMeshHeight)
	{
		const float HeightZ = static_cast<float>(AssetBounds.BoxExtent.Z) * 2.f;
		const float LargestSide = static_cast<float>(AssetBounds.BoxExtent.GetMax()) * 2.f;

		// A mesh that is not upright in asset space is fitted by its longest side instead.
		const bool bUpright = HeightZ >= LargestSide * 0.35f;
		const float MeshHeight = bUpright ? HeightZ : LargestSide;

		// Under 1 cm or over 20 m tall in asset space: the skeleton was imported at a bad scale.
		if (MeshHeight > 2000.f || MeshHeight < 1.f)
		{
			UE_LOG(LogDeadfall, Warning, TEXT("ADeadfallZombie: '%s' is %.3f cm tall in asset space (expected roughly 100-300 cm). Bad skeleton / import scale? Origin=(%s) BoxExtent=(%s)"),
				*BodyAsset->GetName(), MeshHeight, *AssetBounds.Origin.ToString(), *AssetBounds.BoxExtent.ToString());
		}

		if (MeshHeight > KINDA_SMALL_NUMBER)
		{
			const float WantedScale = HalfHeight * 2.f * MeshHeightFit / MeshHeight;
			MeshScale = FMath::Clamp(WantedScale, 0.001f, 50.f);
			if (!FMath::IsNearlyEqual(MeshScale, WantedScale))
			{
				UE_LOG(LogDeadfall, Warning, TEXT("ADeadfallZombie: '%s' needs scale %.4f to fit its capsule, clamped to %.4f. It will not match the capsule height."),
					*BodyAsset->GetName(), WantedScale, MeshScale);
			}
			if (bUpright)
			{
				FeetOffset = static_cast<float>(AssetBounds.Origin.Z - AssetBounds.BoxExtent.Z) * MeshScale;
			}
		}
	}

	Body->SetSkeletalMeshAsset(BodyAsset);
	Body->SetRelativeScale3D(FVector(MeshScale));
	Body->SetRelativeLocationAndRotation(FVector(0.f, 0.f, -HalfHeight - FeetOffset), MeshBaseRotation);
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetVisibility(true);
	Body->SetHiddenInGame(false);
	Body->SetComponentTickEnabled(true);
	bHasSkeletalVisual = true;

	// ---- Locomotion loop --------------------------------------------------
	const bool bPreferRun = ZombieType == EDeadfallZombieType::Runner;
	LocomotionAnim = FindLocomotionAnim(BodyAsset, FString(GetZombieArchetype(ZombieType).AssetName), bPreferRun);
	if (LocomotionAnim)
	{
		Body->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		Body->PlayAnimation(LocomotionAnim, /*bLooping=*/ true);
		Body->SetPlayRate(1.f);
		Body->Play(/*bLooping=*/ true);
	}
	else
	{
		UE_LOG(LogDeadfall, Warning, TEXT("ADeadfallZombie: no compatible Walk/Run/Idle sequence found for '%s' (skeleton '%s')"),
			*BodyAsset->GetName(), BodyAsset->GetSkeleton() ? *BodyAsset->GetSkeleton()->GetName() : TEXT("null"));
	}

	UE_LOG(LogDeadfall, Log, TEXT("ADeadfallZombie: %s mesh '%s' Origin=(%s) BoxExtent=(%s) MeshScale=%.4f FeetOffset=%.2f forwardYaw=%.1f MeshYawOffset=%.1f anim '%s'"),
		*GetDisplayName(), *BodyAsset->GetName(), *AssetBounds.Origin.ToString(), *AssetBounds.BoxExtent.ToString(),
		MeshScale, FeetOffset, ForwardYawOffset, MeshYawOffset, LocomotionAnim ? *LocomotionAnim->GetName() : TEXT("none"));
}

void ADeadfallZombie::BuildFallbackBody()
{
	using namespace DeadfallZombiePrivate;

	ClearFallbackBody();

	if (!FallbackRoot || !CylinderShape || !SphereShape)
	{
		UE_LOG(LogDeadfall, Warning, TEXT("ADeadfallZombie: engine basic shapes are missing, no placeholder body for %s."), *GetDisplayName());
		return;
	}

	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	const float R = Capsule->GetScaledCapsuleRadius();
	const float H = Capsule->GetScaledCapsuleHalfHeight() * 2.f;

	const bool bHeavy = ZombieType == EDeadfallZombieType::Brute || IsBoss();
	const bool bRunner = ZombieType == EDeadfallZombieType::Runner;

	// Engine cylinder: 100 cm tall, 100 cm across, axis on Z. Engine sphere: 100 cm across.
	auto CylScale = [](float CylRadius, float CylLength) { return FVector(CylRadius / 50.f, CylRadius / 50.f, CylLength / 100.f); };
	auto BallScale = [](float Diameter) { return FVector(Diameter / 100.f); };
	auto AxisRotation = [](const FVector& Axis) { return FRotationMatrix::MakeFromZ(Axis).Rotator(); };

	FLinearColor LimbColor = BodyColor * 0.6f;
	LimbColor.A = 1.f;
	FLinearColor HeadColor = FMath::Lerp(BodyColor, PaleSkinTint, 0.4f);
	HeadColor.A = 1.f;

	// ---- Legs -------------------------------------------------------------
	const float LegLen = H * 0.46f;
	const float LegRadius = R * (bHeavy ? 0.34f : 0.27f);
	const float LegSpread = R * 0.40f;
	for (const float Sign : { -1.f, 1.f })
	{
		AddFallbackPart(CylinderShape, FVector(0.f, LegSpread * Sign, LegLen * 0.5f), FRotator::ZeroRotator, CylScale(LegRadius, LegLen), LimbColor, true);
	}

	// ---- Torso (hunched forward) ------------------------------------------
	const float HunchRad = FMath::DegreesToRadians(bRunner ? 20.f : (bHeavy ? 12.f : 9.f));
	const FVector TorsoAxis(FMath::Sin(HunchRad), 0.f, FMath::Cos(HunchRad));
	const float TorsoLen = H * 0.36f;
	const float TorsoRadius = R * (bHeavy ? 0.86f : (bRunner ? 0.62f : 0.70f));
	const FVector Hip(0.f, 0.f, LegLen - H * 0.02f);
	const FVector Neck = Hip + TorsoAxis * TorsoLen;

	// The torso carries the hit flash.
	BodyTint = AddFallbackPart(CylinderShape, Hip + TorsoAxis * (TorsoLen * 0.5f), AxisRotation(TorsoAxis), CylScale(TorsoRadius, TorsoLen), BodyColor, true);

	// ---- Head and eyes ----------------------------------------------------
	const float HeadSize = H * (bHeavy ? 0.145f : 0.17f);
	const FVector HeadCenter = Neck + TorsoAxis * (HeadSize * 0.42f) + FVector(HeadSize * 0.12f, 0.f, 0.f);
	AddFallbackPart(SphereShape, HeadCenter, FRotator::ZeroRotator, BallScale(HeadSize), HeadColor, true);

	const float EyeSize = HeadSize * 0.24f;
	for (const float Sign : { -1.f, 1.f })
	{
		const FVector EyeCenter = HeadCenter + FVector(HeadSize * 0.40f, HeadSize * 0.21f * Sign, HeadSize * 0.08f);
		AddFallbackPart(SphereShape, EyeCenter, FRotator::ZeroRotator, BallScale(EyeSize), EyeColor, false);
	}

	// ---- Arms (reaching for you) ------------------------------------------
	const float ArmDropRad = FMath::DegreesToRadians(bRunner ? 35.f : 14.f);
	const FVector ArmAxis(FMath::Cos(ArmDropRad), 0.f, -FMath::Sin(ArmDropRad));
	const float ArmLen = H * 0.30f;
	const float ArmRadius = R * (bHeavy ? 0.26f : 0.19f);
	const FVector ShoulderBase = Neck - TorsoAxis * (H * 0.05f);
	for (const float Sign : { -1.f, 1.f })
	{
		const FVector Shoulder = ShoulderBase + FVector(0.f, (TorsoRadius + ArmRadius * 0.7f) * Sign, 0.f);
		AddFallbackPart(CylinderShape, Shoulder + ArmAxis * (ArmLen * 0.5f), AxisRotation(ArmAxis), CylScale(ArmRadius, ArmLen), LimbColor, true);

		if (bHeavy)
		{
			AddFallbackPart(SphereShape, Shoulder, FRotator::ZeroRotator, BallScale(TorsoRadius * 1.05f), BodyColor, true);
		}
	}

	// ---- Archetype tells --------------------------------------------------
	if (ZombieType == EDeadfallZombieType::Spitter)
	{
		// Bloated acid sac on the chest.
		const FVector SacCenter = Hip + TorsoAxis * (TorsoLen * 0.6f) + FVector(TorsoRadius * 0.75f, 0.f, 0.f);
		AddFallbackPart(SphereShape, SacCenter, FRotator::ZeroRotator, BallScale(TorsoRadius * 1.3f), AcidSacTint, false);
	}

	if (IsBoss())
	{
		// Crimson dorsal spikes.
		const FVector SpikeAxis = FVector(-0.6f, 0.f, 0.8f).GetSafeNormal();
		const float SpikeLen = H * 0.13f;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const FVector SpikeBase = Neck - TorsoAxis * (TorsoLen * 0.28f * static_cast<float>(Index)) - FVector(TorsoRadius * 0.8f, 0.f, 0.f);
			AddFallbackPart(CylinderShape, SpikeBase + SpikeAxis * (SpikeLen * 0.5f), AxisRotation(SpikeAxis), CylScale(R * 0.11f, SpikeLen), BossSpikeTint, false);
		}
	}
}

void ADeadfallZombie::ClearFallbackBody()
{
	for (UStaticMeshComponent* Part : FallbackParts)
	{
		if (IsValid(Part))
		{
			Part->DestroyComponent();
		}
	}

	FallbackParts.Reset();
	BodyTint = nullptr;
}

UMaterialInstanceDynamic* ADeadfallZombie::AddFallbackPart(UStaticMesh* Shape, const FVector& RelLocation, const FRotator& RelRotation, const FVector& RelScale, const FLinearColor& Color, bool bCastShadow)
{
	using namespace DeadfallZombiePrivate;

	if (!Shape || !FallbackRoot)
	{
		return nullptr;
	}

	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(this);
	if (!Part)
	{
		return nullptr;
	}

	Part->SetMobility(EComponentMobility::Movable);
	Part->SetStaticMesh(Shape);
	Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Part->SetGenerateOverlapEvents(false);
	Part->SetCanEverAffectNavigation(false);
	Part->SetCastShadow(bCastShadow);
	Part->SetupAttachment(FallbackRoot);
	Part->SetRelativeTransform(FTransform(RelRotation, RelLocation, RelScale));
	Part->RegisterComponent();

	FallbackParts.Add(Part);

	UMaterialInterface* Source = TintSourceMaterial ? TintSourceMaterial.Get() : Part->GetMaterial(0);
	if (!Source)
	{
		return nullptr;
	}

	UMaterialInstanceDynamic* Tint = UMaterialInstanceDynamic::Create(Source, this);
	if (Tint)
	{
		Tint->SetVectorParameterValue(TintParamName, Color);
		Part->SetMaterial(0, Tint);
	}
	return Tint;
}

// ============================================================================
// Queries
// ============================================================================

FVector ADeadfallZombie::GetChestLocation() const
{
	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	const float HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 90.f;
	return GetActorLocation() + FVector(0.f, 0.f, HalfHeight * 0.22f);
}

FVector ADeadfallZombie::GetHeadLocation() const
{
	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	const float HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 90.f;
	return GetActorLocation() + FVector(0.f, 0.f, HalfHeight * 0.8f);
}

FString ADeadfallZombie::GetDisplayName() const
{
	switch (ZombieType)
	{
	case EDeadfallZombieType::Walker:    return TEXT("WALKER");
	case EDeadfallZombieType::Runner:    return TEXT("RUNNER");
	case EDeadfallZombieType::Spitter:   return TEXT("SPITTER");
	case EDeadfallZombieType::Brute:     return TEXT("BRUTE");
	case EDeadfallZombieType::AlphaBoss: return TEXT("ALPHA JUGGERNAUT");
	default:                             return TEXT("WALKER");
	}
}

// ============================================================================
// Damage and status effects
// ============================================================================

bool ADeadfallZombie::ApplyZombieDamage(float Damage, bool bHeadshot, const FVector& HitLocation, const FVector& HitDir, bool bFromTurret, const FString& SourceTag)
{
	using namespace DeadfallZombiePrivate;

	if (!bAlive || Damage <= 0.f)
	{
		return false;
	}

	float FinalDamage = Damage;
	if (bHeadshot)
	{
		FinalDamage *= HeadshotMultiplier;
	}
	else if (ZombieType == EDeadfallZombieType::Brute)
	{
		// Thick hide: body shots are blunted. The Alpha relies on raw HP instead.
		FinalDamage *= BruteTorsoMultiplier;
	}

	Hp -= FinalDamage;
	HitFlinch = 1.f;

	const FVector SafeDir = HitDir.GetSafeNormal();
	if (!SafeDir.IsNearlyZero())
	{
		LastHitDirection = SafeDir;
	}

	// Only the operator's own fire pulls a zombie off the objective.
	if (!bFromTurret)
	{
		PlayerAggroTimer = PlayerAggroSeconds;
	}

	if (ADeadfallGameMode* VfxGM = FindDeadfallGameMode(this))
	{
		if (ADeadfallVfxManager* Vfx = VfxGM->GetVfx())
		{
			const FLinearColor BloodLin(BloodColor);
			Vfx->SpawnOrb(HitLocation, 4.5f, bHeadshot ? 28.f : 18.f, BloodLin, bHeadshot ? 8.f : 5.5f, 0.16f, SafeDir * 85.f + FVector(0.f, 0.f, 35.f));
			Vfx->SpawnBeam(HitLocation, HitLocation + SafeDir * (bHeadshot ? 52.f : 34.f), bHeadshot ? 1.8f : 1.2f, BloodLin, 6.f, 0.14f);
		}
	}

	PlayVocal(FindDeadfallGameMode(this));

	if (Hp <= 0.f)
	{
		Die(bHeadshot, bFromTurret, SourceTag);
		return true;
	}
	return false;
}

void ADeadfallZombie::ApplySlow(float Duration)
{
	if (bAlive && Duration > 0.f)
	{
		SlowTimer = FMath::Max(SlowTimer, Duration);
	}
}

void ADeadfallZombie::ApplyBurn(float Dps, float Duration)
{
	if (bAlive && Dps > 0.f && Duration > 0.f)
	{
		BurnDps = FMath::Max(BurnDps, Dps);
		BurnTimer = FMath::Max(BurnTimer, Duration);
	}
}

// ============================================================================
// Tick
// ============================================================================

void ADeadfallZombie::Tick(float DeltaTime)
{
	using namespace DeadfallZombiePrivate;

	Super::Tick(DeltaTime);

	if (!bInitialized)
	{
		return;
	}
	if (!bAlive)
	{
		TickDeath(DeltaTime);
		return;
	}

	ADeadfallGameMode* GM = FindDeadfallGameMode(this);

	// ---- Timers -----------------------------------------------------------
	AttackCooldown = FMath::Max(0.f, AttackCooldown - DeltaTime);
	SpitCooldown = FMath::Max(0.f, SpitCooldown - DeltaTime);
	PlayerAggroTimer = FMath::Max(0.f, PlayerAggroTimer - DeltaTime);
	SlowTimer = FMath::Max(0.f, SlowTimer - DeltaTime);
	LungeTimer = FMath::Max(0.f, LungeTimer - DeltaTime);
	HitFlinch = FMath::Max(0.f, HitFlinch - DeltaTime * HitFlinchDecayPerSecond);
	BossPulseTime += DeltaTime;

	// ---- Burn damage over time --------------------------------------------
	if (BurnTimer > 0.f)
	{
		const float BurnStep = FMath::Min(DeltaTime, BurnTimer);
		BurnTimer -= BurnStep;
		Hp -= BurnDps * BurnStep;

		EmberTimer -= DeltaTime;
		if (EmberTimer <= 0.f)
		{
			EmberTimer = FMath::FRandRange(EmberIntervalMin, EmberIntervalMax);

			const UCapsuleComponent* Capsule = GetCapsuleComponent();
			const float Spread = Capsule->GetScaledCapsuleRadius();
			const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
			const FVector Ember = GetActorLocation() + FVector(
				FMath::FRandRange(-Spread, Spread),
				FMath::FRandRange(-Spread, Spread),
				FMath::FRandRange(-HalfHeight * 0.3f, HalfHeight));
			const FColor& EmberColor = EmberColors[FMath::RandRange(0, static_cast<int32>(UE_ARRAY_COUNT(EmberColors)) - 1)];

			if (ADeadfallGameMode* VfxGM = FindDeadfallGameMode(this))
			{
				if (ADeadfallVfxManager* Vfx = VfxGM->GetVfx())
				{
					const FLinearColor EmberLin(EmberColor);
					Vfx->SpawnOrb(Ember, 4.f, 1.5f, EmberLin, 10.f, 0.28f, FVector(FMath::FRandRange(-20.f, 20.f), FMath::FRandRange(-20.f, 20.f), 90.f));
				}
			}
		}

		if (Hp <= 0.f)
		{
			Die(false, true, TEXT("FLAMER"));
			return;
		}

		if (BurnTimer <= 0.f)
		{
			BurnTimer = 0.f;
			BurnDps = 0.f;
		}
	}

	GetCharacterMovement()->MaxWalkSpeed = MoveSpeed * (SlowTimer > 0.f ? SlowSpeedFactor : 1.f);

	UpdateStatusLight();

	// ---- Run over: stand down ---------------------------------------------
	if (GM && GM->GetGamePhase() == EDeadfallGamePhase::GameOver)
	{
		SwingWindup = 0.f;
		SwingKind = ETargetKind::None;
		SwingActor.Reset();
		bAcidInFlight = false;
		UpdateBodyPose();
		return;
	}

	// ---- Idle groans ------------------------------------------------------
	VocalTimer -= DeltaTime;
	if (VocalTimer <= 0.f)
	{
		VocalTimer = FMath::FRandRange(VocalIntervalMin, VocalIntervalMax);
		PlayVocal(GM);
	}

	// ---- Attacks already under way ----------------------------------------
	TickAcid(DeltaTime, GM);

	if (SwingWindup > 0.f)
	{
		SwingWindup -= DeltaTime;
		if (SwingWindup <= 0.f)
		{
			SwingWindup = 0.f;
			ResolveMeleeSwing(GM);

			// A shock barricade can kill its attacker from inside the swing.
			if (!bAlive)
			{
				return;
			}
		}
	}

	// ---- Target -----------------------------------------------------------
	const FTargetInfo Target = SelectTarget(GM, FindPlayerPawn());
	if (Target.Kind == ETargetKind::None)
	{
		UpdateBodyPose();
		return;
	}

	const float Dist2D = static_cast<float>(FVector::Dist2D(GetActorLocation(), Target.Point));
	bool bHoldPosition = SwingWindup > 0.f || Dist2D <= Target.Reach * HoldReachFactor;

	if (Dist2D <= Target.Reach)
	{
		if (AttackCooldown <= 0.f && SwingWindup <= 0.f)
		{
			AttackCooldown = AttackInterval;
			SwingWindup = SwingWindupDuration;
			SwingKind = Target.Kind;
			SwingActor = Target.Actor;
			SwingReach = Target.Reach * SwingReachLeniency + SwingReachPaddingCm;
			LungeTimer = SwingWindupDuration + LungeRecoverySeconds;
			bHoldPosition = true;
			PlayVocal(GM);
		}
	}
	else if (TickSpitter(GM, Target, Dist2D))
	{
		bHoldPosition = true;
	}

	UpdateSteering(DeltaTime, Target.Point, Target.Actor, bHoldPosition);
	UpdateBodyPose();
}

// ============================================================================
// AI
// ============================================================================

APawn* ADeadfallZombie::FindPlayerPawn() const
{
	const UWorld* World = GetWorld();
	const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	APawn* Player = PC ? PC->GetPawn() : nullptr;
	return IsValid(Player) ? Player : nullptr;
}

ADeadfallZombie::FTargetInfo ADeadfallZombie::SelectTarget(ADeadfallGameMode* GM, APawn* Player) const
{
	using namespace DeadfallZombiePrivate;

	FTargetInfo Info;
	const FVector Origin = GetActorLocation();

	auto TargetPlayer = [&Info, Player, this]()
	{
		Info.Kind = ETargetKind::Player;
		Info.Actor = Player;
		Info.Point = Player->GetActorLocation();
		Info.AimPoint = Info.Point + FVector(0.f, 0.f, PlayerAimHeightCm);
		Info.Reach = AttackRange;
	};

	// 1. The operator, when close or when they recently hurt this zombie.
	if (Player)
	{
		const float PlayerDist = static_cast<float>(FVector::Dist2D(Origin, Player->GetActorLocation()));
		if (PlayerDist <= PlayerDetectRangeCm || PlayerAggroTimer > 0.f)
		{
			TargetPlayer();
			return Info;
		}
	}

	if (GM)
	{
		// 2. The nearest defense standing in the way.
		if (ADeadfallDefense* Defense = GM->FindNearestDefense(Origin, DefenseSearchRangeCm))
		{
			Info.Kind = ETargetKind::Defense;
			Info.Actor = Defense;
			Info.Point = Defense->GetActorLocation();
			Info.AimPoint = Info.Point + FVector(0.f, 0.f, DefenseAimHeightCm);
			Info.Reach = AttackRange + DefenseReachPaddingCm;
			return Info;
		}

		// 3. The Power Core.
		ADeadfallPowerCore* Core = GM->GetPowerCore();
		if (IsValid(Core) && !Core->IsDestroyed())
		{
			Info.Kind = ETargetKind::Core;
			Info.Actor = Core;
			Info.Point = Core->GetActorLocation();
			Info.AimPoint = Info.Point + FVector(0.f, 0.f, CoreAimHeightCm);
			Info.Reach = AttackRange + CoreReachPaddingCm;
			return Info;
		}
	}

	// Nothing left to break: hunt the operator wherever they are.
	if (Player)
	{
		TargetPlayer();
	}
	return Info;
}

void ADeadfallZombie::UpdateSteering(float DeltaTime, const FVector& GoalPoint, const AActor* GoalActor, bool bHoldPosition)
{
	using namespace DeadfallZombiePrivate;

	FVector ToGoal = GoalPoint - GetActorLocation();
	ToGoal.Z = 0.0;
	const float GoalDist = static_cast<float>(ToGoal.Size());

	FVector DesiredDir = GoalDist > 1.f ? ToGoal / GoalDist : GetActorForwardVector().GetSafeNormal2D();
	if (DesiredDir.IsNearlyZero())
	{
		DesiredDir = FVector::ForwardVector;
	}

	if (bHoldPosition)
	{
		// Plant the feet and face the target; braking does the rest.
		AvoidSide = 0.f;
		AvoidAngleDeg = 0.f;
		AvoidHoldTimer = 0.f;
		StuckTimer = 0.f;
		SeparationPush = FVector::ZeroVector;
		SteerDir = DesiredDir;
		TurnToward(DesiredDir, DeltaTime);
		return;
	}

	// ---- Sense (throttled, staggered per zombie) --------------------------
	AvoidHoldTimer = FMath::Max(0.f, AvoidHoldTimer - DeltaTime);
	ProbeTimer -= DeltaTime;
	if (ProbeTimer <= 0.f)
	{
		ProbeTimer = FMath::FRandRange(ProbeIntervalMin, ProbeIntervalMax);
		ProbeSurroundings(DesiredDir, GoalActor);
	}

	// ---- Unstick ----------------------------------------------------------
	// Pushing against something the probe cannot see (the crowd, a low ledge): shuffle sideways.
	const float Speed2D = static_cast<float>(GetVelocity().Size2D());
	const float MaxSpeed = GetCharacterMovement()->MaxWalkSpeed;
	if (Speed2D < FMath::Max(StuckSpeedMin, MaxSpeed * StuckSpeedFraction))
	{
		StuckTimer += DeltaTime;
	}
	else
	{
		StuckTimer = FMath::Max(0.f, StuckTimer - DeltaTime * 2.f);
	}

	if (StuckTimer >= StuckSeconds)
	{
		StuckTimer = 0.f;
		SidePreference = -SidePreference;
		AvoidSide = SidePreference;
		AvoidAngleDeg = StuckAvoidAngleDeg;
		AvoidHoldTimer = StuckHoldSeconds;
	}

	// ---- Blend goal seeking, sidestep and separation ----------------------
	FVector MoveDir = AvoidSide != 0.f
		? DesiredDir.RotateAngleAxis(AvoidSide * AvoidAngleDeg, FVector::UpVector)
		: DesiredDir;
	MoveDir += SeparationPush * SeparationWeight;
	MoveDir.Z = 0.0;
	if (!MoveDir.Normalize())
	{
		MoveDir = DesiredDir;
	}

	// Swing the heading round at a limited rate so direction changes read as a turn, not a snap.
	if (SteerDir.SizeSquared2D() < KINDA_SMALL_NUMBER)
	{
		SteerDir = MoveDir;
	}
	SteerDir = DirFromYawDeg(StepYawToward(YawDegOf(SteerDir), YawDegOf(MoveDir), SteerTurnRateDeg * DeltaTime));

	AddMovementInput(SteerDir, 1.f);
	TurnToward(SteerDir, DeltaTime);
}

void ADeadfallZombie::ProbeSurroundings(const FVector& DesiredDir, const AActor* GoalActor)
{
	using namespace DeadfallZombiePrivate;

	const FVector Origin = GetActorLocation();
	const float Radius = GetCapsuleComponent()->GetScaledCapsuleRadius();

	// ---- Separation from the rest of the horde ----------------------------
	FVector Push = FVector::ZeroVector;
	if (const ADeadfallGameMode* GM = FindDeadfallGameMode(this))
	{
		for (const TWeakObjectPtr<ADeadfallZombie>& WeakOther : GM->GetActiveZombies())
		{
			const ADeadfallZombie* Other = WeakOther.Get();
			if (!Other || Other == this || !Other->IsAlive())
			{
				continue;
			}

			FVector Away = Origin - Other->GetActorLocation();
			if (FMath::Abs(Away.Z) > SeparationMaxHeightDeltaCm)
			{
				continue;
			}
			Away.Z = 0.0;

			const float Comfort = Radius + Other->GetSimpleCollisionRadius() + SeparationPaddingCm;
			const float DistSq = static_cast<float>(Away.SizeSquared());
			if (DistSq >= FMath::Square(Comfort))
			{
				continue;
			}

			if (DistSq > 1.f)
			{
				const float Dist = FMath::Sqrt(DistSq);
				Push += Away * ((1.f - Dist / Comfort) / Dist);
			}
			else
			{
				// Standing on the same spot: break the tie sideways.
				Push += GetActorRightVector() * SidePreference;
			}
		}
	}
	SeparationPush = Push.GetClampedToMaxSize(1.f);

	// ---- Obstacle straight ahead? -----------------------------------------
	float LookAhead = Radius * LookAheadRadiusFactor + GetCharacterMovement()->MaxWalkSpeed * LookAheadSeconds;
	if (GoalActor)
	{
		// Never probe past the goal: whatever stands behind it is not in the way.
		LookAhead = FMath::Min(LookAhead, static_cast<float>(FVector::Dist2D(Origin, GoalActor->GetActorLocation())));
	}

	FHitResult AheadHit;
	if (!SweepBlocked(DesiredDir, LookAhead, GoalActor, AheadHit))
	{
		if (AvoidHoldTimer <= 0.f)
		{
			AvoidSide = 0.f;
			AvoidAngleDeg = 0.f;
		}
		return;
	}

	// ---- Pick a way round -------------------------------------------------
	// Once a side is chosen it is kept until the straight line clears, which makes the zombie follow
	// the obstacle round instead of dithering in front of it.
	float FirstSide = AvoidSide;
	if (FirstSide == 0.f)
	{
		FVector Normal = AheadHit.ImpactNormal;
		Normal.Z = 0.0;
		const FVector Tangent = DesiredDir - Normal * FVector::DotProduct(DesiredDir, Normal);
		const float Turn = static_cast<float>(FVector::CrossProduct(DesiredDir, Tangent).Z);
		FirstSide = FMath::Abs(Turn) > 0.05f ? FMath::Sign(Turn) : SidePreference;
	}

	const float SideDistance = LookAhead * SideProbeFactor;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		const float Side = Pass == 0 ? FirstSide : -FirstSide;
		for (const float AngleDeg : AvoidAnglesDeg)
		{
			FHitResult SideHit;
			const FVector SideDir = DesiredDir.RotateAngleAxis(Side * AngleDeg, FVector::UpVector);
			if (!SweepBlocked(SideDir, SideDistance, GoalActor, SideHit))
			{
				AvoidSide = Side;
				AvoidAngleDeg = AngleDeg;
				AvoidHoldTimer = AvoidHoldSeconds;
				return;
			}
		}
	}

	// Boxed in: back out the other way.
	AvoidSide = -FirstSide;
	AvoidAngleDeg = BoxedInAngleDeg;
	AvoidHoldTimer = AvoidHoldSeconds * 2.f;
}

bool ADeadfallZombie::SweepBlocked(const FVector& Dir, float Distance, const AActor* IgnoredActor, FHitResult& OutHit) const
{
	using namespace DeadfallZombiePrivate;

	const UWorld* World = GetWorld();
	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	const UCharacterMovementComponent* Move = GetCharacterMovement();
	if (!World || !Capsule || !Move || Distance <= 1.f)
	{
		return false;
	}

	// A slimmer capsule that starts above step height, so kerbs and the floor never register.
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	const float ProbeRadius = Capsule->GetScaledCapsuleRadius() * ProbeRadiusFactor;
	const float Bottom = Move->MaxStepHeight + ProbeGroundClearanceCm;
	const float Top = HalfHeight * 2.f - ProbeHeadClearanceCm;
	const float ProbeHalfHeight = FMath::Max((Top - Bottom) * 0.5f, ProbeRadius);

	FVector Start = GetActorLocation();
	Start.Z += (Bottom + Top) * 0.5f - HalfHeight;
	const FVector End = Start + Dir * Distance;

	FCollisionQueryParams Params(SCENE_QUERY_STAT(DeadfallZombieProbe), false, this);
	if (IgnoredActor)
	{
		Params.AddIgnoredActor(IgnoredActor);
	}

	// Whatever blocks a pawn blocks the probe, except other pawns: the horde is handled by separation.
	FCollisionResponseParams Response(ECR_Block);
	Response.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore);

	if (!World->SweepSingleByChannel(OutHit, Start, End, FQuat::Identity, ECC_Pawn, FCollisionShape::MakeCapsule(ProbeRadius, ProbeHalfHeight), Params, Response))
	{
		return false;
	}

	if (OutHit.bStartPenetrating)
	{
		// Already touching it: only a blocker when heading further in.
		return FVector::DotProduct(Dir, OutHit.Normal) < -0.1;
	}

	// Ramps and other walkable slopes are not obstacles.
	return OutHit.ImpactNormal.Z < Move->GetWalkableFloorZ();
}

void ADeadfallZombie::TurnToward(const FVector& Dir, float DeltaTime)
{
	using namespace DeadfallZombiePrivate;

	if (Dir.SizeSquared2D() < KINDA_SMALL_NUMBER)
	{
		return;
	}

	const float CurrentYaw = static_cast<float>(GetActorRotation().Yaw);
	const float MaxStep = GetZombieArchetype(ZombieType).TurnRateDeg * DeltaTime;
	SetActorRotation(FRotator(0.f, StepYawToward(CurrentYaw, YawDegOf(Dir), MaxStep), 0.f));
}

// ============================================================================
// Attacks
// ============================================================================

void ADeadfallZombie::ResolveMeleeSwing(ADeadfallGameMode* GM)
{
	using namespace DeadfallZombiePrivate;

	// Cleared up front: the hit below can re-enter this zombie (barricade retaliation).
	const ETargetKind Kind = SwingKind;
	AActor* Victim = SwingActor.Get();
	const float Reach = SwingReach;
	SwingKind = ETargetKind::None;
	SwingActor.Reset();

	if (!IsValid(Victim))
	{
		return;
	}

	const FVector Origin = GetActorLocation();
	const FVector VictimLocation = Victim->GetActorLocation();
	if (FVector::Dist2D(Origin, VictimLocation) > Reach)
	{
		// Backed out of reach during the wind-up.
		return;
	}

	const FVector Chest = GetChestLocation();
	FVector Impact = VictimLocation;
	Impact.Z = Chest.Z;

	ADeadfallVfxManager* Vfx = GM ? GM->GetVfx() : nullptr;

	switch (Kind)
	{
	case ETargetKind::Player:
	{
		const float HalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		if (GM && FMath::Abs(VictimLocation.Z - Origin.Z) <= HalfHeight + MeleeHeightToleranceCm)
		{
			if (Vfx)
			{
				const FLinearColor ClawLin(ClawColor);
				Vfx->SpawnBeam(Chest, Impact, 1.6f, ClawLin, 9.f, 0.12f);
				Vfx->SpawnOrb(Impact, 5.f, 18.f, ClawLin, 8.f, 0.12f);
			}
			GM->DamagePlayer(AttackDamage, Origin);
		}
		break;
	}

	case ETargetKind::Defense:
	{
		ADeadfallDefense* Defense = Cast<ADeadfallDefense>(Victim);
		if (Defense && Defense->IsAlive())
		{
			if (Vfx)
			{
				const FLinearColor ClawLin(ClawColor);
				Vfx->SpawnBeam(Chest, Impact, 1.6f, ClawLin, 9.f, 0.12f);
				Vfx->SpawnOrb(Impact, 5.f, 18.f, ClawLin, 8.f, 0.12f);
			}

			// May destroy the defense, and a shock barricade may kill this zombie in return:
			// nothing after this line may assume either of them is still alive.
			Defense->TakeDefenseDamage(AttackDamage, this);
		}
		break;
	}

	case ETargetKind::Core:
	{
		ADeadfallPowerCore* Core = Cast<ADeadfallPowerCore>(Victim);
		if (Core && !Core->IsDestroyed())
		{
			if (Vfx)
			{
				const FLinearColor ClawLin(ClawColor);
				Vfx->SpawnBeam(Chest, Impact, 1.6f, ClawLin, 9.f, 0.12f);
				Vfx->SpawnOrb(Impact, 5.f, 18.f, ClawLin, 8.f, 0.12f);
			}
			Core->TakeCoreDamage(AttackDamage);
		}
		break;
	}

	default:
		break;
	}
}

bool ADeadfallZombie::TickSpitter(ADeadfallGameMode* GM, const FTargetInfo& Target, float Dist2D)
{
	using namespace DeadfallZombiePrivate;

	if (ZombieType != EDeadfallZombieType::Spitter || Target.Kind == ETargetKind::None)
	{
		return false;
	}

	if (Dist2D > SpitRangeCm)
	{
		bSpitLineClear = false;
		return false;
	}

	if (SpitCooldown <= 0.f && !bAcidInFlight)
	{
		const FVector Mouth = GetHeadLocation() + GetActorForwardVector() * GetCapsuleComponent()->GetScaledCapsuleRadius();

		bSpitLineClear = HasClearShot(Mouth, Target.AimPoint, Target.Actor);
		if (!bSpitLineClear)
		{
			// No line of fire: keep closing in and try again shortly.
			SpitCooldown = SpitRetrySeconds;
		}
		else
		{
			SpitCooldown = SpitIntervalSeconds + FMath::FRandRange(-SpitIntervalJitter, SpitIntervalJitter);

			AcidStart = Mouth;
			AcidEnd = Target.AimPoint;
			AcidElapsed = 0.f;
			AcidFlightTime = FMath::Clamp(static_cast<float>(FVector::Dist(AcidStart, AcidEnd)) / AcidSpeedCmPerSec, AcidMinFlightSeconds, AcidMaxFlightSeconds);
			AcidKind = Target.Kind;
			AcidVictim = Target.Actor;
			bAcidInFlight = true;

			// Retch: a lunge of the body, a thin green streak and a wet snarl.
			LungeTimer = SwingWindupDuration + LungeRecoverySeconds;

			if (ADeadfallVfxManager* Vfx = GM ? GM->GetVfx() : nullptr)
			{
				const FLinearColor AcidLin(AcidColor);
				Vfx->SpawnBeam(AcidStart, AcidEnd, 1.4f, AcidLin, 9.f, 0.14f);
				Vfx->SpawnOrb(AcidStart, AcidGlobRadiusCm * 1.4f, AcidGlobRadiusCm * 0.4f, AcidLin, 11.f, 0.16f);
			}

			if (UDeadfallSoundSynthesizer* Synth = GM ? GM->GetSoundSynth() : nullptr)
			{
				Synth->PlayZombieVocal(ZombieType, AcidStart);
			}
		}
	}

	// Close enough with a line of fire: stand and keep spitting rather than walk into the guns.
	return bSpitLineClear && Dist2D <= SpitHoldRangeCm;
}

bool ADeadfallZombie::HasClearShot(const FVector& Start, const FVector& End, const AActor* TargetActor) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	FCollisionQueryParams Params(SCENE_QUERY_STAT(DeadfallZombieSpit), false, this);
	if (TargetActor)
	{
		Params.AddIgnoredActor(TargetActor);
	}

	// Acid arcs over the horde, so pawns never block the shot.
	FCollisionResponseParams Response(ECR_Block);
	Response.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore);

	FHitResult Hit;
	return !World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params, Response);
}

void ADeadfallZombie::TickAcid(float DeltaTime, ADeadfallGameMode* GM)
{
	using namespace DeadfallZombiePrivate;

	if (!bAcidInFlight)
	{
		return;
	}

	const float FlightTime = FMath::Max(AcidFlightTime, KINDA_SMALL_NUMBER);
	const float PrevAlpha = FMath::Clamp(AcidElapsed / FlightTime, 0.f, 1.f);
	AcidElapsed += DeltaTime;
	const float Alpha = FMath::Clamp(AcidElapsed / FlightTime, 0.f, 1.f);

	const float ArcHeight = FMath::Min(static_cast<float>(FVector::Dist(AcidStart, AcidEnd)) * AcidArcFactor, AcidArcMaxCm);
	auto PointAt = [this, ArcHeight](float T)
	{
		FVector Point = FMath::Lerp(AcidStart, AcidEnd, T);
		Point.Z += ArcHeight * 4.f * T * (1.f - T);
		return Point;
	};

	const FVector Glob = PointAt(Alpha);
	ADeadfallVfxManager* Vfx = GM ? GM->GetVfx() : nullptr;
	if (Vfx)
	{
		Vfx->SpawnBeam(PointAt(PrevAlpha), Glob, 3.2f, FLinearColor(AcidColor), 10.f, 0.14f);
		Vfx->SpawnOrb(Glob, AcidGlobRadiusCm, AcidGlobRadiusCm * 0.6f, FLinearColor(AcidCoreColor), 12.f, 0.08f);
	}

	if (Alpha < 1.f)
	{
		return;
	}

	// ---- Impact -----------------------------------------------------------
	const ETargetKind Kind = AcidKind;
	AActor* Victim = AcidVictim.Get();
	bAcidInFlight = false;
	AcidKind = ETargetKind::None;
	AcidVictim.Reset();

	if (Vfx)
	{
		const FLinearColor AcidLin(AcidColor);
		const FLinearColor AcidCoreLin(AcidCoreColor);
		Vfx->SpawnOrb(AcidEnd, 14.f, AcidSplashRadiusCm * 0.42f, AcidCoreLin, 12.f, 0.30f, FVector(0.f, 0.f, 45.f));
		Vfx->SpawnShockwave(AcidEnd + FVector(0.f, 0.f, 6.f), 20.f, AcidSplashRadiusCm * 0.55f, AcidLin, 10.f, 0.38f);
		Vfx->SpawnFlashLight(AcidEnd + FVector(0.f, 0.f, 25.f), AcidLin, 420.f, 450.f, 0.25f);
	}

	if (!IsValid(Victim))
	{
		return;
	}

	switch (Kind)
	{
	case ETargetKind::Player:
	{
		// The glob lands where the operator stood when it was spat: sidestepping dodges it.
		const FVector VictimLocation = Victim->GetActorLocation();
		if (GM
			&& FVector::Dist2D(VictimLocation, AcidEnd) <= AcidSplashRadiusCm
			&& FMath::Abs(VictimLocation.Z - AcidEnd.Z) <= AcidSplashHeightCm)
		{
			GM->DamagePlayer(SpitDamage, AcidStart);
		}
		break;
	}

	case ETargetKind::Defense:
	{
		// No attacker is passed: a barricade cannot shock back at range.
		ADeadfallDefense* Defense = Cast<ADeadfallDefense>(Victim);
		if (Defense && Defense->IsAlive())
		{
			Defense->TakeDefenseDamage(SpitDamage, nullptr);
		}
		break;
	}

	case ETargetKind::Core:
	{
		ADeadfallPowerCore* Core = Cast<ADeadfallPowerCore>(Victim);
		if (Core && !Core->IsDestroyed())
		{
			Core->TakeCoreDamage(SpitDamage);
		}
		break;
	}

	default:
		break;
	}
}

// ============================================================================
// Presentation
// ============================================================================

void ADeadfallZombie::UpdateStatusLight()
{
	using namespace DeadfallZombiePrivate;

	if (StatusLight)
	{
		EStatusLightMode Desired = EStatusLightMode::Off;
		if (BurnTimer > 0.f)
		{
			Desired = EStatusLightMode::Burn;
		}
		else if (SlowTimer > 0.f)
		{
			Desired = EStatusLightMode::Slow;
		}
		else if (!bHasSkeletalVisual)
		{
			Desired = EStatusLightMode::Eyes;
		}

		if (Desired != StatusLightMode)
		{
			StatusLightMode = Desired;

			const UCapsuleComponent* Capsule = GetCapsuleComponent();
			const float Radius = Capsule->GetScaledCapsuleRadius();
			const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
			const FVector ChestOffset(0.f, 0.f, HalfHeight * 0.22f);

			switch (StatusLightMode)
			{
			case EStatusLightMode::Burn:
				StatusLight->SetRelativeLocation(ChestOffset);
				StatusLight->SetLightColor(BurnLightColor);
				StatusLight->SetAttenuationRadius(BurnLightRadiusCm);
				StatusLight->SetIntensity(BurnLightCd);
				StatusLight->SetVisibility(true);
				break;

			case EStatusLightMode::Slow:
				StatusLight->SetRelativeLocation(ChestOffset);
				StatusLight->SetLightColor(SlowLightColor);
				StatusLight->SetAttenuationRadius(SlowLightRadiusCm);
				StatusLight->SetIntensity(SlowLightCd);
				StatusLight->SetVisibility(true);
				break;

			case EStatusLightMode::Eyes:
				StatusLight->SetRelativeLocation(FVector(Radius * 0.9f, 0.f, HalfHeight * 0.8f));
				StatusLight->SetLightColor(EyeColor);
				StatusLight->SetAttenuationRadius(EyeLightRadiusCm);
				StatusLight->SetIntensity(EyeLightCd);
				StatusLight->SetVisibility(true);
				break;

			default:
				StatusLight->SetIntensity(0.f);
				StatusLight->SetVisibility(false);
				break;
			}
		}

		if (StatusLightMode == EStatusLightMode::Burn)
		{
			// Fire flickers.
			StatusLight->SetIntensity(BurnLightCd * FMath::FRandRange(0.7f, 1.15f));
		}
	}

	if (BossLight && IsBoss())
	{
		const float Pulse = 0.5f + 0.5f * FMath::Sin(BossPulseTime * BossPulseSpeed);
		BossLight->SetIntensity(BossLightCd * (0.45f + 0.55f * Pulse));
	}
}

void ADeadfallZombie::UpdateBodyPose()
{
	using namespace DeadfallZombiePrivate;

	const float Speed2D = static_cast<float>(GetVelocity().Size2D());
	const float SpeedFraction = FMath::Clamp(Speed2D / FMath::Max(MoveSpeed, 1.f), 0.f, 1.2f);

	// ---- Lean: into the run, into the swing, away from a hit --------------
	float LeanDeg = (ZombieType == EDeadfallZombieType::Runner ? RunLeanDeg : WalkLeanDeg) * SpeedFraction;
	if (LungeTimer > 0.f)
	{
		const float LungeDuration = SwingWindupDuration + LungeRecoverySeconds;
		const float Phase = 1.f - FMath::Clamp(LungeTimer / LungeDuration, 0.f, 1.f);
		LeanDeg += FMath::Sin(Phase * UE_PI) * LungeLeanDeg;
	}
	LeanDeg -= HitFlinch * FlinchLeanDeg;

	const FQuat LeanQuat(FVector::RightVector, FMath::DegreesToRadians(LeanDeg));

	if (bHasSkeletalVisual)
	{
		// The animation supplies the gait; only the lean is layered on top, and only when it moved.
		if (FMath::Abs(LeanDeg - AppliedLeanDeg) > 0.3f)
		{
			AppliedLeanDeg = LeanDeg;
			ApplyVisualTilt(LeanQuat);
		}

		if (LocomotionAnim)
		{
			const float Rate = FMath::Clamp(SpeedFraction, IdleAnimRate, MaxAnimRate);
			if (FMath::Abs(Rate - AppliedAnimRate) > 0.04f)
			{
				AppliedAnimRate = Rate;
				GetMesh()->SetPlayRate(Rate);
			}
		}
	}
	else
	{
		// Placeholder bodies get a shambling side-to-side sway instead of an animation.
		const UWorld* World = GetWorld();
		const float Time = World ? static_cast<float>(World->GetTimeSeconds()) : 0.f;
		const float PhaseOffset = static_cast<float>(GetUniqueID() % 628u) * 0.01f;
		const float Sway = FMath::Sin(Time * (MoveSpeed / 28.f) + PhaseOffset) * SwayDeg * FMath::Min(SpeedFraction, 1.f);
		const FQuat SwayQuat(FVector::ForwardVector, FMath::DegreesToRadians(Sway));

		AppliedLeanDeg = LeanDeg;
		ApplyVisualTilt(LeanQuat * SwayQuat);
	}

	// ---- Tint: hit flash, charring, frost ---------------------------------
	if (BodyTint)
	{
		const bool bBurning = BurnTimer > 0.f;
		const bool bSlowed = SlowTimer > 0.f;
		const float FlashKey = HitFlinch + (bBurning ? 2.f : 0.f) + (bSlowed ? 4.f : 0.f);
		if (FMath::Abs(FlashKey - AppliedHitFlash) > 0.02f)
		{
			AppliedHitFlash = FlashKey;

			FLinearColor Tint = BodyColor;
			if (bBurning)
			{
				Tint = FMath::Lerp(Tint, CharTint, 0.55f);
			}
			else if (bSlowed)
			{
				Tint = FMath::Lerp(Tint, FrostTint, 0.35f);
			}
			Tint = FMath::Lerp(Tint, HitFlashTint, HitFlinch * 0.7f);
			Tint.A = 1.f;

			BodyTint->SetVectorParameterValue(TintParamName, Tint);
		}
	}
}

void ADeadfallZombie::ApplyVisualTilt(const FQuat& Tilt)
{
	// Tilt is in actor space and pivots at the feet (both visuals sit at the bottom of the capsule).
	if (FallbackRoot)
	{
		FallbackRoot->SetRelativeRotation(Tilt);
	}

	if (bHasSkeletalVisual)
	{
		if (USkeletalMeshComponent* Body = GetMesh())
		{
			Body->SetRelativeRotation(Tilt * MeshBaseRotation);
		}
	}
}

void ADeadfallZombie::PlayVocal(ADeadfallGameMode* GM) const
{
	if (!GM)
	{
		return;
	}

	// The synthesizer rate-limits vocals across the whole horde.
	if (UDeadfallSoundSynthesizer* Synth = GM->GetSoundSynth())
	{
		Synth->PlayZombieVocal(ZombieType, GetActorLocation());
	}
}

// ============================================================================
// Death
// ============================================================================

void ADeadfallZombie::Die(bool bHeadshot, bool bFromTurret, const FString& SourceTag)
{
	using namespace DeadfallZombiePrivate;

	// Guard: burn, barricade retaliation and a bullet can all try to kill the same zombie.
	if (!bAlive)
	{
		return;
	}
	bAlive = false;
	Hp = 0.f;
	DeathElapsed = 0.f;

	// ---- Stop everything --------------------------------------------------
	SwingWindup = 0.f;
	SwingKind = ETargetKind::None;
	SwingActor.Reset();
	bAcidInFlight = false;
	AcidKind = ETargetKind::None;
	AcidVictim.Reset();
	BurnTimer = 0.f;
	BurnDps = 0.f;
	SlowTimer = 0.f;
	PlayerAggroTimer = 0.f;
	LungeTimer = 0.f;
	HitFlinch = 0.f;

	// Corpses block nothing: no bullets, no pawns, no steering probes.
	GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	if (UCharacterMovementComponent* Move = GetCharacterMovement())
	{
		Move->StopMovementImmediately();
		Move->DisableMovement();
	}

	if (bHasSkeletalVisual)
	{
		if (USkeletalMeshComponent* Body = GetMesh())
		{
			// Freeze on the current pose; the collapse below tips it over.
			Body->Stop();
		}
	}

	if (StatusLight)
	{
		StatusLight->SetIntensity(0.f);
		StatusLight->SetVisibility(false);
	}
	StatusLightMode = EStatusLightMode::Off;

	if (BossLight)
	{
		BossLight->SetIntensity(0.f);
		BossLight->SetVisibility(false);
	}

	// ---- Collapse direction -----------------------------------------------
	// Fall the way the killing hit pushed; face-first when nothing pushed (burned to death).
	FVector FallDir = LastHitDirection;
	FallDir.Z = 0.0;
	if (!FallDir.Normalize())
	{
		FallDir = GetActorForwardVector().GetSafeNormal2D();
	}

	const FVector LocalFall = GetActorQuat().UnrotateVector(FallDir);
	DeathTiltAxis = FVector::CrossProduct(FVector::UpVector, LocalFall).GetSafeNormal();
	if (DeathTiltAxis.IsNearlyZero())
	{
		DeathTiltAxis = FVector::RightVector;
	}

	// ---- Report (exactly once, thanks to the guard above) -----------------
	if (ADeadfallGameMode* GM = FindDeadfallGameMode(this))
	{
		PlayVocal(GM);
		GM->NotifyZombieKilled(this, bHeadshot, bFromTurret, SourceTag, ScoreValue, CreditValue);
	}

	SetLifeSpan(CorpseLifeSeconds);
}

void ADeadfallZombie::TickDeath(float DeltaTime)
{
	using namespace DeadfallZombiePrivate;

	const bool bWasCollapsing = DeathElapsed < DeathCollapseSeconds;
	DeathElapsed += DeltaTime;

	if (bWasCollapsing)
	{
		// Slow to start, fast to land - like a body going over.
		const float Alpha = FMath::Clamp(DeathElapsed / DeathCollapseSeconds, 0.f, 1.f);
		const float Eased = FMath::InterpEaseIn(0.f, 1.f, Alpha, 2.2f);
		ApplyVisualTilt(FQuat(DeathTiltAxis, FMath::DegreesToRadians(DeathTiltDeg * Eased)));
		return;
	}

	// Sink into the ground shortly before the corpse is removed.
	if (DeathElapsed >= DeathSinkStartSeconds)
	{
		const FVector Sink(0.f, 0.f, -DeathSinkSpeedCmPerSec * DeltaTime);
		if (FallbackRoot)
		{
			FallbackRoot->AddRelativeLocation(Sink);
		}
		if (bHasSkeletalVisual)
		{
			if (USkeletalMeshComponent* Body = GetMesh())
			{
				Body->AddRelativeLocation(Sink);
			}
		}
	}
}
