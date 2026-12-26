// DEADFALL UE5 - automated Tower Defense turrets / fortifications.

#include "DeadfallDefense.h"

#include "Deadfall.h"
#include "DeadfallGameMode.h"
#include "DeadfallSoundSynthesizer.h"
#include "DeadfallZombie.h"

#include "Components/BoxComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DeadfallVfx.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

// Named (not anonymous) so nothing collides with other .cpp files in unity builds.
namespace DeadfallDefensePrivate
{
	const int32 MaxLevel = 3;

	const float SellRefundFactor = 0.6f;

	// Geometry (cm). Collider sizes are full dimensions.
	const float SentryHeadHeightCm = 118.f;
	const float FlamerHeadHeightCm = 108.f;
	const float MuzzleForwardCm = 60.f;
	const float TeslaEmitterHeightCm = 175.f;
	const float BarricadeEmitterHeightCm = 70.f;
	const FVector BarricadeBoxSize(160.f, 52.f, 70.f);
	const FVector TurretBoxSize(58.f, 58.f, 80.f);

	// Behaviour.
	const float RetargetInterval = 0.12f;
	const float IdleScanInterval = 0.15f;
	const float SentryTurnRateDeg = 260.f;
	const float SentryAimToleranceDeg = 6.f;
	const float SentryIdleSweepDeg = 35.f;
	const float SentryIdleSweepSpeed = 0.7f;
	const float FlamerTurnRateDeg = 170.f;
	const float FlamerAimToleranceDeg = 10.f;
	const float FlamerConeAngleDeg = 35.f; // full cone angle
	const int32 FlamerJetRays = 8;
	const float TeslaHopRangeCm = 900.f;
	const float TeslaHopFalloff = 0.85f;
	const int32 LightningSegments = 6;
	const int32 BarricadeMaxShockTargets = 3;
	const float BarricadeShockSlow = 1.4f;
	const float BarricadeRetaliationFactor = 0.65f;

	// Light (candelas).
	const float LightDecaySpeed = 16.f;
	const float LightRadiusCm = 1100.f;
	const float SentryFlashCd = 260.f;
	const float FlamerFlashCd = 520.f;
	const float TeslaFlashCd = 780.f;
	const float BarricadeFlashCd = 380.f;
	const float BuildFlashCd = 320.f;
	const float UpgradeFlashCd = 600.f;
	const float ExplosionFlashCd = 3200.f;
	const float ExplosionFlashSeconds = 0.35f;

	const FLinearColor SentryMuzzleColor(0.6f, 1.f, 0.35f);
	const FLinearColor TeslaColor(0.1f, 0.85f, 1.f);
	const FLinearColor FlamerColor(1.f, 0.45f, 0.08f);
	const FLinearColor BarricadeColor(0.2f, 0.45f, 1.f);
	const FLinearColor AmberColor(1.f, 0.62f, 0.05f);
	const FLinearColor GoldColor(1.f, 0.8f, 0.15f);
	const FLinearColor ExplosionColor(1.f, 0.55f, 0.15f);

	const FColor LaserColor(40, 255, 70);
	const FColor StandbyLaserColor(0, 90, 30);
	const FColor TracerColor(255, 225, 90);
	const FColor ArcColor(60, 225, 255);
	const FColor ArcCoreColor(225, 250, 255);
	const FColor FlameColors[3] = { FColor(255, 110, 20), FColor(255, 170, 30), FColor(255, 230, 90) };

	ADeadfallGameMode* GetGameMode(const UObject* Context)
	{
		const UWorld* World = Context ? Context->GetWorld() : nullptr;
		return World ? Cast<ADeadfallGameMode>(World->GetAuthGameMode()) : nullptr;
	}

	UDeadfallSoundSynthesizer* GetSynth(const UObject* Context)
	{
		ADeadfallGameMode* GM = GetGameMode(Context);
		return GM ? GM->GetSoundSynth() : nullptr;
	}
}

