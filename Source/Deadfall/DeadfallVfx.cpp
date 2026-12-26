// DEADFALL UE5 - pooled Lumen-emissive 3D combat VFX manager.

#include "DeadfallVfx.h"

#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"

namespace DeadfallVfxPrivate
{
	const int32 BeamPoolSize = 48;
	const int32 OrbPoolSize = 40;
	const int32 ShockwavePoolSize = 16;
	const int32 LightPoolSize = 12;

	// Engine BasicShapes Cylinder is 100 cm tall along Z with 50 cm radius; Sphere is 50 cm radius.
	const float BasicCylinderRadiusCm = 50.f;
	const float BasicCylinderHeightCm = 100.f;
	const float BasicSphereRadiusCm = 50.f;
	const float ShockwaveZScale = 0.04f;

	const FName ColorParamName(TEXT("Color"));
	const FName IntensityParamName(TEXT("Intensity"));

	const TCHAR* EmissiveGlowPath = TEXT("/Game/Deadfall/Materials/M_Emissive_Glow.M_Emissive_Glow");
	const TCHAR* BasicShapeMatPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
	const TCHAR* CylinderPath = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
	const TCHAR* SpherePath = TEXT("/Engine/BasicShapes/Sphere.Sphere");

	template <typename TSlot>
	int32 PickFreeOrOldestIndex(const TArray<TSlot>& Pool)
	{
		if (Pool.Num() == 0)
		{
			return INDEX_NONE;
		}

		int32 OldestIdx = 0;
		float HighestRatio = -1.f;

		for (int32 Idx = 0; Idx < Pool.Num(); ++Idx)
		{
			const TSlot& Slot = Pool[Idx];
			if (!Slot.bActive)
			{
				return Idx;
			}
			const float SafeDur = FMath::Max(Slot.Duration, 0.001f);
			const float Ratio = Slot.Age / SafeDur;
			if (Ratio > HighestRatio)
			{
				HighestRatio = Ratio;
				OldestIdx = Idx;
			}
		}

		return OldestIdx;
	}
}

ADeadfallVfxManager::ADeadfallVfxManager()
{
	PrimaryActorTick.bCanEverTick = true;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
}

void ADeadfallVfxManager::BeginPlay()
{
	Super::BeginPlay();
	BuildPools();
}

void ADeadfallVfxManager::BuildPools()
{
	if (bPoolsBuilt)
	{
		return;
	}
	bPoolsBuilt = true;

	CylinderAsset = LoadObject<UStaticMesh>(nullptr, DeadfallVfxPrivate::CylinderPath);
	SphereAsset = LoadObject<UStaticMesh>(nullptr, DeadfallVfxPrivate::SpherePath);

	UMaterialInterface* GlowMat = LoadObject<UMaterialInterface>(nullptr, DeadfallVfxPrivate::EmissiveGlowPath);
	if (GlowMat)
	{
		BaseEmissiveMaterial = GlowMat;
		bUsesEmissiveIntensityParam = true;
	}
	else
	{
		BaseEmissiveMaterial = LoadObject<UMaterialInterface>(nullptr, DeadfallVfxPrivate::BasicShapeMatPath);
		bUsesEmissiveIntensityParam = false;
	}

	Beams.Reserve(DeadfallVfxPrivate::BeamPoolSize);
	for (int32 Idx = 0; Idx < DeadfallVfxPrivate::BeamPoolSize; ++Idx)
	{
		FBeamSlot Slot;
		Slot.MeshComp = CreatePooledMesh(CylinderAsset, TEXT("VfxBeam"), Idx, Slot.MID);
		Beams.Add(Slot);
	}

	Orbs.Reserve(DeadfallVfxPrivate::OrbPoolSize);
	for (int32 Idx = 0; Idx < DeadfallVfxPrivate::OrbPoolSize; ++Idx)
	{
		FOrbSlot Slot;
		Slot.MeshComp = CreatePooledMesh(SphereAsset, TEXT("VfxOrb"), Idx, Slot.MID);
		Orbs.Add(Slot);
	}

	Shockwaves.Reserve(DeadfallVfxPrivate::ShockwavePoolSize);
	for (int32 Idx = 0; Idx < DeadfallVfxPrivate::ShockwavePoolSize; ++Idx)
	{
		FShockwaveSlot Slot;
		Slot.MeshComp = CreatePooledMesh(CylinderAsset, TEXT("VfxShockwave"), Idx, Slot.MID);
		Shockwaves.Add(Slot);
	}

	Lights.Reserve(DeadfallVfxPrivate::LightPoolSize);
	for (int32 Idx = 0; Idx < DeadfallVfxPrivate::LightPoolSize; ++Idx)
	{
		const FName CompName(*FString::Printf(TEXT("VfxLight_%d"), Idx));
		UPointLightComponent* LightComp = NewObject<UPointLightComponent>(this, CompName);
		if (LightComp)
		{
			LightComp->SetupAttachment(SceneRoot);
			LightComp->SetMobility(EComponentMobility::Movable);
			LightComp->SetIntensityUnits(ELightUnits::Candelas);
			LightComp->SetCastShadows(false);
			LightComp->SetIntensity(0.f);
			LightComp->SetVisibility(false);
			LightComp->RegisterComponent();
			PooledObjects.Add(LightComp);
		}

		FLightSlot Slot;
		Slot.LightComp = LightComp;
		Lights.Add(Slot);
	}
}

