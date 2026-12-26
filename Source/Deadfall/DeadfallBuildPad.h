// DEADFALL UE5 - a ground pad where the player deploys one defense.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DeadfallTypes.h"
#include "DeadfallBuildPad.generated.h"

class ADeadfallDefense;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;

UCLASS()
class DEADFALL_API ADeadfallBuildPad : public AActor
{
	GENERATED_BODY()

public:
	ADeadfallBuildPad();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|BuildPad")
	int32 PadIndex = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|BuildPad")
	FString PadLabel = TEXT("BUILD PAD");

	/** Added to the ghost preview yaw. Change this if the imported defense meshes do not face +X. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|BuildPad")
	float MeshYawOffset = 0.f;

	// ---------------------------------------------------------------- Components

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|BuildPad")
	TObjectPtr<USceneComponent> SceneRoot;

	/** Flat ground disc. Its colour shows the pad state (idle, affordable, unaffordable, occupied). */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|BuildPad")
	TObjectPtr<UStaticMeshComponent> PadRingMesh;

	/** Preview of the selected defense. Visible only while the pad is hovered and empty. */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|BuildPad")
	TObjectPtr<UStaticMeshComponent> GhostMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|BuildPad")
	TObjectPtr<ADeadfallDefense> DeployedDefense = nullptr;

	// ---------------------------------------------------------------- API

	void SetPadInfo(int32 InIndex, const FString& InLabel);

	/** Cheap to call every frame: it only touches components when something actually changed. */
	void SetHovered(bool bHovered, EDeadfallDefenseType SelectedType, bool bCanAfford);

	/** True while a live defense stands on this pad. Defined in the .cpp, where ADeadfallDefense is complete. */
	bool IsOccupied() const;

	/** Spawns a defense on the pad. Returns nullptr if the pad is occupied or the spawn fails. */
	ADeadfallDefense* PlaceDefense(EDeadfallDefenseType Type);

	/** Destroys the deployed defense, if any, and frees the pad. */
	void ClearDefense();

protected:
	virtual void BeginPlay() override;

private:
	/** Frees the pad when the defense dies on its own (zombies, sell, explosion). */
	UFUNCTION()
	void HandleDefenseDestroyed(AActor* DestroyedActor);

	void EnsureMaterials();
	void RefreshVisuals();
	UStaticMesh* ResolveGhostMesh(EDeadfallDefenseType Type, int32 Slot);

	/** Engine BasicShapeMaterial: used when no tintable hologram material is available. */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> FallbackMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> PadRingMID;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> GhostMID;

	/** Ghost meshes already resolved, keyed by defense slot. */
	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<UStaticMesh>> GhostMeshCache;

	EDeadfallDefenseType HoverType = EDeadfallDefenseType::Sentry;
	int32 HoverSlot = 0;
	int32 GhostSlotShown = -1;

	bool bIsHovered = false;
	bool bHoverAffordable = false;
	bool bLastOccupied = false;
	bool bVisualsValid = false;
};