ADeadfallDefense::ADeadfallDefense()
{
	using namespace DeadfallDefensePrivate;

	PrimaryActorTick.bCanEverTick = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	BaseMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BaseMesh"));
	BaseMesh->SetupAttachment(SceneRoot);
	BaseMesh->SetMobility(EComponentMobility::Movable);
	BaseMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	// Attached to the root (not the base mesh) so its yaw is relative to the actor.
	HeadMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HeadMesh"));
	HeadMesh->SetupAttachment(SceneRoot);
	HeadMesh->SetMobility(EComponentMobility::Movable);
	HeadMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	HeadMesh->SetRelativeLocation(FVector(0.f, 0.f, SentryHeadHeightCm));

	LevelRingMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("LevelRingMesh"));
	LevelRingMesh->SetupAttachment(SceneRoot);
	LevelRingMesh->SetMobility(EComponentMobility::Movable);
	LevelRingMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	LevelRingMesh->SetCastShadow(false);
	LevelRingMesh->SetRelativeLocation(FVector(0.f, 0.f, 1.5f));
	LevelRingMesh->SetRelativeScale3D(FVector(1.5f, 1.5f, 0.02f));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> RingMeshFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (RingMeshFinder.Succeeded())
	{
		LevelRingMesh->SetStaticMesh(RingMeshFinder.Object);
	}
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> RingMaterialFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (RingMaterialFinder.Succeeded())
	{
		LevelRingMesh->SetMaterial(0, RingMaterialFinder.Object);
	}

	ActionLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("ActionLight"));
	ActionLight->SetupAttachment(SceneRoot);
	ActionLight->SetMobility(EComponentMobility::Movable);
	ActionLight->IntensityUnits = ELightUnits::Candelas;
	ActionLight->Intensity = 0.f;
	ActionLight->AttenuationRadius = LightRadiusCm;
	ActionLight->CastShadows = false;
	ActionLight->SetRelativeLocation(FVector(0.f, 0.f, SentryHeadHeightCm));
	ActionLight->SetVisibility(false);

	BlockCollider = CreateDefaultSubobject<UBoxComponent>(TEXT("BlockCollider"));
	BlockCollider->SetupAttachment(SceneRoot);
	BlockCollider->InitBoxExtent(TurretBoxSize * 0.5f);
	BlockCollider->SetRelativeLocation(FVector(0.f, 0.f, TurretBoxSize.Z * 0.5f));
	BlockCollider->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	BlockCollider->SetCollisionObjectType(ECC_WorldDynamic);
	BlockCollider->SetCollisionResponseToAllChannels(ECR_Block);
	BlockCollider->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
}

// ============================================================================
// Setup / economy
// ============================================================================

