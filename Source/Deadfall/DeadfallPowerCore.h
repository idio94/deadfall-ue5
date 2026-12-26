// DEADFALL - Quarantine Sector 07
// ADeadfallPowerCore - the Evacuation Power Core. Lose it and the run is over.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Templates/Function.h"
#include "DeadfallPowerCore.generated.h"

class UBoxComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPointLightComponent;
class USceneComponent;
class UStaticMeshComponent;

/**
 * The Evacuation Power Core objective.
 *
 * Owns its own HP / shield level bookkeeping and all of its presentation (spinning rotor,
 * ground shield ring, state-coloured point light). It knows nothing about the game mode:
 * the owner binds OnCoreHitAlert / OnCoreDestroyed and passes the credit pool into
 * RepairCore / UpgradeCoreShield by reference.
 */
UCLASS()
class DEADFALL_API ADeadfallPowerCore : public AActor
{
	GENERATED_BODY()

public:
	ADeadfallPowerCore();

	virtual void Tick(float DeltaSeconds) override;
	virtual void OnConstruction(const FTransform& Transform) override;

	// --- Components ---------------------------------------------------------------------------

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|PowerCore")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|PowerCore")
	TObjectPtr<UStaticMeshComponent> BaseMesh;

	/** Spins around its local yaw; speed is proportional to the HP ratio. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|PowerCore")
	TObjectPtr<UStaticMeshComponent> RotorMesh;

	/** Flat glowing disc on the ground. Purely cosmetic (no collision). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|PowerCore")
	TObjectPtr<UStaticMeshComponent> ShieldRingMesh;

	/** Movable light: cyan when healthy, amber below 55% HP, pulsing crimson below 30% HP. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|PowerCore")
	TObjectPtr<UPointLightComponent> CoreLight;

	/** The only blocking volume of the core; also what traces and melee checks hit. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|PowerCore")
	TObjectPtr<UBoxComponent> CoreCollider;

	// --- State --------------------------------------------------------------------------------

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|PowerCore")
	float CoreHp = 1000.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|PowerCore")
	float CoreMaxHp = 1000.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|PowerCore")
	int32 CoreLevel = 1;

	/** Seconds left of the "under attack" alert window. Refreshed by every hit. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|PowerCore")
	float CoreUnderAttackTimer = 0.f;

	/** Extra yaw (degrees) applied to the imported base and rotor meshes, to line the art up. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|PowerCore")
	float MeshYawOffset = 0.f;

	// --- Queries ------------------------------------------------------------------------------

	/** CoreHp / CoreMaxHp, clamped to [0, 1]. */
	float GetHpRatio() const;

	bool IsDestroyed() const { return CoreHp <= 0.f; }
	bool IsUnderAttack() const { return CoreUnderAttackTimer > 0.f; }

	/** 1 right after a hit, decaying to 0. Handy for HUD flashes. */
	float GetHitFlash() const { return HitFlash; }

	// --- Actions ------------------------------------------------------------------------------

	/**
	 * Applies damage to the core. Fires OnCoreHitAlert, then OnCoreDestroyed if this hit took
	 * the core to 0 HP.
	 *
	 * @return true if the core is destroyed once the call returns. Hitting an already destroyed
	 *         core is a no-op that still returns true, without firing either callback again.
	 */
	bool TakeCoreDamage(float Amount);

	/**
	 * Spends DeadfallConfig::CoreRepairCost credits to restore DeadfallConfig::CoreRepairAmount HP.
	 * OutMessage is always filled with a HUD-ready line. Returns true if the repair happened.
	 */
	bool RepairCore(int32& InOutCredits, FString& OutMessage);

	/**
	 * Spends DeadfallConfig::CoreUpgradeCost credits to raise the shield level (up to
	 * DeadfallConfig::CoreMaxLevel), adding 250 max HP and 250 HP.
	 * OutMessage is always filled with a HUD-ready line. Returns true if the upgrade happened.
	 */
	bool UpgradeCoreShield(int32& InOutCredits, FString& OutMessage);

	/** Back to a fresh level 1 core at full HP. Bound callbacks are kept. */
	void ResetCore();

	// --- Callbacks ----------------------------------------------------------------------------
	// Plain TFunctions rather than delegates so this header never needs the game mode header.
	// Whoever binds them must make sure the captures outlive the core, or clear them first.
	// Both are cleared automatically in EndPlay.

	/** Invoked on every damaging hit, including the lethal one. */
	TFunction<void()> OnCoreHitAlert;

	/** Invoked once, when the core reaches 0 HP. */
	TFunction<void()> OnCoreDestroyed;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	/** Loads the base / rotor meshes and the ring material, and lays the components out. */
	void ApplyMeshes();

	/** Creates the runtime tint materials (placeholder shapes and the fallback ring). */
	void CreateTintMaterials();

	/** Colour the core should currently be showing, from the HP thresholds. */
	FLinearColor GetStateColor() const;

	/** Pushes HP state to the light, the ring and the tint materials. */
	void UpdateVisuals(float DeltaSeconds, bool bSnap);

	UMaterialInstanceDynamic* MakeTintMaterial(UStaticMeshComponent* Component, const FLinearColor& Color);

	/** /Engine/BasicShapes/BasicShapeMaterial - tinted through its "Color" parameter. */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> TintSourceMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ShieldRingTint;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> RotorTint;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BaseTint;

	FLinearColor DisplayColor = FLinearColor::Black;
	FLinearColor LastTintColor = FLinearColor::Black;

	float HitFlash = 0.f;
	float RotorYaw = 0.f;
	float PulseTime = 0.f;

	bool bMeshesResolved = false;
	bool bBaseIsPlaceholder = false;
	bool bRotorIsPlaceholder = false;
	bool bRingUsesHologram = false;
};
