// DEADFALL UE5 - dynamic dusk storm & practical lighting director.

#include "DeadfallStormDirector.h"

#include "DeadfallGameMode.h"
#include "DeadfallSoundSynthesizer.h"
#include "DeadfallVfx.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Light.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Camera/PlayerCameraManager.h"

namespace DeadfallStormPrivate
{
	const int32 RainDropCount = 84;
	const float RainHalfSpanCm = 800.f;
	const float RainHalfHeightCm = 450.f;
	const float RainMinSpeed = 1350.f;
	const float RainMaxSpeed = 1750.f;
	const FVector RainWindVelocity(120.f, -210.f, 0.f);
	const FVector RainStreakScale(0.008f, 0.008f, 0.55f);
	const FRotator RainStreakRotation(-10.f, 25.f, 0.f);

	const float LightningMinInterval = 14.f;
	const float LightningMaxInterval = 26.f;
	const float LightningDuration = 0.68f;
	const float ThunderMinDelay = 0.55f;
	const float ThunderMaxDelay = 1.45f;
	const FLinearColor LightningTint(0.70f, 0.84f, 1.0f, 1.0f);

	const TCHAR* RainMatPath = TEXT("/Game/Deadfall/Materials/M_Rain_Streak.M_Rain_Streak");
	const TCHAR* HoloMatPath = TEXT("/Game/Deadfall/Materials/M_Hologram_Cyan.M_Hologram_Cyan");
	const TCHAR* BasicMatPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
	const TCHAR* CylinderPath = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");

	FString GetSearchableActorName(const AActor* Target)
	{
		if (!Target)
		{
			return FString();
		}
#if WITH_EDITOR
		return Target->GetActorLabel();
#else
		return Target->GetName();
#endif
	}

	bool ActorMatchesKey(const AActor* Target, const FName TagKey, const TCHAR* NameSubstring)
	{
		if (!Target)
		{
			return false;
		}
		if (Target->ActorHasTag(TagKey))
		{
			return true;
		}
		return GetSearchableActorName(Target).Contains(NameSubstring, ESearchCase::IgnoreCase);
	}

	/** Double-pulse atmospheric lightning envelope normalized 0..1. */
	float EvalLightningPulse(float T)
	{
		if (T < 0.08f)
		{
			return FMath::Clamp(T / 0.08f, 0.f, 1.f) * 0.72f;
		}
		if (T < 0.15f)
		{
			return FMath::Lerp(0.72f, 0.12f, (T - 0.08f) / 0.07f);
		}
		if (T < 0.33f)
		{
			const float U = (T - 0.15f) / 0.18f;
			return (U < 0.35f) ? FMath::Lerp(0.12f, 1.0f, U / 0.35f) : FMath::Lerp(1.0f, 0.45f, (U - 0.35f) / 0.65f);
		}
		if (T < LightningDuration)
		{
			const float U = (T - 0.33f) / (LightningDuration - 0.33f);
			return 0.45f * FMath::Square(1.f - U);
		}
		return 0.f;
	}
}

ADeadfallStormDirector::ADeadfallStormDirector()
{
	PrimaryActorTick.bCanEverTick = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
}

void ADeadfallStormDirector::BeginPlay()
{
	Super::BeginPlay();

	NextLightningTimer = FMath::FRandRange(8.f, 15.f);
	BuildRainPool();
	DiscoverWorldLights();
}