void ADeadfallDefense::InitDefense(EDeadfallDefenseType InType, int32 InPadIndex)
{
	using namespace DeadfallDefensePrivate;

	DefenseType = InType;
	PadIndex = InPadIndex;
	Level = 1;
	Kills = 0;

	const FDeadfallDefenseConfig& Cfg = DeadfallConfig::GetDefenseConfig(InType);

	// ---- Meshes -----------------------------------------------------------
	const TCHAR* CubeShape = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TCHAR* BaseShape = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");

	FVector BoxSize = TurretBoxSize;
	FVector RingScale(1.5f, 1.5f, 0.02f);
	bHasHead = false;

	switch (InType)
	{
	case EDeadfallDefenseType::Barricade:
		BoxSize = BarricadeBoxSize;
		RingScale = FVector(2.0f, 0.95f, 0.02f);
		BaseShape = CubeShape;
		break;

	case EDeadfallDefenseType::Flamer:
		HeadHeightCm = FlamerHeadHeightCm;
		bHasHead = true;
		break;

	case EDeadfallDefenseType::Sentry:
		HeadHeightCm = SentryHeadHeightCm;
		bHasHead = true;
		break;

	default:
		break;
	}

	// Mesh paths and name hints live in the defense table (split base/head for Sentry and Flamer).
	const FString Folder(DeadfallConfig::DefenseAssetFolder);
	UStaticMesh* BaseAsset = DeadfallAssets::LoadStaticMesh(Cfg.BaseAssetPath, Folder, Cfg.BaseHint, BaseShape);
	UStaticMesh* HeadAsset = bHasHead ? DeadfallAssets::LoadStaticMesh(Cfg.HeadAssetPath, Folder, Cfg.HeadHint, CubeShape) : nullptr;

	if (!BaseAsset)
	{
		UE_LOG(LogDeadfall, Warning, TEXT("ADeadfallDefense: no base mesh for defense type %d"), static_cast<int32>(InType));
	}
	BaseMesh->SetStaticMesh(BaseAsset);

	// Resolved here (runtime), not per tick: SetHeadYaw only reads the stored value.
	HeadAssetYawOffset = 0.f;

	if (bHasHead)
	{
		// Engine placeholder shapes need no import correction.
		const bool bImportedHead = HeadAsset && !HeadAsset->GetPathName().StartsWith(TEXT("/Engine/"));
		if (bImportedHead)
		{
			HeadAssetYawOffset = DeadfallAssets::GetNormalizedAssetForwardYawOffset();
		}

		HeadMesh->SetStaticMesh(HeadAsset);
		HeadMesh->SetRelativeLocation(FVector(0.f, 0.f, HeadHeightCm));
		HeadMesh->SetHiddenInGame(false);
		HeadMesh->SetVisibility(true);
		SetHeadYaw(0.f);

		if (HeadAsset)
		{
			const FBox HeadBox = HeadAsset->GetBoundingBox();
			UE_LOG(LogDeadfall, Log, TEXT("ADeadfallDefense: type=%d head mesh '%s' bounds Min=(%s) Max=(%s) forwardYaw=%.1f HeadMeshYawCorrection=%.1f -> head mesh yaw correction %.1f"),
				static_cast<int32>(InType), *HeadAsset->GetName(), *HeadBox.Min.ToString(), *HeadBox.Max.ToString(),
				HeadAssetYawOffset, HeadMeshYawCorrection, HeadAssetYawOffset + HeadMeshYawCorrection);
		}
		else
		{
			UE_LOG(LogDeadfall, Warning, TEXT("ADeadfallDefense: no head mesh for defense type %d"), static_cast<int32>(InType));
		}
	}
	else
	{
		HeadMesh->SetStaticMesh(nullptr);
		HeadMesh->SetVisibility(false);
	}

	// ---- Collision --------------------------------------------------------
	BlockCollider->SetBoxExtent(BoxSize * 0.5f);
	BlockCollider->SetRelativeLocation(FVector(0.f, 0.f, BoxSize.Z * 0.5f));

	// ---- Stats ------------------------------------------------------------
	BaseMaxHp = Cfg.MaxHp;
	BaseDamage = Cfg.Damage;
	BaseFireRate = Cfg.FireRate;
	BaseRangeCm = Cfg.RangeCm;
	BaseBurnDps = Cfg.BurnDps;
	BurnDuration = Cfg.BurnDuration;
	BaseTeslaChains = Cfg.TeslaChains;
	SlowDuration = Cfg.SlowDuration;

	InvestedCredits = Cfg.Price;
	ApplyLevelStats(/*bFullHeal=*/ true);

	FireCooldown = 0.f;
	RetargetCooldown = 0.f;
	IdleTime = 0.f;
	CurrentTarget = nullptr;

	// ---- Level ring -------------------------------------------------------
	LevelRingMesh->SetRelativeScale3D(RingScale);
	UMaterialInterface* RingBase = RingMaterialOverride ? RingMaterialOverride.Get() : LevelRingMesh->GetMaterial(0);
	if (RingBase)
	{
		LevelRingMID = UMaterialInstanceDynamic::Create(RingBase, this);
		LevelRingMesh->SetMaterial(0, LevelRingMID);
	}
	UpdateLevelRing();

	// ---- Feedback ---------------------------------------------------------
	FlashActionLight(GetTypeColor(), BuildFlashCd, GetActorLocation() + FVector(0.f, 0.f, 90.f));
	if (UDeadfallSoundSynthesizer* Synth = GetSynth(this))
	{
		Synth->PlayBuildPlace();
	}

	bInitialized = true;
	bDestroyed = false;

	UE_LOG(LogDeadfall, Log, TEXT("Defense built: type=%d pad=%d hp=%.0f dmg=%.1f range=%.0fcm"),
		static_cast<int32>(InType), InPadIndex, MaxHp, Damage, RangeCm);
}

void ADeadfallDefense::ApplyLevelStats(bool bFullHeal)
{
	float DamageMul = 1.f;
	float RangeMul = 1.f;
	float FireRateMul = 1.f;
	float HpMul = 1.f;

	// Multipliers are relative to level-1 stats, not cumulative.
	if (Level == 2)
	{
		DamageMul = 1.45f;
		RangeMul = 1.15f;
		FireRateMul = 1.20f;
		HpMul = 1.35f;
	}
	else if (Level >= 3)
	{
		DamageMul = 1.95f;
		RangeMul = 1.30f;
		FireRateMul = 1.40f;
		HpMul = 1.80f;
	}

	Damage = BaseDamage * DamageMul;
	RangeCm = BaseRangeCm * RangeMul;
	FireRate = BaseFireRate * FireRateMul;
	MaxHp = BaseMaxHp * HpMul;

	const bool bOverdrive = Level >= 3;
	TeslaChains = BaseTeslaChains + ((bOverdrive && DefenseType == EDeadfallDefenseType::Tesla) ? 1 : 0);
	BurnDps = BaseBurnDps * ((bOverdrive && DefenseType == EDeadfallDefenseType::Flamer) ? 1.35f : 1.f);

	Hp = bFullHeal ? MaxHp : FMath::Min(Hp, MaxHp);
}

float ADeadfallDefense::GetHpRatio() const
{
	return MaxHp > 0.f ? FMath::Clamp(Hp / MaxHp, 0.f, 1.f) : 0.f;
}

int32 ADeadfallDefense::GetUpgradeCost() const
{
	using namespace DeadfallDefensePrivate;

	if (Level >= MaxLevel)
	{
		return 0;
	}
	const FDeadfallDefenseConfig& Cfg = DeadfallConfig::GetDefenseConfig(DefenseType);
	return Level <= 1 ? Cfg.UpgradeCostLv2 : Cfg.UpgradeCostLv3;
}