UStaticMeshComponent* ADeadfallVfxManager::CreatePooledMesh(UStaticMesh* ShapeAsset, const TCHAR* NamePrefix, int32 Index, UMaterialInstanceDynamic*& OutMID)
{
	OutMID = nullptr;
	if (!ShapeAsset)
	{
		return nullptr;
	}

	const FName CompName(*FString::Printf(TEXT("%s_%d"), NamePrefix, Index));
	UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this, CompName);
	if (!Comp)
	{
		return nullptr;
	}

	Comp->SetupAttachment(SceneRoot);
	Comp->SetMobility(EComponentMobility::Movable);
	Comp->SetStaticMesh(ShapeAsset);
	Comp->SetCollisionProfileName(TEXT("NoCollision"));
	Comp->SetGenerateOverlapEvents(false);
	Comp->SetCastShadow(false);
	Comp->bAffectDistanceFieldLighting = false;
	Comp->bAffectDynamicIndirectLighting = false;
	Comp->SetVisibility(false);
	Comp->RegisterComponent();
	PooledObjects.Add(Comp);

	if (BaseEmissiveMaterial)
	{
		OutMID = Comp->CreateDynamicMaterialInstance(0, BaseEmissiveMaterial);
		if (OutMID)
		{
			PooledObjects.Add(OutMID);
		}
	}

	return Comp;
}

void ADeadfallVfxManager::ApplyMeshColorAndIntensity(UMaterialInstanceDynamic* MID, const FLinearColor& Color, float Intensity) const
{
	if (!MID)
	{
		return;
	}

	if (bUsesEmissiveIntensityParam)
	{
		MID->SetVectorParameterValue(DeadfallVfxPrivate::ColorParamName, Color);
		MID->SetScalarParameterValue(DeadfallVfxPrivate::IntensityParamName, FMath::Max(0.f, Intensity));
	}
	else
	{
		const float Scaled = FMath::Max(0.f, FMath::Min(Intensity, 4.f));
		MID->SetVectorParameterValue(DeadfallVfxPrivate::ColorParamName, Color * Scaled);
	}
}

int32 ADeadfallVfxManager::AcquireBeamSlot()
{
	return DeadfallVfxPrivate::PickFreeOrOldestIndex(Beams);
}

int32 ADeadfallVfxManager::AcquireOrbSlot()
{
	return DeadfallVfxPrivate::PickFreeOrOldestIndex(Orbs);
}

int32 ADeadfallVfxManager::AcquireShockwaveSlot()
{
	return DeadfallVfxPrivate::PickFreeOrOldestIndex(Shockwaves);
}

int32 ADeadfallVfxManager::AcquireLightSlot()
{
	return DeadfallVfxPrivate::PickFreeOrOldestIndex(Lights);
}

