// DEADFALL UE5 - automated Tower Defense turrets / fortifications.
// One actor class drives all four defense types: Sentry, Barricade, Flamer, Tesla.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DeadfallTypes.h"
#include "DeadfallDefense.generated.h"

class ADeadfallZombie;
class UBoxComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPointLightComponent;
class USceneComponent;
class UStaticMeshComponent;

UCLASS()
class DEADFALL_API ADeadfallDefense : public AActor
{
	GENERATED_BODY()

public:
	ADeadfallDefense();

	virtual void Tick(float DeltaSeconds) override;

	// ---------------------------------------------------------------- Components

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	TObjectPtr<USceneComponent> SceneRoot;

	/** Static tripod / pedestal / tesla coil / barricade mesh. */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	TObjectPtr<UStaticMeshComponent> BaseMesh;

	/** Yaw-tracking head (Sentry, Flamer). Hidden for Tesla and Barricade. */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	TObjectPtr<UStaticMeshComponent> HeadMesh;

	/** Flat ground accent showing the upgrade level. */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	TObjectPtr<UStaticMeshComponent> LevelRingMesh;

	/** Movable light that flashes on fire so Lumen picks up the bounce. */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	TObjectPtr<UPointLightComponent> ActionLight;

	/** Blocks pawns / zombies. Sized per type in InitDefense. */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	TObjectPtr<UBoxComponent> BlockCollider;

	// ---------------------------------------------------------------- State

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	EDeadfallDefenseType DefenseType = EDeadfallDefenseType::Sentry;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	int32 PadIndex = -1;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	int32 Level = 1;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	float Hp = 320.f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	float MaxHp = 320.f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	int32 InvestedCredits = 0;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	int32 Kills = 0;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	float Damage = 24.f;

	/** Shots (or pulses) per second. */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	float FireRate = 6.5f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	float RangeCm = 2200.f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	float BurnDps = 18.f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	float BurnDuration = 3.5f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	int32 TeslaChains = 3;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Defense")
	float SlowDuration = 2.2f;

	// ---------------------------------------------------------------- Tuning

	/**
	 * Extra yaw for the head mesh, added on top of the measured import correction
	 * (DeadfallAssets::GetNormalizedAssetForwardYawOffset, resolved in InitDefense). Visual only:
	 * GetHeadForward() ignores both. Leave at zero unless a head needs a manual nudge.
	 */
	UPROPERTY(EditAnywhere, Category = "Deadfall|Defense|Tuning")
	float HeadMeshYawCorrection = 0.f;

	/** Optional emissive material for the level ring. Falls back to the engine BasicShapeMaterial. */
	UPROPERTY(EditAnywhere, Category = "Deadfall|Defense|Tuning")
	TObjectPtr<UMaterialInterface> RingMaterialOverride;

	/** Vector parameter that receives the ring colour. */
	UPROPERTY(EditAnywhere, Category = "Deadfall|Defense|Tuning")
	FName RingColorParamName = TEXT("Color");

	// ---------------------------------------------------------------- Getters

	float GetHpRatio() const;
	bool IsAlive() const { return Hp > 0.f; }

	/** Credits for the next level. 0 once Level >= 3. */
	int32 GetUpgradeCost() const;

	/** 60% of everything spent on this defense. */
	int32 GetSellRefund() const;

	bool NeedsRepair() const { return Hp < MaxHp * 0.99f; }

	// ---------------------------------------------------------------- Actions

	/** Call once right after spawning. Loads meshes, sizes collision, applies base stats. */
	void InitDefense(EDeadfallDefenseType InType, int32 InPadIndex);

	/** Lv.1 -> Lv.2 -> Lv.3. Returns false at max level. The caller charges GetUpgradeCost() first. */
	bool Upgrade();

	/** Restores Hp to MaxHp. */
	void Repair();

	/**
	 * Applies damage from a zombie. Barricades shock the attacker back.
	 * Destroys this actor (after notifying the game mode) when Hp reaches 0.
	 * @return shock damage dealt to Attacker (0 for non-barricades).
	 */
	float TakeDefenseDamage(float Amount, ADeadfallZombie* Attacker);

private:
	// Per-type tick logic.
	void TickSentry(float DeltaSeconds);
	void TickTesla(float DeltaSeconds);
	void TickFlamer(float DeltaSeconds);
	void TickBarricade(float DeltaSeconds);

	// Target acquisition (2D distance from Origin, alive zombies only).
	ADeadfallZombie* FindNearestZombie(const FVector& Origin, float Range, const TArray<ADeadfallZombie*>* Exclude = nullptr) const;
	void GatherZombiesInRange(const FVector& Origin, float Range, TArray<ADeadfallZombie*>& OutSortedNearestFirst) const;
	void RefreshTarget(float DeltaSeconds);

	/** Applies damage to a zombie and counts the kill. Returns true if this hit killed it. */
	bool DamageZombie(ADeadfallZombie* Zombie, float Amount, const FVector& HitDir, const TCHAR* SourceTag);

	// Head aiming. Yaw values are relative to the actor.
	void SetHeadYaw(float NewYawOffset);
	/** Turns the head toward a world position. Returns the remaining yaw error in degrees. */
	float TurnHeadToward(const FVector& WorldTarget, float DegreesPerSecond, float DeltaSeconds);
	FVector GetHeadForward() const;
	FVector GetMuzzleLocation() const;
	FVector GetEmitterLocation() const;

	// Presentation.
	void FlashActionLight(const FLinearColor& Color, float Intensity, const FVector& WorldLocation);
	void DrawLightningBolt(const FVector& From, const FVector& To, const FColor& Color, float Thickness, float LifeTime) const;
	void UpdateLevelRing();
	void ApplyLevelStats(bool bFullHeal);
	FLinearColor GetTypeColor() const;
	void Explode();

	TWeakObjectPtr<ADeadfallZombie> CurrentTarget;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> LevelRingMID;

	// Level-1 stats; upgrade multipliers are applied relative to these.
	float BaseDamage = 24.f;
	float BaseFireRate = 6.5f;
	float BaseRangeCm = 2200.f;
	float BaseMaxHp = 320.f;
	float BaseBurnDps = 18.f;
	int32 BaseTeslaChains = 3;

	/** Current head yaw relative to the actor, in degrees. */
	float HeadYawOffset = 0.f;
	/** Import correction that puts the barrel of the imported head mesh on +X. Resolved in InitDefense, 0 for placeholder heads. */
	float HeadAssetYawOffset = 0.f;
	float HeadHeightCm = 118.f;

	float FireCooldown = 0.f;
	float RetargetCooldown = 0.f;
	float LightIntensity = 0.f;
	float IdleTime = 0.f;

	bool bHasHead = false;
	bool bInitialized = false;
	bool bDestroyed = false;
};