int32 ADeadfallDefense::GetSellRefund() const
{
	return FMath::RoundToInt(InvestedCredits * DeadfallDefensePrivate::SellRefundFactor);
}

bool ADeadfallDefense::Upgrade()
{
	using namespace DeadfallDefensePrivate;

	if (!bInitialized || bDestroyed || !IsAlive() || Level >= MaxLevel)
	{
		return false;
	}

	InvestedCredits += GetUpgradeCost();
	++Level;
	ApplyLevelStats(/*bFullHeal=*/ true);
	UpdateLevelRing();

	FlashActionLight(Level >= MaxLevel ? GoldColor : AmberColor, UpgradeFlashCd, GetActorLocation() + FVector(0.f, 0.f, 110.f));
	if (UDeadfallSoundSynthesizer* Synth = GetSynth(this))
	{
		Synth->PlayBuildUpgrade();
	}

	UE_LOG(LogDeadfall, Log, TEXT("Defense on pad %d upgraded to Lv.%d"), PadIndex, Level);
	return true;
}

void ADeadfallDefense::Repair()
{
	if (!bDestroyed)
	{
		Hp = MaxHp;
	}
}

// ============================================================================
// Damage / destruction
// ============================================================================

float ADeadfallDefense::TakeDefenseDamage(float Amount, ADeadfallZombie* Attacker)
{
	using namespace DeadfallDefensePrivate;

	if (bDestroyed || !IsAlive() || Amount <= 0.f)
	{
		return 0.f;
	}

	Hp = FMath::Max(0.f, Hp - Amount);

	// Electrified barricades bite back.
	float ShockDealt = 0.f;
	if (DefenseType == EDeadfallDefenseType::Barricade && IsValid(Attacker) && Attacker->IsAlive())
	{
		ShockDealt = Damage * BarricadeRetaliationFactor;

		const FVector From = GetEmitterLocation();
		const FVector To = Attacker->GetChestLocation();
		DrawLightningBolt(From, To, ArcColor, 3.f, 0.14f);
		FlashActionLight(BarricadeColor, BarricadeFlashCd, From);

		Attacker->ApplySlow(BarricadeShockSlow);
		DamageZombie(Attacker, ShockDealt, (To - From).GetSafeNormal(), TEXT("barricade"));
	}

	if (Hp <= 0.f)
	{
		Explode();
	}
	return ShockDealt;
}

void ADeadfallDefense::Explode()
{
	using namespace DeadfallDefensePrivate;

	if (bDestroyed)
	{
		return;
	}
	bDestroyed = true;
	SetActorTickEnabled(false);

	const FVector Location = GetActorLocation() + FVector(0.f, 0.f, 60.f);

	if (UWorld* World = GetWorld())
	{
		// Standalone light, so the flash outlives this actor.
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (APointLight* Flash = World->SpawnActor<APointLight>(Location, FRotator::ZeroRotator, SpawnParams))
		{
			if (UPointLightComponent* FlashLight = Cast<UPointLightComponent>(Flash->GetLightComponent()))
			{
				FlashLight->IntensityUnits = ELightUnits::Candelas;
				FlashLight->SetMobility(EComponentMobility::Movable);
				FlashLight->SetCastShadows(false);
				FlashLight->SetAttenuationRadius(LightRadiusCm * 1.6f);
				FlashLight->SetLightColor(ExplosionColor);
				FlashLight->SetIntensity(ExplosionFlashCd);
				FlashLight->MarkRenderStateDirty();
			}
			Flash->SetLifeSpan(ExplosionFlashSeconds);
		}

		if (ADeadfallGameMode* VfxGM = GetGameMode(this))
		{
			if (ADeadfallVfxManager* Vfx = VfxGM->GetVfx())
			{
				const FLinearColor BlastCore(1.0f, 0.62f, 0.14f, 1.0f);
				const FLinearColor BlastOuter(1.0f, 0.25f, 0.05f, 1.0f);
				Vfx->SpawnOrb(Location, 24.f, 160.f, BlastCore, 16.f, ExplosionFlashSeconds * 0.85f, FVector(0.f, 0.f, 55.f));
				Vfx->SpawnShockwave(Location + FVector(0.f, 0.f, 12.f), 25.f, 240.f, BlastOuter, 12.f, ExplosionFlashSeconds);
				Vfx->SpawnFlashLight(Location + FVector(0.f, 0.f, 30.f), ExplosionColor, ExplosionFlashCd, LightRadiusCm * 1.6f, ExplosionFlashSeconds);
			}
		}
	}

	UE_LOG(LogDeadfall, Log, TEXT("Defense on pad %d destroyed (kills=%d)"), PadIndex, Kills);

	if (ADeadfallGameMode* GM = GetGameMode(this))
	{
		if (UDeadfallSoundSynthesizer* Synth = GM->GetSoundSynth())
		{
			Synth->PlayExplosion(Location);
		}
		GM->OnDefenseDestroyed(PadIndex);
	}

	Destroy();
}