void ADeadfallStormDirector::BuildRainPool()
{
	RainCylinderAsset = LoadObject<UStaticMesh>(nullptr, DeadfallStormPrivate::CylinderPath);
	if (!RainCylinderAsset)
	{
		return;
	}

	RainMaterial = LoadObject<UMaterialInterface>(nullptr, DeadfallStormPrivate::RainMatPath);
	if (!RainMaterial)
	{
		RainMaterial = LoadObject<UMaterialInterface>(nullptr, DeadfallStormPrivate::HoloMatPath);
	}
	if (!RainMaterial)
	{
		RainMaterial = LoadObject<UMaterialInterface>(nullptr, DeadfallStormPrivate::BasicMatPath);
	}

	RainDrops.Reserve(DeadfallStormPrivate::RainDropCount);
	for (int32 Idx = 0; Idx < DeadfallStormPrivate::RainDropCount; ++Idx)
	{
		const FName CompName(*FString::Printf(TEXT("RainStreak_%d"), Idx));
		UStaticMeshComponent* DropComp = NewObject<UStaticMeshComponent>(this, CompName);
		if (!DropComp)
		{
			continue;
		}

		DropComp->SetupAttachment(SceneRoot);
		DropComp->SetMobility(EComponentMobility::Movable);
		DropComp->SetStaticMesh(RainCylinderAsset);
		DropComp->SetCollisionProfileName(TEXT("NoCollision"));
		DropComp->SetGenerateOverlapEvents(false);
		DropComp->SetCastShadow(false);
		DropComp->bAffectDistanceFieldLighting = false;
		DropComp->bAffectDynamicIndirectLighting = false;
		DropComp->SetWorldScale3D(DeadfallStormPrivate::RainStreakScale);
		DropComp->SetWorldRotation(DeadfallStormPrivate::RainStreakRotation);
		if (RainMaterial)
		{
			DropComp->SetMaterial(0, RainMaterial);
		}
		DropComp->RegisterComponent();
		PooledRainObjects.Add(DropComp);

		FRainDrop Drop;
		Drop.MeshComp = DropComp;
		Drop.LocalOffset = FVector(
			FMath::FRandRange(-DeadfallStormPrivate::RainHalfSpanCm, DeadfallStormPrivate::RainHalfSpanCm),
			FMath::FRandRange(-DeadfallStormPrivate::RainHalfSpanCm, DeadfallStormPrivate::RainHalfSpanCm),
			FMath::FRandRange(-DeadfallStormPrivate::RainHalfHeightCm, DeadfallStormPrivate::RainHalfHeightCm));
		Drop.FallSpeedCmS = FMath::FRandRange(DeadfallStormPrivate::RainMinSpeed, DeadfallStormPrivate::RainMaxSpeed);
		RainDrops.Add(Drop);
	}
}

