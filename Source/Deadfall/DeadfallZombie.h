// DEADFALL UE5 - the infected: Walker, Runner, Spitter, Brute and the Alpha Juggernaut boss.
// One character class drives all five archetypes with a hybrid tower-defense AI.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "DeadfallTypes.h"
#include "DeadfallZombie.generated.h"

class ADeadfallGameMode;
class APawn;
class UAnimSequence;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPointLightComponent;
class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;
struct FHitResult;

/**
 * A single zombie.
 *
 * Spawn it, then call InitZombie() once. Movement is plain steering through AddMovementInput
 * (goal seeking + obstacle sidestepping + separation), so it works with or without a NavMesh.
 *
 * Target priority, re-evaluated every tick:
 *   1. the player, when close or when the player recently hurt this zombie
 *   2. the nearest defense within reach
 *   3. the Power Core
 *
 * Visuals use the imported skeletal mesh when it exists and a tinted placeholder body
 * (engine basic shapes) when it does not, so gameplay never depends on imported art.
 */
UCLASS()
class DEADFALL_API ADeadfallZombie : public ACharacter
{
	GENERATED_BODY()

public:
	ADeadfallZombie();

	virtual void Tick(float DeltaTime) override;

	// ---------------------------------------------------------------- Components

	/** Parent of the placeholder body parts. Sits at the feet so leans and the death collapse pivot there. */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	TObjectPtr<USceneComponent> FallbackRoot;

	/** Warm orange while burning, cold blue while slowed, faint eye glow on placeholder bodies. */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	TObjectPtr<UPointLightComponent> StatusLight;

	/** Pulsing crimson light. Only visible on the Alpha boss. */
	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	TObjectPtr<UPointLightComponent> BossLight;

	// ---------------------------------------------------------------- Tuning

	/**
	 * Extra yaw for the imported skeletal mesh, added on top of the measured import correction
	 * (DeadfallAssets::GetNormalizedAssetForwardYawOffset, applied in SetupVisuals). Leave at zero
	 * unless a mesh needs a manual nudge.
	 */
	UPROPERTY(EditAnywhere, Category = "Deadfall|Zombie|Tuning")
	float MeshYawOffset = 0.f;

	/** Scales the imported mesh so its height matches the archetype capsule, whatever its import units. */
	UPROPERTY(EditAnywhere, Category = "Deadfall|Zombie|Tuning")
	bool bAutoFitMeshHeight = true;

	// ---------------------------------------------------------------- Public API

	/** Call once right after spawning. Applies archetype stats, sizes the capsule and builds the visuals. */
	void InitZombie(EDeadfallZombieType InType, int32 WaveNumber);

	bool IsAlive() const { return bAlive; }

	/**
	 * Applies damage (headshot / armour multipliers are applied here).
	 * @return true if this hit killed the zombie. IsAlive() is already false by the time it returns true.
	 */
	bool ApplyZombieDamage(float Damage, bool bHeadshot, const FVector& HitLocation, const FVector& HitDir, bool bFromTurret, const FString& SourceTag);

	/** Slows movement for Duration seconds. Does not stack; the longer duration wins. */
	void ApplySlow(float Duration);

	/** Sets the zombie on fire. Does not stack; the stronger Dps and longer duration win. */
	void ApplyBurn(float Dps, float Duration);

	FVector GetChestLocation() const;

	/** Roughly the centre of the head. Handy for headshot checks and aim assists. */
	FVector GetHeadLocation() const;

	EDeadfallZombieType GetZombieType() const { return ZombieType; }
	bool IsBoss() const { return ZombieType == EDeadfallZombieType::AlphaBoss; }
	float GetHp() const { return Hp; }
	float GetMaxHp() const { return MaxHp; }

	/** "WALKER", "RUNNER", "SPITTER", "BRUTE" or "ALPHA JUGGERNAUT". */
	FString GetDisplayName() const;

private:
	enum class ETargetKind : uint8
	{
		None,
		Player,
		Defense,
		Core
	};

	enum class EStatusLightMode : uint8
	{
		Off,
		Eyes,
		Slow,
		Burn
	};

	struct FTargetInfo
	{
		ETargetKind Kind = ETargetKind::None;
		AActor* Actor = nullptr;
		/** Where to walk to. */
		FVector Point = FVector::ZeroVector;
		/** Where ranged attacks land. */
		FVector AimPoint = FVector::ZeroVector;
		/** 2D melee reach measured to Point. */
		float Reach = 0.f;
	};

	// Setup.
	void SetupVisuals();
	void BuildFallbackBody();
	void ClearFallbackBody();
	UMaterialInstanceDynamic* AddFallbackPart(UStaticMesh* Shape, const FVector& RelLocation, const FRotator& RelRotation, const FVector& RelScale, const FLinearColor& Color, bool bCastShadow);