bool ADeadfallDefense::DamageZombie(ADeadfallZombie* Zombie, float Amount, const FVector& HitDir, const TCHAR* SourceTag)
{
	if (!IsValid(Zombie) || !Zombie->IsAlive())
	{
		return false;
	}

	Zombie->ApplyZombieDamage(Amount, /*bHeadshot=*/ false, Zombie->GetChestLocation(), HitDir, /*bFromTurret=*/ true, FString(SourceTag));

	// Kill detection goes through IsAlive(), so it does not depend on ApplyZombieDamage's return value.
	if (!Zombie->IsAlive())
	{
		++Kills;
		return true;
	}
	return false;
}

// ============================================================================
// Tick
// ============================================================================

void ADeadfallDefense::Tick(float DeltaSeconds)
{
	using namespace DeadfallDefensePrivate;

	Super::Tick(DeltaSeconds);

	if (!bInitialized || bDestroyed)
	{
		return;
	}

	// Fade the fire flash.
	if (LightIntensity > 0.f)
	{
		LightIntensity = FMath::FInterpTo(LightIntensity, 0.f, DeltaSeconds, LightDecaySpeed);
		if (LightIntensity < 5.f)
		{
			LightIntensity = 0.f;
			ActionLight->SetVisibility(false);
		}
		ActionLight->SetIntensity(LightIntensity);
	}

	// Overdrive ring pulses between gold and cyan.
	if (Level >= MaxLevel && LevelRingMID)
	{
		const float Pulse = 0.5f + 0.5f * FMath::Sin(static_cast<float>(GetWorld()->GetTimeSeconds()) * 5.f);
		FLinearColor RingColor = FMath::Lerp(GoldColor, TeslaColor, Pulse) * (1.2f + 0.8f * Pulse);
		RingColor.A = 1.f;
		LevelRingMID->SetVectorParameterValue(RingColorParamName, RingColor);
	}

	FireCooldown = FMath::Max(0.f, FireCooldown - DeltaSeconds);

	switch (DefenseType)
	{
	case EDeadfallDefenseType::Sentry:    TickSentry(DeltaSeconds);    break;
	case EDeadfallDefenseType::Tesla:     TickTesla(DeltaSeconds);     break;
	case EDeadfallDefenseType::Flamer:    TickFlamer(DeltaSeconds);    break;
	case EDeadfallDefenseType::Barricade: TickBarricade(DeltaSeconds); break;
	default: break;
	}
}

void ADeadfallDefense::TickSentry(float DeltaSeconds)
{
	using namespace DeadfallDefensePrivate;

	RefreshTarget(DeltaSeconds);

	ADeadfallGameMode* VfxGM = GetGameMode(this);
	ADeadfallVfxManager* Vfx = VfxGM ? VfxGM->GetVfx() : nullptr;
	ADeadfallZombie* Target = CurrentTarget.Get();

	if (!Target)
	{
		// Standby: slow sweep with a faint laser.
		IdleTime += DeltaSeconds;
		const float DesiredYaw = SentryIdleSweepDeg * FMath::Sin(IdleTime * SentryIdleSweepSpeed);
		const float Delta = FMath::FindDeltaAngleDegrees(HeadYawOffset, DesiredYaw);
		const float MaxStep = 60.f * DeltaSeconds;
		SetHeadYaw(HeadYawOffset + FMath::Clamp(Delta, -MaxStep, MaxStep));

		if (Vfx)
		{
			const FVector Muzzle = GetMuzzleLocation();
			Vfx->SpawnBeam(Muzzle, Muzzle + GetHeadForward() * (RangeCm * 0.45f), 0.45f, FLinearColor(StandbyLaserColor), 4.5f, 0.07f);
		}
		return;
	}

	const FVector AimPoint = Target->GetChestLocation();
	const float YawError = TurnHeadToward(AimPoint, SentryTurnRateDeg, DeltaSeconds);
	const FVector Muzzle = GetMuzzleLocation();

	// Laser sight follows the head, so it visibly swings onto the target.
	FVector LaserEnd = Muzzle + GetHeadForward() * FVector::Dist2D(Muzzle, AimPoint);
	LaserEnd.Z = AimPoint.Z;
	if (Vfx)
	{
		Vfx->SpawnBeam(Muzzle, LaserEnd, 0.65f, FLinearColor(LaserColor), 7.5f, 0.07f);
	}

	if (FireCooldown > 0.f || YawError > SentryAimToleranceDeg)
	{
		return;
	}
	FireCooldown = 1.f / FMath::Max(FireRate, 0.01f);

	if (Vfx)
	{
		const FLinearColor TracerLin(TracerColor);
		Vfx->SpawnBeam(Muzzle, AimPoint, 1.1f, TracerLin, 16.0f, 0.06f);
		Vfx->SpawnOrb(AimPoint, 4.f, 14.f, TracerLin, 14.0f, 0.09f);
	}
	FlashActionLight(SentryMuzzleColor, SentryFlashCd, Muzzle);
	if (UDeadfallSoundSynthesizer* Synth = GetSynth(this))
	{
		Synth->PlayTurretShot(DefenseType, Muzzle);
	}

	if (DamageZombie(Target, Damage, (AimPoint - Muzzle).GetSafeNormal(), TEXT("sentry")))
	{
		CurrentTarget = nullptr;
		RetargetCooldown = 0.f;
	}
}

