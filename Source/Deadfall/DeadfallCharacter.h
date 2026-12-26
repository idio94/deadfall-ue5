// DEADFALL UE5 - first-person tactical operator (the player pawn).
// Six weapons, frag grenades, flashlight, Cinema / Bodycam optics, Kevlar armor and the
// contextual Tower Defense controls (build, upgrade, repair, sell).

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "DeadfallTypes.h"
#include "DeadfallCharacter.generated.h"

class ADeadfallGameMode;
class APlayerController;
class APointLight;
class AStaticMeshActor;
class UCameraComponent;
class UDeadfallSoundSynthesizer;
class UInputComponent;
class UMaterialInterface;
class UPointLightComponent;
class UPostProcessComponent;
class USceneComponent;
class USpotLightComponent;
class UStaticMesh;
class UStaticMeshComponent;

/**
 * The player.
 *
 * Input needs no assets: every key is bound directly in SetupPlayerInputComponent and WASD / sprint
 * are polled in Tick.
 *
 *   LMB fire          RMB aim            R reload (restart when the run is over)
 *   1..6 / wheel      weapons            G frag grenade        F flashlight      B optics
 *   E interact        X next blueprint   H repair              V sell
 *   Tab command menu  Esc close menu     Enter skip prep
 *   Space jump        LCtrl / C crouch   LShift sprint
 *
 * All game-mode coupling lives in the .cpp, so this header only needs DeadfallTypes.h.
 */
UCLASS()
class DEADFALL_API ADeadfallCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	ADeadfallCharacter();

	virtual void Tick(float DeltaSeconds) override;
	virtual void OnStartCrouch(float HalfHeightAdjust, float ScaledHalfHeightAdjust) override;
	virtual void OnEndCrouch(float HalfHeightAdjust, float ScaledHalfHeightAdjust) override;

	// ---------------------------------------------------------------- Components

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|Player")
	TObjectPtr<UCameraComponent> FirstPersonCamera;

	/** View-model anchor. Lerps between the hipfire and the ADS offset. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|Player")
	TObjectPtr<USceneComponent> WeaponPivot;

	/** Swaps between the six first-person weapon meshes. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|Player")
	TObjectPtr<UStaticMeshComponent> WeaponMesh;

	/** Movable muzzle flash so Lumen picks up the bounce. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|Player")
	TObjectPtr<UPointLightComponent> MuzzleLight;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|Player")
	TObjectPtr<USpotLightComponent> Flashlight;

	/** Unbound grade: blend weight 0 in Cinema mode, 1 in Bodycam mode. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Deadfall|Player")
	TObjectPtr<UPostProcessComponent> BodycamPP;

	// ---------------------------------------------------------------- State (read by HUD / game mode / command overlay)

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	float Health = 100.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	float MaxHealth = 100.f;

	/** Kevlar. Absorbs 65% of incoming damage until it runs out. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	float Armor = 0.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	float MaxArmor = 100.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	float Stamina = 100.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	float MaxStamina = 100.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	int32 FragCount = 2;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	int32 MaxFrags = 4;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	bool bIsDead = false;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	bool bIsAds = false;

	/** 0..1 blend between the hipfire and the ADS pose. Drives the scope overlay and the optic dot on the HUD. */
	float GetAdsAlpha() const { return AdsAlpha; }

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	bool bIsSprinting = false;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	bool bFlashlightOn = false;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	bool bBodycamMode = false;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	bool bIsReloading = false;

	/** 0..1 while bIsReloading, otherwise 0. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	float ReloadProgress = 0.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	EDeadfallWeaponId CurrentWeaponId = EDeadfallWeaponId::MK18;

	/** Current cone half-angle in degrees (stance, movement and bloom included). Drives the crosshair. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	float CurrentSpreadDeg = 1.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	TSet<EDeadfallWeaponId> OwnedWeapons;

	/** Rounds in the magazine, per weapon. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	TMap<EDeadfallWeaponId, int32> AmmoInMag;

	/** Reserve rounds, per weapon. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	TMap<EDeadfallWeaponId, int32> AmmoReserve;

	/** What the crosshair is on right now: a pad, a defense, the power core or the armory. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Deadfall|Player")
	FDeadfallHoverInfo CurrentHover;

	// ---------------------------------------------------------------- Tuning

	/** 1.0 = the classic engine feel. Multiplied by 0.6 while aiming down sights. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Player|Tuning")
	float MouseSensitivity = 1.f;

	/**
	 * Extra rotation for the imported weapon meshes, added on top of the measured import correction
	 * (DeadfallAssets::GetNormalizedAssetForwardYawOffset, applied in RefreshWeaponMesh). Leave at zero
	 * unless a mesh needs a manual nudge.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Player|Tuning")
	FRotator WeaponMeshRotationOffset = FRotator::ZeroRotator;

	/** Applied to the imported weapon meshes (not to the placeholder box). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Player|Tuning")
	FVector WeaponMeshScale = FVector::OneVector;

	// ---------------------------------------------------------------- API

	/** Armor soaks 65% of Amount first. Reaching 0 HP ends the run through the game mode. */
	void TakePlayerDamage(float Amount, const FVector& SourceLocation);

	void HealFull();
	void AddArmorFull();
	/** Full magazines and starting reserves for every owned weapon. */
	void RefillAllAmmo();
	void RestockFrags();

	/** Returns false if the weapon was already owned. */
	bool UnlockWeapon(EDeadfallWeaponId Id, bool bAutoEquip);

	/** Returns false if the weapon is not owned. */
	bool SwitchWeapon(EDeadfallWeaponId Id);

	bool IsWeaponOwned(EDeadfallWeaponId Id) const;

	/** Magazine / reserve of the weapon in hand. */
	int32 GetAmmoInMag() const;
	int32 GetAmmoReserve() const;

	const FDeadfallWeaponConfig& GetCurrentWeaponConfig() const { return DeadfallConfig::GetWeaponConfig(CurrentWeaponId); }

	/** Fresh run: full health, no armor, starting loadout, back at DeadfallConfig::PlayerSpawn. */
	void ResetPlayer();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