void ADeadfallVfxManager::SpawnBeam(const FVector& Start, const FVector& End, float RadiusCm, const FLinearColor& Color, float EmissiveIntensity, float Duration)
{
	if (!bPoolsBuilt)
	{
		BuildPools();
	}

	const FVector Delta = End - Start;
	const float LengthCm = static_cast<float>(Delta.Size());
	if (LengthCm < 0.5f || Duration <= 0.001f)
	{
		return;
	}

	const int32 Idx = AcquireBeamSlot();
	if (Idx == INDEX_NONE)
	{
		return;
	}

	FBeamSlot& Slot = Beams[Idx];
	if (!Slot.MeshComp)
	{
		return;
	}

	const FVector Midpoint = (Start + End) * 0.5f;
	const FRotator Orient = FRotationMatrix::MakeFromZ(Delta / LengthCm).Rotator();
	const float RadScale = FMath::Max(RadiusCm, 0.1f) / DeadfallVfxPrivate::BasicCylinderRadiusCm;
	const float LenScale = LengthCm / DeadfallVfxPrivate::BasicCylinderHeightCm;

	Slot.Age = 0.f;
	Slot.Duration = Duration;
	Slot.PeakIntensity = FMath::Max(0.1f, EmissiveIntensity);
	Slot.BaseColor = Color;
	Slot.bActive = true;

	Slot.MeshComp->SetWorldLocationAndRotation(Midpoint, Orient);
	Slot.MeshComp->SetWorldScale3D(FVector(RadScale, RadScale, LenScale));
	ApplyMeshColorAndIntensity(Slot.MID, Slot.BaseColor, Slot.PeakIntensity);
	Slot.MeshComp->SetVisibility(true);
}

void ADeadfallVfxManager::SpawnLightning(const FVector& Start, const FVector& End, int32 Segments, float JitterCm, float RadiusCm, const FLinearColor& Color, float EmissiveIntensity, float Duration)
{
	if (!bPoolsBuilt)
	{
		BuildPools();
	}

	const int32 SafeSegments = FMath::Clamp(Segments, 2, 12);
	const FVector Delta = End - Start;
	const float LengthCm = static_cast<float>(Delta.Size());
	if (LengthCm < 1.f || Duration <= 0.001f)
	{
		return;
	}

	const FVector Forward = Delta / LengthCm;
	const FVector RefUp = (FMath::Abs(Forward.Z) < 0.9f) ? FVector::UpVector : FVector::RightVector;
	const FVector SideA = FVector::CrossProduct(Forward, RefUp).GetSafeNormal();
	const FVector SideB = FVector::CrossProduct(Forward, SideA).GetSafeNormal();

	const FLinearColor CoreColor(0.85f, 0.96f, 1.0f, 1.0f);
	FVector Prev = Start;
	for (int32 Seg = 1; Seg <= SafeSegments; ++Seg)
	{
		const float Alpha = static_cast<float>(Seg) / static_cast<float>(SafeSegments);
		FVector Point = FMath::Lerp(Start, End, Alpha);
		if (Seg < SafeSegments && JitterCm > 0.f)
		{
			const float Env = FMath::Sin(Alpha * PI);
			const float OffA = FMath::FRandRange(-JitterCm, JitterCm) * Env;
			const float OffB = FMath::FRandRange(-JitterCm, JitterCm) * Env;
			Point += SideA * OffA + SideB * OffB;
		}

		SpawnBeam(Prev, Point, RadiusCm, Color, EmissiveIntensity, Duration);
		SpawnBeam(Prev, Point, FMath::Max(RadiusCm * 0.42f, 0.25f), CoreColor, EmissiveIntensity * 1.45f, Duration * 0.85f);
		Prev = Point;
	}
}