void ADeadfallDefense::TickTesla(float DeltaSeconds)
{
	using namespace DeadfallDefensePrivate;

	if (FireCooldown > 0.f)
	{
		return;
	}

	ADeadfallZombie* First = FindNearestZombie(GetActorLocation(), RangeCm);
	if (!First)
	{
		FireCooldown = IdleScanInterval;
		return;
	}
	FireCooldown = 1.f / FMath::Max(FireRate, 0.01f);

	// Nearest zombie to the coil, then hop zombie-to-zombie.
	TArray<ADeadfallZombie*> Chain;
	Chain.Add(First);
	while (Chain.Num() < TeslaChains)
	{
		ADeadfallZombie* Next = FindNearestZombie(Chain.Last()->GetActorLocation(), TeslaHopRangeCm, &Chain);
		if (!Next)
		{
			break;
		}
		Chain.Add(Next);
	}

	const FVector Emitter = GetEmitterLocation();
	FVector From = Emitter;
	for (int32 Hop = 0; Hop < Chain.Num(); ++Hop)
	{
		ADeadfallZombie* Zombie = Chain[Hop];
		const FVector To = Zombie->GetChestLocation();

		DrawLightningBolt(From, To, ArcColor, 4.f, 0.16f);
		Zombie->ApplySlow(SlowDuration);
		DamageZombie(Zombie, Damage * FMath::Pow(TeslaHopFalloff, static_cast<float>(Hop)), (To - From).GetSafeNormal(), TEXT("tesla"));

		From = To;
	}

	FlashActionLight(TeslaColor, TeslaFlashCd, Emitter);
	if (UDeadfallSoundSynthesizer* Synth = GetSynth(this))
	{
		Synth->PlayTurretShot(DefenseType, Emitter);
	}
}

void ADeadfallDefense::TickFlamer(float DeltaSeconds)
{
	using namespace DeadfallDefensePrivate;

	RefreshTarget(DeltaSeconds);

	ADeadfallZombie* Target = CurrentTarget.Get();
	if (!Target)
	{
		return;
	}

	const float YawError = TurnHeadToward(Target->GetChestLocation(), FlamerTurnRateDeg, DeltaSeconds);
	if (FireCooldown > 0.f || YawError > FlamerAimToleranceDeg)
	{
		return;
	}
	FireCooldown = 1.f / FMath::Max(FireRate, 0.01f);

	ADeadfallGameMode* VfxGM = GetGameMode(this);
	ADeadfallVfxManager* Vfx = VfxGM ? VfxGM->GetVfx() : nullptr;
	const FVector Pivot = HeadMesh->GetComponentLocation();
	const FVector Muzzle = GetMuzzleLocation();
	const FVector Forward = GetHeadForward();
	const float HalfAngleRad = FMath::DegreesToRadians(FlamerConeAngleDeg * 0.5f);

	// Flame jet.
	if (Vfx)
	{
		for (int32 Ray = 0; Ray < FlamerJetRays; ++Ray)
		{
			const FVector Dir = FMath::VRandCone(Forward, HalfAngleRad);
			const FVector End = Muzzle + Dir * (RangeCm * FMath::FRandRange(0.55f, 1.f));
			const FLinearColor FlameLin(FlameColors[Ray % UE_ARRAY_COUNT(FlameColors)]);
			Vfx->SpawnBeam(Muzzle, End, FMath::FRandRange(5.5f, 8.5f), FlameLin, 12.f, 0.16f);
			Vfx->SpawnOrb(End, 12.f, 42.f, FlameLin, 11.f, 0.22f, Forward * 180.f + FVector(0.f, 0.f, 50.f));
		}
	}

	// Everything alive inside the cone burns. Measured from the head pivot so zombies hugging the muzzle still count.
	TArray<ADeadfallZombie*> InRange;
	GatherZombiesInRange(GetActorLocation(), RangeCm, InRange);
	const float CosHalfAngle = FMath::Cos(HalfAngleRad);
	for (ADeadfallZombie* Zombie : InRange)
	{
		const FVector ToZombie = (Zombie->GetActorLocation() - Pivot).GetSafeNormal2D();
		if (FVector::DotProduct(Forward, ToZombie) < CosHalfAngle)
		{
			continue;
		}
		Zombie->ApplyBurn(BurnDps, BurnDuration);
		DamageZombie(Zombie, Damage, ToZombie, TEXT("flamer"));
	}

	FlashActionLight(FlamerColor, FlamerFlashCd, Muzzle + Forward * 80.f);
	if (UDeadfallSoundSynthesizer* Synth = GetSynth(this))
	{
		Synth->PlayTurretShot(DefenseType, Muzzle);
	}
}

