// DEADFALL UE5 - dynamic dusk storm & practical lighting director.
// Drives camera-locked 3D storm rain streaks, double-pulse lightning flashes with delayed
// procedural thunder, police cruiser strobes, flickering sedan fires with rising embers,
// and sweeping quarantine searchlights across Sector 07.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DeadfallStormDirector.generated.h"

class ADirectionalLight;
class ALight;
class ASkyLight;
class UDirectionalLightComponent;
class ULightComponent;
class UMaterialInterface;
class USceneComponent;
class USkyLightComponent;
class UStaticMesh;
class UStaticMeshComponent;

UCLASS()
class DEADFALL_API ADeadfallStormDirector : public AActor
{
	GENERATED_BODY()

public:
	ADeadfallStormDirector();

	virtual void Tick(float DeltaSeconds) override;

protected:
	virtual void BeginPlay() override;

private:
	struct FRainDrop
	{
		UStaticMeshComponent* MeshComp = nullptr;
		FVector LocalOffset = FVector::ZeroVector;
		float FallSpeedCmS = 1500.f;
	};

	struct FPracticalLightRef
	{
		TWeakObjectPtr<ALight> LightActor;
		ULightComponent* LightComp = nullptr;
		float BaseIntensity = 0.f;
		FLinearColor BaseColor = FLinearColor::White;
		FRotator BaseRotation = FRotator::ZeroRotator;
		FVector Location = FVector::ZeroVector;
		float Phase = 0.f;
		float NextEmberTimer = 0.f;
	};

	void BuildRainPool();
	void DiscoverWorldLights();
	void UpdateRain(float DeltaSeconds);
	void UpdateLightning(float DeltaSeconds);
	void UpdatePracticals(float DeltaSeconds);
	void RestoreSkyBaseline();

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Storm")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> RainCylinderAsset;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> RainMaterial;

	/** GC root for dynamically created rain streak mesh components. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> PooledRainObjects;

	TArray<FRainDrop> RainDrops;

	// Sky & sun baseline cached for clean lightning flash restoration.
	TWeakObjectPtr<ADirectionalLight> SunActor;
	TWeakObjectPtr<UDirectionalLightComponent> SunComp;
	float SunBaseIntensity = 3.8f;
	FLinearColor SunBaseColor = FLinearColor(1.0f, 0.72f, 0.48f, 1.0f);

	TWeakObjectPtr<ASkyLight> SkyActor;
	TWeakObjectPtr<USkyLightComponent> SkyComp;
	float SkyBaseIntensity = 1.15f;
	FLinearColor SkyBaseColor = FLinearColor(0.76f, 0.85f, 1.0f, 1.0f);

	// Animated practical lights discovered by actor tag or label/name.
	FPracticalLightRef CruiserRed;
	FPracticalLightRef CruiserBlue;
	TArray<FPracticalLightRef> SedanFires;
	TArray<FPracticalLightRef> Searchlights;

	float ElapsedTime = 0.f;

	// Lightning & thunder state.
	float NextLightningTimer = 11.f;
	bool bLightningActive = false;
	float LightningElapsed = 0.f;
	bool bThunderPending = false;
	float ThunderCountdown = 0.f;
	bool bSkyBoosted = false;
};