void ADeadfallVfxManager::SpawnOrb(const FVector& Location, float StartRadiusCm, float EndRadiusCm, const FLinearColor& Color, float EmissiveIntensity, float Duration, const FVector& Velocity)
{
	if (!bPoolsBuilt)
	{
		BuildPools();
	}

	if (Duration <= 0.001f)
	{
		return;
	}

	const int32 Idx = AcquireOrbSlot();
	if (Idx == INDEX_NONE)
	{
		return;
	}

	FOrbSlot& Slot = Orbs[Idx];
	if (!Slot.MeshComp)
	{
		return;
	}

	Slot.Location = Location;
	Slot.Velocity = Velocity;
	Slot.StartRadiusCm = FMath::Max(StartRadiusCm, 0.2f);
	Slot.EndRadiusCm = FMath::Max(EndRadiusCm, 0.2f);
	Slot.Age = 0.f;
	Slot.Duration = Duration;
	Slot.PeakIntensity = FMath::Max(0.1f, EmissiveIntensity);
	Slot.BaseColor = Color;
	Slot.bActive = true;

	const float StartScale = Slot.StartRadiusCm / DeadfallVfxPrivate::BasicSphereRadiusCm;
	Slot.MeshComp->SetWorldLocation(Slot.Location);
	Slot.MeshComp->SetWorldScale3D(FVector(StartScale));
	ApplyMeshColorAndIntensity(Slot.MID, Slot.BaseColor, Slot.PeakIntensity);
	Slot.MeshComp->SetVisibility(true);
}

void ADeadfallVfxManager::SpawnShockwave(const FVector& Location, float StartRadiusCm, float EndRadiusCm, const FLinearColor& Color, float EmissiveIntensity, float Duration)
{
	if (!bPoolsBuilt)
	{
		BuildPools();
	}

	if (Duration <= 0.001f)
	{
		return;
	}

	const int32 Idx = AcquireShockwaveSlot();
	if (Idx == INDEX_NONE)
	{
		return;
	}

	FShockwaveSlot& Slot = Shockwaves[Idx];
	if (!Slot.MeshComp)
	{
		return;
	}

	Slot.StartRadiusCm = FMath::Max(StartRadiusCm, 1.f);
	Slot.EndRadiusCm = FMath::Max(EndRadiusCm, 1.f);
	Slot.Age = 0.f;
	Slot.Duration = Duration;
	Slot.PeakIntensity = FMath::Max(0.1f, EmissiveIntensity);
	Slot.BaseColor = Color;
	Slot.bActive = true;

	const float StartScale = Slot.StartRadiusCm / DeadfallVfxPrivate::BasicCylinderRadiusCm;
	Slot.MeshComp->SetWorldLocationAndRotation(Location, FRotator::ZeroRotator);
	Slot.MeshComp->SetWorldScale3D(FVector(StartScale, StartScale, DeadfallVfxPrivate::ShockwaveZScale));
	ApplyMeshColorAndIntensity(Slot.MID, Slot.BaseColor, Slot.PeakIntensity);
	Slot.MeshComp->SetVisibility(true);
}

void ADeadfallVfxManager::SpawnFlashLight(const FVector& Location, const FLinearColor& Color, float IntensityCd, float RadiusCm, float Duration)
{
	if (!bPoolsBuilt)
	{
		BuildPools();
	}

	if (Duration <= 0.001f || IntensityCd <= 0.f)
	{
		return;
	}

	const int32 Idx = AcquireLightSlot();
	if (Idx == INDEX_NONE)
	{
		return;
	}

	FLightSlot& Slot = Lights[Idx];
	if (!Slot.LightComp)
	{
		return;
	}

	Slot.Age = 0.f;
	Slot.Duration = Duration;
	Slot.PeakIntensity = IntensityCd;
	Slot.bActive = true;

	Slot.LightComp->SetWorldLocation(Location);
	Slot.LightComp->SetLightColor(Color);
	Slot.LightComp->SetAttenuationRadius(FMath::Max(RadiusCm, 50.f));
	Slot.LightComp->SetIntensity(IntensityCd);
	Slot.LightComp->SetVisibility(true);
}