void ADeadfallDefense::TickBarricade(float DeltaSeconds)
{
	using namespace DeadfallDefensePrivate;

	if (FireCooldown > 0.f)
	{
		return;
	}

	TArray<ADeadfallZombie*> InRange;
	GatherZombiesInRange(GetActorLocation(), RangeCm, InRange);
	if (InRange.Num() == 0)
	{
		FireCooldown = IdleScanInterval;
		return;
	}
	FireCooldown = 1.f / FMath::Max(FireRate, 0.01f);

	const FVector Emitter = GetEmitterLocation();
	const int32 NumTargets = FMath::Min(InRange.Num(), BarricadeMaxShockTargets);
	for (int32 Index = 0; Index < NumTargets; ++Index)
	{
		ADeadfallZombie* Zombie = InRange[Index];
		const FVector To = Zombie->GetChestLocation();

		DrawLightningBolt(Emitter, To, ArcColor, 3.f, 0.14f);
		Zombie->ApplySlow(BarricadeShockSlow);
		DamageZombie(Zombie, Damage, (To - Emitter).GetSafeNormal(), TEXT("barricade"));
	}

	FlashActionLight(BarricadeColor, BarricadeFlashCd, Emitter);
	if (UDeadfallSoundSynthesizer* Synth = GetSynth(this))
	{
		Synth->PlayTurretShot(DefenseType, Emitter);
	}
}

// ============================================================================
// Targeting
// ============================================================================

ADeadfallZombie* ADeadfallDefense::FindNearestZombie(const FVector& Origin, float Range, const TArray<ADeadfallZombie*>* Exclude) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	ADeadfallZombie* Best = nullptr;
	double BestDistSq = FMath::Square(static_cast<double>(Range));

	for (TActorIterator<ADeadfallZombie> It(World); It; ++It)
	{
		ADeadfallZombie* Zombie = *It;
		if (!IsValid(Zombie) || !Zombie->IsAlive())
		{
			continue;
		}
		if (Exclude && Exclude->Contains(Zombie))
		{
			continue;
		}

		const double DistSq = FVector::DistSquared2D(Origin, Zombie->GetActorLocation());
		if (DistSq <= BestDistSq)
		{
			BestDistSq = DistSq;
			Best = Zombie;
		}
	}
	return Best;
}

void ADeadfallDefense::GatherZombiesInRange(const FVector& Origin, float Range, TArray<ADeadfallZombie*>& OutSortedNearestFirst) const
{
	OutSortedNearestFirst.Reset();

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const double RangeSq = FMath::Square(static_cast<double>(Range));
	for (TActorIterator<ADeadfallZombie> It(World); It; ++It)
	{
		ADeadfallZombie* Zombie = *It;
		if (IsValid(Zombie) && Zombie->IsAlive() && FVector::DistSquared2D(Origin, Zombie->GetActorLocation()) <= RangeSq)
		{
			OutSortedNearestFirst.Add(Zombie);
		}
	}

	// TArray::Sort dereferences pointer elements for the predicate.
	OutSortedNearestFirst.Sort([&Origin](const ADeadfallZombie& A, const ADeadfallZombie& B)
	{
		return FVector::DistSquared2D(Origin, A.GetActorLocation()) < FVector::DistSquared2D(Origin, B.GetActorLocation());
	});
}

void ADeadfallDefense::RefreshTarget(float DeltaSeconds)
{
	using namespace DeadfallDefensePrivate;

	RetargetCooldown -= DeltaSeconds;

	const FVector Origin = GetActorLocation();
	ADeadfallZombie* Target = CurrentTarget.Get();
	if (Target && (!Target->IsAlive() || FVector::DistSquared2D(Origin, Target->GetActorLocation()) > FMath::Square(static_cast<double>(RangeCm))))
	{
		CurrentTarget = nullptr;
	}

	// Periodic rescan also switches to a closer zombie when one shows up.
	if (RetargetCooldown <= 0.f)
	{
		CurrentTarget = FindNearestZombie(Origin, RangeCm);
		RetargetCooldown = RetargetInterval;
	}
}