void ADeadfallStormDirector::DiscoverWorldLights()
{
	UWorld* CurrentWorld = GetWorld();
	if (!CurrentWorld)
	{
		return;
	}

	SedanFires.Reset();
	Searchlights.Reset();

	for (TActorIterator<ADirectionalLight> It(CurrentWorld); It; ++It)
	{
		ADirectionalLight* DirLight = *It;
		if (DeadfallStormPrivate::ActorMatchesKey(DirLight, TEXT("Sun_Dusk"), TEXT("Sun_Dusk")) || !SunActor.IsValid())
		{
			if (UDirectionalLightComponent* DirComp = Cast<UDirectionalLightComponent>(DirLight->GetLightComponent()))
			{
				SunActor = DirLight;
				SunComp = DirComp;
				SunBaseIntensity = DirComp->Intensity;
				SunBaseColor = DirComp->GetLightColor();
			}
		}
	}

	for (TActorIterator<ASkyLight> It(CurrentWorld); It; ++It)
	{
		ASkyLight* FoundSky = *It;
		if (USkyLightComponent* FoundSkyComp = FoundSky->GetLightComponent())
		{
			SkyActor = FoundSky;
			SkyComp = FoundSkyComp;
			SkyBaseIntensity = FoundSkyComp->Intensity;
			SkyBaseColor = FoundSkyComp->GetLightColor();
			break;
		}
	}

	for (TActorIterator<ALight> It(CurrentWorld); It; ++It)
	{
		ALight* FoundLight = *It;
		ULightComponent* LightComp = FoundLight ? FoundLight->GetLightComponent() : nullptr;
		if (!FoundLight || !LightComp)
		{
			continue;
		}

		if (DeadfallStormPrivate::ActorMatchesKey(FoundLight, TEXT("Cruiser_Red"), TEXT("Cruiser_Red")))
		{
			CruiserRed.LightActor = FoundLight;
			CruiserRed.LightComp = LightComp;
			CruiserRed.BaseIntensity = LightComp->Intensity;
			CruiserRed.BaseColor = LightComp->GetLightColor();
			CruiserRed.Location = FoundLight->GetActorLocation();
		}
		else if (DeadfallStormPrivate::ActorMatchesKey(FoundLight, TEXT("Cruiser_Blue"), TEXT("Cruiser_Blue")))
		{
			CruiserBlue.LightActor = FoundLight;
			CruiserBlue.LightComp = LightComp;
			CruiserBlue.BaseIntensity = LightComp->Intensity;
			CruiserBlue.BaseColor = LightComp->GetLightColor();
			CruiserBlue.Location = FoundLight->GetActorLocation();
		}
		else if (DeadfallStormPrivate::ActorMatchesKey(FoundLight, TEXT("SedanFire"), TEXT("SedanFire")))
		{
			FPracticalLightRef FireRef;
			FireRef.LightActor = FoundLight;
			FireRef.LightComp = LightComp;
			FireRef.BaseIntensity = LightComp->Intensity;
			FireRef.BaseColor = LightComp->GetLightColor();
			FireRef.Location = FoundLight->GetActorLocation();
			FireRef.Phase = FMath::FRandRange(0.f, 100.f);
			FireRef.NextEmberTimer = FMath::FRandRange(0.08f, 0.24f);
			SedanFires.Add(FireRef);
		}
		else if (DeadfallStormPrivate::ActorMatchesKey(FoundLight, TEXT("Searchlight"), TEXT("Searchlight")))
		{
			FPracticalLightRef SearchRef;
			SearchRef.LightActor = FoundLight;
			SearchRef.LightComp = LightComp;
			SearchRef.BaseIntensity = LightComp->Intensity;
			SearchRef.BaseColor = LightComp->GetLightColor();
			SearchRef.BaseRotation = FoundLight->GetActorRotation();
			SearchRef.Location = FoundLight->GetActorLocation();
			SearchRef.Phase = static_cast<float>(Searchlights.Num()) * 1.9f;
			Searchlights.Add(SearchRef);
		}
	}
}

void ADeadfallStormDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	ElapsedTime += DeltaSeconds;

	UpdateRain(DeltaSeconds);
	UpdateLightning(DeltaSeconds);
	UpdatePracticals(DeltaSeconds);
}

void ADeadfallStormDirector::UpdateRain(float DeltaSeconds)
{
	if (RainDrops.Num() == 0)
	{
		return;
	}

	UWorld* CurrentWorld = GetWorld();
	FVector Anchor = FVector::ZeroVector;
	if (CurrentWorld)
	{
		if (APlayerController* PC = CurrentWorld->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager)
			{
				Anchor = PC->PlayerCameraManager->GetCameraLocation();
			}
			else if (APawn* PlayerPawn = PC->GetPawn())
			{
				Anchor = PlayerPawn->GetActorLocation();
			}
		}
	}

	const float Span = DeadfallStormPrivate::RainHalfSpanCm;
	const float Height = DeadfallStormPrivate::RainHalfHeightCm;

	for (FRainDrop& Drop : RainDrops)
	{
		if (!Drop.MeshComp)
		{
			continue;
		}

		Drop.LocalOffset.X += DeadfallStormPrivate::RainWindVelocity.X * DeltaSeconds;
		Drop.LocalOffset.Y += DeadfallStormPrivate::RainWindVelocity.Y * DeltaSeconds;
		Drop.LocalOffset.Z -= Drop.FallSpeedCmS * DeltaSeconds;

		if (Drop.LocalOffset.Z < -Height)
		{
			Drop.LocalOffset.Z = Height + FMath::FRandRange(-40.f, 40.f);
			Drop.LocalOffset.X = FMath::FRandRange(-Span, Span);
			Drop.LocalOffset.Y = FMath::FRandRange(-Span, Span);
		}
		if (Drop.LocalOffset.X > Span)
		{
			Drop.LocalOffset.X -= Span * 2.f;
		}
		else if (Drop.LocalOffset.X < -Span)
		{
			Drop.LocalOffset.X += Span * 2.f;
		}
		if (Drop.LocalOffset.Y > Span)
		{
			Drop.LocalOffset.Y -= Span * 2.f;
		}
		else if (Drop.LocalOffset.Y < -Span)
		{
			Drop.LocalOffset.Y += Span * 2.f;
		}

		Drop.MeshComp->SetWorldLocation(Anchor + Drop.LocalOffset);
	}
}