void ADeadfallVfxManager::ClearAllEffects()
{
	for (FBeamSlot& Slot : Beams)
	{
		Slot.bActive = false;
		if (Slot.MeshComp)
		{
			Slot.MeshComp->SetVisibility(false);
		}
	}
	for (FOrbSlot& Slot : Orbs)
	{
		Slot.bActive = false;
		if (Slot.MeshComp)
		{
			Slot.MeshComp->SetVisibility(false);
		}
	}
	for (FShockwaveSlot& Slot : Shockwaves)
	{
		Slot.bActive = false;
		if (Slot.MeshComp)
		{
			Slot.MeshComp->SetVisibility(false);
		}
	}
	for (FLightSlot& Slot : Lights)
	{
		Slot.bActive = false;
		if (Slot.LightComp)
		{
			Slot.LightComp->SetIntensity(0.f);
			Slot.LightComp->SetVisibility(false);
		}
	}
}

void ADeadfallVfxManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	for (FBeamSlot& Slot : Beams)
	{
		if (!Slot.bActive)
		{
			continue;
		}
		Slot.Age += DeltaSeconds;
		if (Slot.Age >= Slot.Duration || !Slot.MeshComp)
		{
			Slot.bActive = false;
			if (Slot.MeshComp)
			{
				Slot.MeshComp->SetVisibility(false);
			}
			continue;
		}
		const float Alpha = FMath::Clamp(Slot.Age / Slot.Duration, 0.f, 1.f);
		ApplyMeshColorAndIntensity(Slot.MID, Slot.BaseColor, Slot.PeakIntensity * (1.f - Alpha));
	}

	for (FOrbSlot& Slot : Orbs)
	{
		if (!Slot.bActive)
		{
			continue;
		}
		Slot.Age += DeltaSeconds;
		if (Slot.Age >= Slot.Duration || !Slot.MeshComp)
		{
			Slot.bActive = false;
			if (Slot.MeshComp)
			{
				Slot.MeshComp->SetVisibility(false);
			}
			continue;
		}
		const float Alpha = FMath::Clamp(Slot.Age / Slot.Duration, 0.f, 1.f);
		Slot.Location += Slot.Velocity * DeltaSeconds;
		const float RadiusCm = FMath::Lerp(Slot.StartRadiusCm, Slot.EndRadiusCm, Alpha);
		const float Scale = RadiusCm / DeadfallVfxPrivate::BasicSphereRadiusCm;
		Slot.MeshComp->SetWorldLocation(Slot.Location);
		Slot.MeshComp->SetWorldScale3D(FVector(Scale));
		ApplyMeshColorAndIntensity(Slot.MID, Slot.BaseColor, Slot.PeakIntensity * (1.f - Alpha));
	}

	for (FShockwaveSlot& Slot : Shockwaves)
	{
		if (!Slot.bActive)
		{
			continue;
		}
		Slot.Age += DeltaSeconds;
		if (Slot.Age >= Slot.Duration || !Slot.MeshComp)
		{
			Slot.bActive = false;
			if (Slot.MeshComp)
			{
				Slot.MeshComp->SetVisibility(false);
			}
			continue;
		}
		const float Alpha = FMath::Clamp(Slot.Age / Slot.Duration, 0.f, 1.f);
		const float EaseOut = 1.f - FMath::Square(1.f - Alpha);
		const float RadiusCm = FMath::Lerp(Slot.StartRadiusCm, Slot.EndRadiusCm, EaseOut);
		const float Scale = RadiusCm / DeadfallVfxPrivate::BasicCylinderRadiusCm;
		Slot.MeshComp->SetWorldScale3D(FVector(Scale, Scale, DeadfallVfxPrivate::ShockwaveZScale));
		ApplyMeshColorAndIntensity(Slot.MID, Slot.BaseColor, Slot.PeakIntensity * (1.f - Alpha));
	}

	for (FLightSlot& Slot : Lights)
	{
		if (!Slot.bActive)
		{
			continue;
		}
		Slot.Age += DeltaSeconds;
		if (Slot.Age >= Slot.Duration || !Slot.LightComp)
		{
			Slot.bActive = false;
			if (Slot.LightComp)
			{
				Slot.LightComp->SetIntensity(0.f);
				Slot.LightComp->SetVisibility(false);
			}
			continue;
		}
		const float Alpha = FMath::Clamp(Slot.Age / Slot.Duration, 0.f, 1.f);
		Slot.LightComp->SetIntensity(Slot.PeakIntensity * FMath::Square(1.f - Alpha));
	}
}