private:
	/** A frag in flight. Simulated here so the grenade needs no actor class of its own. */
	struct FGrenadeSim
	{
		FVector Location = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		float FuseRemaining = 0.f;
		TWeakObjectPtr<AStaticMeshActor> Visual;
	};

	/** A fading explosion light. */
	struct FBlastFlash
	{
		TWeakObjectPtr<APointLight> Light;
		float Age = 0.f;
	};

	// ---- Input handlers -------------------------------------------------
	void OnFirePressed();
	void OnFireReleased();
	void OnAdsPressed();
	void OnAdsReleased();
	void OnLookYaw(float Value);
	void OnLookPitch(float Value);
	void OnReloadPressed();
	void OnFlashlightPressed();
	void OnGrenadePressed();
	void OnWeaponSlot1();
	void OnWeaponSlot2();
	void OnWeaponSlot3();
	void OnWeaponSlot4();
	void OnWeaponSlot5();
	void OnWeaponSlot6();
	void OnWeaponNext();
	void OnWeaponPrev();
	void OnInteractPressed();
	void OnCycleBlueprintPressed();
	void OnRepairPressed();
	void OnSellPressed();
	void OnMenuPressed();
	void OnEscapePressed();
	void OnSkipPrepPressed();
	void OnOpticsPressed();
	void OnJumpPressed();
	void OnJumpReleased();
	void OnCrouchPressed();
	void OnCrouchReleased();

	// ---- Per-frame updates ----------------------------------------------
	void UpdateMovement(float DeltaSeconds, APlayerController* PC, bool bCanAct);
	void UpdateWeapon(float DeltaSeconds, bool bCanAct);
	void UpdateRecoil(float DeltaSeconds);
	void UpdateViewModel(float DeltaSeconds);
	void UpdateHover(ADeadfallGameMode* GM, bool bCanAct);
	void UpdateGrenades(float DeltaSeconds);
	void UpdateBlastFlashes(float DeltaSeconds);

	// ---- Weapons --------------------------------------------------------
	void FireShot(const FDeadfallWeaponConfig& Cfg);
	bool StartReload();
	void FinishReload();
	void CancelReload();
	void ResetLoadout();
	void RefreshWeaponMesh();
	void HandleWeaponSlot(int32 SlotIndex);
	void CycleWeapon(int32 Direction);
	void TriggerMuzzleFlash(float Scale);

	// ---- Grenades -------------------------------------------------------
	void ThrowGrenade();
	void ExplodeGrenade(const FVector& Location);
	void ClearTransientEffects();

	// ---- Misc -----------------------------------------------------------
	void SetFlashlight(bool bOn);
	void SetBodycamMode(bool bBodycam);
	void Die();

	/** Turns the view by a number of degrees (positive = right / up), whatever the input scales are. */
	void AddLookDegrees(float YawDeg, float PitchDeg);
	void CalibrateLookScales(APlayerController* PC);

	FVector GetAimDirection() const;
	FRotator GetAimRotation() const;

	/** True while the player must not act: dead, run over, or command menu open. */
	bool IsGameplayBlocked() const;

	ADeadfallGameMode* GetDeadfallGameMode() const;
	UDeadfallSoundSynthesizer* GetSoundSynth() const;

	// ---- Assets ---------------------------------------------------------

	/** /Engine/BasicShapes/Sphere - the grenade visual. */
	UPROPERTY()
	TObjectPtr<UStaticMesh> GrenadeMesh;

	/** /Engine/BasicShapes/BasicShapeMaterial - tinted through its "Color" parameter. */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> ShapeMaterial;

	/** First-person meshes already resolved, keyed by weapon. */
	UPROPERTY(Transient)
	TMap<EDeadfallWeaponId, TObjectPtr<UStaticMesh>> WeaponMeshCache;

	// ---- Runtime --------------------------------------------------------

	TArray<FGrenadeSim> Grenades;
	TArray<FBlastFlash> BlastFlashes;

	bool bFireHeld = false;
	bool bAdsHeld = false;
	/** Left mouse button state polled on the previous Tick: the press edge queues a semi-auto shot. */
	bool bPrevPolledFireDown = false;
	bool bDryFireNotified = false;
	bool bStaminaExhausted = false;
	bool bLookScalesCalibrated = false;

	/** Seconds a semi-auto trigger pull stays queued, so fast clicks are not eaten by the fire-rate cooldown. */
	float SemiShotBuffer = 0.f;
	float FireCooldown = 0.f;
	float EquipTimer = 0.f;
	float ReloadElapsed = 0.f;
	float GrenadeCooldown = 0.f;
	float StaminaRegenTimer = 0.f;

	float SpreadBloom = 0.f;
	/** Recoil still to be fed into the view, in degrees. */
	float PendingRecoilPitch = 0.f;
	float PendingRecoilYaw = 0.f;

	float AdsAlpha = 0.f;
	float SprintAlpha = 0.f;
	float WeaponKick = 0.f;
	float BobTime = 0.f;
	float CrouchCameraOffset = 0.f;
	float DeathCameraDrop = 0.f;

	float MuzzleFlashRemaining = 0.f;
	float MuzzleFlashPeak = 0.f;

	/** Degrees of view rotation produced by one unit of AddControllerYawInput / AddControllerPitchInput. */
	float LookYawDegPerUnit = 2.5f;
	float LookPitchDegPerUnit = -2.5f;
};