void ADeadfallStormDirector::RestoreSkyBaseline()
{
	if (SunComp.IsValid())
	{
		SunComp->SetIntensity(SunBaseIntensity);
		SunComp->SetLightColor(SunBaseColor);
	}
	if (SkyComp.IsValid())
	{
		SkyComp->SetIntensity(SkyBaseIntensity);
		SkyComp->SetLightColor(SkyBaseColor);
	}
	bSkyBoosted = false;
}

void ADeadfallStormDirector::UpdateLightning(float DeltaSeconds)
{
	UWorld* CurrentWorld = GetWorld();
	ADeadfallGameMode* GM = CurrentWorld ? CurrentWorld->GetAuthGameMode<ADeadfallGameMode>() : nullptr;

	if (bThunderPending)
	{
		ThunderCountdown -= DeltaSeconds;
		if (ThunderCountdown <= 0.f)
		{
			bThunderPending = false;
			if (GM && GM->GetSoundSynth())
			{
				GM->GetSoundSynth()->PlayThunder();
			}
		}
	}

	if (!bLightningActive)
	{
		NextLightningTimer -= DeltaSeconds;
		if (NextLightningTimer <= 0.f)
		{
			bLightningActive = true;
			LightningElapsed = 0.f;
			NextLightningTimer = FMath::FRandRange(DeadfallStormPrivate::LightningMinInterval, DeadfallStormPrivate::LightningMaxInterval);
			bThunderPending = true;
			ThunderCountdown = FMath::FRandRange(DeadfallStormPrivate::ThunderMinDelay, DeadfallStormPrivate::ThunderMaxDelay);

			if (GM && GM->GetVfx())
			{
				const FVector SkyFlashPos(FMath::FRandRange(-900.f, 1800.f), FMath::FRandRange(-1200.f, 1200.f), 1900.f);
				GM->GetVfx()->SpawnFlashLight(SkyFlashPos, DeadfallStormPrivate::LightningTint, 12000.f, 6500.f, 0.45f);
			}
		}
		return;
	}

	LightningElapsed += DeltaSeconds;
	if (LightningElapsed >= DeadfallStormPrivate::LightningDuration)
	{
		bLightningActive = false;
		if (bSkyBoosted)
		{
			RestoreSkyBaseline();
		}
		return;
	}

	const float Pulse = DeadfallStormPrivate::EvalLightningPulse(LightningElapsed);
	if (SunComp.IsValid())
	{
		SunComp->SetIntensity(SunBaseIntensity + Pulse * 8.5f);
		SunComp->SetLightColor(FMath::Lerp(SunBaseColor, DeadfallStormPrivate::LightningTint, Pulse * 0.85f));
	}
	if (SkyComp.IsValid())
	{
		SkyComp->SetIntensity(SkyBaseIntensity + Pulse * 2.2f);
		SkyComp->SetLightColor(FMath::Lerp(SkyBaseColor, DeadfallStormPrivate::LightningTint, Pulse * 0.7f));
	}
	bSkyBoosted = true;
}

