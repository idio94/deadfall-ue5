// DEADFALL UE5 - pooled Lumen-emissive 3D combat VFX manager.
// Replaces DrawDebug wireframe primitives with real emissive beams, orbs, shockwave rings
// and transient point light flashes that bloom cleanly under Lumen in PIE and Shipping builds.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DeadfallVfx.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPointLightComponent;
class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;

UCLASS()
class DEADFALL_API ADeadfallVfxManager : public AActor
{
	GENERATED_BODY()

public:
	ADeadfallVfxManager();

	virtual void Tick(float DeltaSeconds) override;

	/** Emissive cylinder beam from Start to End with RadiusCm thickness. */
	void SpawnBeam(const FVector& Start, const FVector& End, float RadiusCm, const FLinearColor& Color, float EmissiveIntensity, float Duration);

	/** Jagged multi-segment lightning bolt with bright inner core arcs. */
	void SpawnLightning(const FVector& Start, const FVector& End, int32 Segments, float JitterCm, float RadiusCm, const FLinearColor& Color, float EmissiveIntensity, float Duration);

	/** Expanding or shrinking emissive sphere orb with optional linear drift velocity. */
	void SpawnOrb(const FVector& Location, float StartRadiusCm, float EndRadiusCm, const FLinearColor& Color, float EmissiveIntensity, float Duration, const FVector& Velocity = FVector::ZeroVector);

	/** Flat expanding emissive shockwave ring oriented parallel to the ground plane. */
	void SpawnShockwave(const FVector& Location, float StartRadiusCm, float EndRadiusCm, const FLinearColor& Color, float EmissiveIntensity, float Duration);

	/** Transient non-shadowing point light flash measured in candelas. */
	void SpawnFlashLight(const FVector& Location, const FLinearColor& Color, float IntensityCd, float RadiusCm, float Duration);

	/** Immediately hides and resets every active effect across all pools. */
	void ClearAllEffects();

protected:
	virtual void BeginPlay() override;

private:
	struct FBeamSlot
	{
		UStaticMeshComponent* MeshComp = nullptr;
		UMaterialInstanceDynamic* MID = nullptr;
		float Age = 0.f;
		float Duration = 0.f;
		float PeakIntensity = 1.f;
		FLinearColor BaseColor = FLinearColor::White;
		bool bActive = false;
	};

	struct FOrbSlot
	{
		UStaticMeshComponent* MeshComp = nullptr;
		UMaterialInstanceDynamic* MID = nullptr;
		FVector Location = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		float StartRadiusCm = 10.f;
		float EndRadiusCm = 20.f;
		float Age = 0.f;
		float Duration = 0.f;
		float PeakIntensity = 1.f;
		FLinearColor BaseColor = FLinearColor::White;
		bool bActive = false;
	};

	struct FShockwaveSlot
	{
		UStaticMeshComponent* MeshComp = nullptr;
		UMaterialInstanceDynamic* MID = nullptr;
		float StartRadiusCm = 20.f;
		float EndRadiusCm = 160.f;
		float Age = 0.f;
		float Duration = 0.f;
		float PeakIntensity = 1.f;
		FLinearColor BaseColor = FLinearColor::White;
		bool bActive = false;
	};

	struct FLightSlot
	{
		UPointLightComponent* LightComp = nullptr;
		float Age = 0.f;
		float Duration = 0.f;
		float PeakIntensity = 100.f;
		bool bActive = false;
	};

	void BuildPools();
	void ApplyMeshColorAndIntensity(UMaterialInstanceDynamic* MID, const FLinearColor& Color, float Intensity) const;
	UStaticMeshComponent* CreatePooledMesh(UStaticMesh* ShapeAsset, const TCHAR* NamePrefix, int32 Index, UMaterialInstanceDynamic*& OutMID);

	int32 AcquireBeamSlot();
	int32 AcquireOrbSlot();
	int32 AcquireShockwaveSlot();
	int32 AcquireLightSlot();

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|VFX")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> BaseEmissiveMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> CylinderAsset;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> SphereAsset;

	/** GC root for all dynamically created pooled components and MIDs. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> PooledObjects;

	TArray<FBeamSlot> Beams;
	TArray<FOrbSlot> Orbs;
	TArray<FShockwaveSlot> Shockwaves;
	TArray<FLightSlot> Lights;

	bool bUsesEmissiveIntensityParam = false;
	bool bPoolsBuilt = false;
};