// ============================================================================
// Head aiming
// ============================================================================

void ADeadfallDefense::SetHeadYaw(float NewYawOffset)
{
	HeadYawOffset = FRotator3f::NormalizeAxis(NewYawOffset);

	// Logical aim (GetHeadForward) is HeadYawOffset alone; the two corrections only line the mesh up with it.
	HeadMesh->SetRelativeRotation(FRotator(0.f, HeadYawOffset + HeadAssetYawOffset + HeadMeshYawCorrection, 0.f));
}

float ADeadfallDefense::TurnHeadToward(const FVector& WorldTarget, float DegreesPerSecond, float DeltaSeconds)
{
	const FVector ToTarget = WorldTarget - HeadMesh->GetComponentLocation();
	if (ToTarget.SizeSquared2D() < 1.0)
	{
		return 0.f;
	}

	const float WorldYaw = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(ToTarget.Y, ToTarget.X)));
	const float DesiredYaw = FRotator3f::NormalizeAxis(WorldYaw - static_cast<float>(GetActorRotation().Yaw));

	const float Delta = FMath::FindDeltaAngleDegrees(HeadYawOffset, DesiredYaw);
	const float MaxStep = DegreesPerSecond * DeltaSeconds;
	const float Step = FMath::Clamp(Delta, -MaxStep, MaxStep);

	SetHeadYaw(HeadYawOffset + Step);
	return FMath::Abs(Delta - Step);
}

FVector ADeadfallDefense::GetHeadForward() const
{
	return FRotator(0.f, static_cast<float>(GetActorRotation().Yaw) + HeadYawOffset, 0.f).Vector();
}

FVector ADeadfallDefense::GetMuzzleLocation() const
{
	return HeadMesh->GetComponentLocation() + GetHeadForward() * DeadfallDefensePrivate::MuzzleForwardCm;
}

FVector ADeadfallDefense::GetEmitterLocation() const
{
	using namespace DeadfallDefensePrivate;

	switch (DefenseType)
	{
	case EDeadfallDefenseType::Tesla:     return GetActorLocation() + FVector(0.f, 0.f, TeslaEmitterHeightCm);
	case EDeadfallDefenseType::Barricade: return GetActorLocation() + FVector(0.f, 0.f, BarricadeEmitterHeightCm);
	default:                              return GetMuzzleLocation();
	}
}

// ============================================================================
// Presentation
// ============================================================================

void ADeadfallDefense::FlashActionLight(const FLinearColor& Color, float Intensity, const FVector& WorldLocation)
{
	LightIntensity = Intensity;
	ActionLight->SetWorldLocation(WorldLocation);
	ActionLight->SetLightColor(Color);
	ActionLight->SetIntensity(Intensity);
	ActionLight->SetVisibility(true);
}

void ADeadfallDefense::DrawLightningBolt(const FVector& From, const FVector& To, const FColor& Color, float Thickness, float LifeTime) const
{
	using namespace DeadfallDefensePrivate;

	ADeadfallGameMode* VfxGM = GetGameMode(this);
	ADeadfallVfxManager* Vfx = VfxGM ? VfxGM->GetVfx() : nullptr;
	const FVector Axis = To - From;
	const float Length = static_cast<float>(Axis.Size());
	if (!Vfx || Length < 1.f)
	{
		return;
	}

	const float Jitter = FMath::Min(Length * 0.12f, 45.f);
	Vfx->SpawnLightning(From, To, LightningSegments, Jitter, FMath::Max(Thickness * 0.45f, 0.8f), FLinearColor(Color), 18.0f, LifeTime);
}

FLinearColor ADeadfallDefense::GetTypeColor() const
{
	return DeadfallConfig::GetDefenseConfig(DefenseType).AccentColor;
}

void ADeadfallDefense::UpdateLevelRing()
{
	using namespace DeadfallDefensePrivate;

	if (!LevelRingMID)
	{
		return;
	}

	// Lv.1 dim type colour, Lv.2 bright amber, Lv.3 gold (then pulsed gold/cyan in Tick).
	FLinearColor RingColor;
	if (Level <= 1)
	{
		RingColor = GetTypeColor() * 0.35f;
	}
	else if (Level == 2)
	{
		RingColor = AmberColor * 1.6f;
	}
	else
	{
		RingColor = GoldColor * 2.f;
	}
	RingColor.A = 1.f;

	LevelRingMID->SetVectorParameterValue(RingColorParamName, RingColor);
}