void ADeadfallStormDirector::UpdatePracticals(float DeltaSeconds)
{
	UWorld* CurrentWorld = GetWorld();
	ADeadfallGameMode* GM = CurrentWorld ? CurrentWorld->GetAuthGameMode<ADeadfallGameMode>() : nullptr;
	ADeadfallVfxManager* Vfx = GM ? GM->GetVfx() : nullptr;

	// Alternating double-flash police lightbar strobe (~2.8 Hz cycle).
	const float Cycle = FMath::Fmod(ElapsedTime * 2.8f, 4.0f);
	const bool bRedOn = (Cycle < 0.38f) || (Cycle >= 0.72f && Cycle < 1.10f);
	const bool bBlueOn = (Cycle >= 2.0f && Cycle < 2.38f) || (Cycle >= 2.72f && Cycle < 3.10f);

	if (CruiserRed.LightActor.IsValid() && CruiserRed.LightComp)
	{
		CruiserRed.LightComp->SetIntensity(bRedOn ? CruiserRed.BaseIntensity * 1.45f : 0.f);
	}
	if (CruiserBlue.LightActor.IsValid() && CruiserBlue.LightComp)
	{
		CruiserBlue.LightComp->SetIntensity(bBlueOn ? CruiserBlue.BaseIntensity * 1.45f : 0.f);
	}

	// Organic multi-frequency firelight flicker + rising glowing ember orbs.
	for (FPracticalLightRef& FireRef : SedanFires)
	{
		if (!FireRef.LightActor.IsValid() || !FireRef.LightComp)
		{
			continue;
		}
		const float T = ElapsedTime + FireRef.Phase;
		const float Flicker =
			0.78f +
			0.14f * FMath::Sin(T * 11.3f) +
			0.10f * FMath::Sin(T * 23.7f + 1.1f) +
			0.08f * FMath::Sin(T * 5.9f + 2.4f);
		FireRef.LightComp->SetIntensity(FireRef.BaseIntensity * FMath::Clamp(Flicker, 0.58f, 1.32f));

		if (Vfx)
		{
			FireRef.NextEmberTimer -= DeltaSeconds;
			if (FireRef.NextEmberTimer <= 0.f)
			{
				FireRef.NextEmberTimer = FMath::FRandRange(0.14f, 0.28f);
				const FVector EmberPos = FireRef.Location + FVector(FMath::FRandRange(-48.f, 48.f), FMath::FRandRange(-48.f, 48.f), FMath::FRandRange(-15.f, 25.f));
				const FVector EmberVel(FMath::FRandRange(-25.f, 35.f), FMath::FRandRange(-25.f, 25.f), FMath::FRandRange(85.f, 155.f));
				const FLinearColor EmberCol(1.0f, FMath::FRandRange(0.32f, 0.62f), 0.06f, 1.0f);
				Vfx->SpawnOrb(EmberPos, FMath::FRandRange(3.5f, 6.5f), 1.0f, EmberCol, FMath::FRandRange(6.f, 11.f), FMath::FRandRange(0.45f, 0.85f), EmberVel);
			}
		}
	}

	// Slow atmospheric oscillating yaw sweep for gantry searchlights.
	for (int32 Idx = 0; Idx < Searchlights.Num(); ++Idx)
	{
		FPracticalLightRef& SearchRef = Searchlights[Idx];
		if (!SearchRef.LightActor.IsValid())
		{
			continue;
		}
		const float Period = (Idx == 0) ? 11.0f : 14.5f;
		const float Omega = (2.f * PI) / Period;
		const float YawDelta = FMath::Sin(ElapsedTime * Omega + SearchRef.Phase) * 22.f;
		FRotator NewRot = SearchRef.BaseRotation;
		NewRot.Yaw += YawDelta;
		SearchRef.LightActor->SetActorRotation(NewRot);
	}
}