	// AI.
	APawn* FindPlayerPawn() const;
	FTargetInfo SelectTarget(ADeadfallGameMode* GM, APawn* Player) const;
	void UpdateSteering(float DeltaTime, const FVector& GoalPoint, const AActor* GoalActor, bool bHoldPosition);
	void ProbeSurroundings(const FVector& DesiredDir, const AActor* GoalActor);
	bool SweepBlocked(const FVector& Dir, float Distance, const AActor* IgnoredActor, FHitResult& OutHit) const;
	void TurnToward(const FVector& Dir, float DeltaTime);

	// Attacks.
	void ResolveMeleeSwing(ADeadfallGameMode* GM);
	/** Spitter ranged attack. Returns true while the spitter should hold its ground and keep spitting. */
	bool TickSpitter(ADeadfallGameMode* GM, const FTargetInfo& Target, float Dist2D);
	bool HasClearShot(const FVector& Start, const FVector& End, const AActor* TargetActor) const;
	void TickAcid(float DeltaTime, ADeadfallGameMode* GM);

	// Presentation.
	void UpdateStatusLight();
	void UpdateBodyPose();
	void ApplyVisualTilt(const FQuat& Tilt);
	void PlayVocal(ADeadfallGameMode* GM) const;

	// Death.
	void Die(bool bHeadshot, bool bFromTurret, const FString& SourceTag);
	void TickDeath(float DeltaTime);

	// ---------------------------------------------------------------- State

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	EDeadfallZombieType ZombieType = EDeadfallZombieType::Walker;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	float Hp = 100.f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	float MaxHp = 100.f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	float MoveSpeed = 210.f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	float AttackDamage = 12.f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	float AttackRange = 175.f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	float AttackInterval = 1.15f;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	int32 ScoreValue = 100;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	int32 CreditValue = 80;

	UPROPERTY(VisibleAnywhere, Category = "Deadfall|Zombie")
	bool bAlive = true;

	// ---------------------------------------------------------------- Assets / visuals

	/** /Engine/BasicShapes/BasicShapeMaterial - tinted through its "Color" parameter. */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> TintSourceMaterial;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CylinderShape;

	UPROPERTY()
	TObjectPtr<UStaticMesh> SphereShape;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> FallbackParts;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BodyTint;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> LocomotionAnim;

	FQuat MeshBaseRotation = FQuat::Identity;
	FLinearColor BodyColor = FLinearColor::Gray;
	FLinearColor EyeColor = FLinearColor::Yellow;

	bool bInitialized = false;
	bool bHasSkeletalVisual = false;

	// ---------------------------------------------------------------- Status effects

	float BurnTimer = 0.f;
	float BurnDps = 0.f;
	float EmberTimer = 0.f;
	float SlowTimer = 0.f;
	float PlayerAggroTimer = 0.f;
	EStatusLightMode StatusLightMode = EStatusLightMode::Off;

	// ---------------------------------------------------------------- Melee

	float AttackCooldown = 0.f;
	/** > 0 while a swing is winding up; the hit lands when it reaches 0. */
	float SwingWindup = 0.f;
	float SwingWindupDuration = 0.3f;
	float SwingReach = 0.f;
	ETargetKind SwingKind = ETargetKind::None;
	TWeakObjectPtr<AActor> SwingActor;

	// ---------------------------------------------------------------- Spitter acid

	float SpitCooldown = 0.f;
	bool bSpitLineClear = false;
	bool bAcidInFlight = false;
	FVector AcidStart = FVector::ZeroVector;
	FVector AcidEnd = FVector::ZeroVector;
	float AcidElapsed = 0.f;
	float AcidFlightTime = 0.f;
	ETargetKind AcidKind = ETargetKind::None;
	TWeakObjectPtr<AActor> AcidVictim;

	// ---------------------------------------------------------------- Steering

	FVector SteerDir = FVector::ForwardVector;
	FVector SeparationPush = FVector::ZeroVector;
	/** -1 / +1 while sidestepping an obstacle, 0 when heading straight for the goal. */
	float AvoidSide = 0.f;
	float AvoidAngleDeg = 0.f;
	float AvoidHoldTimer = 0.f;
	float ProbeTimer = 0.f;
	float StuckTimer = 0.f;
	/** Per-zombie tie breaker so a crowd does not all dodge the same way. */
	float SidePreference = 1.f;

	// ---------------------------------------------------------------- Presentation state

	float VocalTimer = 0.f;
	float LungeTimer = 0.f;
	/** 1 right after a hit, decaying to 0. */
	float HitFlinch = 0.f;
	float AppliedLeanDeg = 0.f;
	float AppliedHitFlash = 0.f;
	float AppliedAnimRate = 1.f;
	float BossPulseTime = 0.f;

	// ---------------------------------------------------------------- Death

	FVector LastHitDirection = FVector::ZeroVector;
	FVector DeathTiltAxis = FVector::RightVector;
	float DeathElapsed = 0.f;
};
