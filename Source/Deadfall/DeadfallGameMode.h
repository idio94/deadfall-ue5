// DEADFALL - Quarantine Sector 07
// ADeadfallGameMode - round-based tower defense director, economy, command menu controller
// and the state hub every other gameplay class reads from.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "DeadfallTypes.h"
#include "DeadfallGameMode.generated.h"

class ADeadfallBuildPad;
class ADeadfallCharacter;
class ADeadfallDefense;
class ADeadfallPowerCore;
class ADeadfallStormDirector;
class ADeadfallVfxManager;
class ADeadfallZombie;
class APlayerController;
class UDeadfallSoundSynthesizer;

/**
 * The run director.
 *
 * Round flow:  Prep (15 s) -> WaveActive -> BetweenWaves (20 s, 25 s after a boss) -> WaveActive ...
 * and GameOver once the Power Core is breached or the operator dies.
 *
 * Besides the wave director it owns the credit pool, every purchase (defenses, core, weapons,
 * supplies), the command menu open / tab state, and the transient HUD state (banner, toast,
 * kill feed, hitmarker, damage flash). The HUD and the command overlay only ever read from here.
 */
UCLASS()
class DEADFALL_API ADeadfallGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ADeadfallGameMode();

	virtual void Tick(float DeltaSeconds) override;

	/** Spawns the operator at DeadfallConfig::PlayerSpawn when the level has no PlayerStart. */
	virtual void RestartPlayer(AController* NewPlayer) override;

	// --- Getters ------------------------------------------------------------------------------

	UDeadfallSoundSynthesizer* GetSoundSynth() const { return SoundSynth; }
	ADeadfallPowerCore* GetPowerCore() const { return PowerCore; }
	ADeadfallVfxManager* GetVfx() const { return VfxManager; }
	ADeadfallStormDirector* GetStormDirector() const { return StormDirector; }
	const TArray<TObjectPtr<ADeadfallBuildPad>>& GetBuildPads() const { return BuildPads; }
	const TArray<TWeakObjectPtr<ADeadfallZombie>>& GetActiveZombies() const { return ActiveZombies; }

	int32 GetCredits() const { return SupplyCredits; }

	/** The wave being fought, or the upcoming wave while in Prep / BetweenWaves. Starts at 1. */
	int32 GetCurrentWave() const { return CurrentWave; }

	/** Zombies still queued for this wave plus the ones alive in the arena. */
	int32 GetRemainingZombies() const;

	EDeadfallGamePhase GetGamePhase() const { return GamePhase; }

	/** Seconds left before the next wave starts. 0 outside Prep / BetweenWaves. */
	float GetPrepTimer() const { return PrepTimer; }

	int32 GetTotalKills() const { return TotalKills; }
	int32 GetTotalHeadshots() const { return TotalHeadshots; }
	int32 GetScore() const { return Score; }

	/** Shots that hit, as a percentage in [0, 100]. 0 before the first shot. */
	float GetAccuracy() const;

	FString GetGameOverReason() const { return GameOverReason; }

	EDeadfallDefenseType GetSelectedBlueprint() const { return SelectedBlueprint; }
	bool IsCommandMenuOpen() const { return bCommandMenuOpen; }

	/** 0 = weapons / armory, 1 = defenses. */
	int32 GetActiveCommandTab() const { return ActiveCommandTab; }

	/** Newest entry first. */
	const TArray<FDeadfallKillFeedItem>& GetKillFeed() const { return KillFeed; }

	FString GetBannerTitle() const { return BannerTitle; }
	FString GetBannerSub() const { return BannerSub; }
	float GetBannerTimer() const { return BannerTimer; }
	FLinearColor GetBannerColor() const { return BannerColor; }

	FString GetToastText() const { return ToastText; }
	float GetToastTimer() const { return ToastTimer; }
	bool IsToastWarning() const { return bToastWarning; }

	float GetHitmarkerTimer() const { return HitmarkerTimer; }
	bool WasHitmarkerHeadshot() const { return bHitmarkerHead; }
	bool WasHitmarkerKill() const { return bHitmarkerKill; }

	/** 1 right after the operator is hit, decaying to 0. */
	float GetDamageFlash() const { return DamageFlash; }

	FString GetCommandMessage() const { return CommandMessage; }
	bool WasCommandMessageOk() const { return bCommandMessageOk; }
	float GetCommandMessageTimer() const { return CommandMessageTimer; }

	/** The living Alpha of the current wave, or nullptr. */
	ADeadfallZombie* GetActiveBoss() const;

	// --- World & gameplay -----------------------------------------------------------------------

	/**
	 * Nearest living defense within MaxRangeCm (2D distance) of Origin, or nullptr.
	 * Barricades are slightly preferred, so they soak up the horde in front of the turrets.
	 */
	ADeadfallDefense* FindNearestDefense(const FVector& Origin, float MaxRangeCm) const;

	/** Routes zombie damage to the operator and flashes the HUD. Ignored once the run is over. */
	void DamagePlayer(float Amount, const FVector& SourceLocation);

	/** Called exactly once by a zombie when it dies. Awards score and credits and feeds the HUD. */
	void NotifyZombieKilled(ADeadfallZombie* Zombie, bool bHeadshot, bool bFromTurret, const FString& SourceTag, int32 ScoreValue, int32 CreditValue);

	/** Called by a defense right before it destroys itself. The pad frees itself. */
	void OnDefenseDestroyed(int32 PadIndex);

	void NotifyHitmarker(bool bHeadshot, bool bKill);
	void NotifyDamageFlash(float Intensity);
	void RecordShot(bool bHit);

	void ShowToast(const FString& Text, bool bWarning = false);
	void ShowBanner(const FString& Title, const FString& Sub, const FLinearColor& Color, float Duration = 3.2f);
	void AddKillFeed(const FString& Text, int32 Points, const FLinearColor& Color);

	// --- Economy / defense / menu commands ------------------------------------------------------
	// Every bool command returns true if it went through. Success or failure is always reported
	// through GetCommandMessage(), and as a toast while the command menu is closed.

	/**
	 * TabIndex 0 opens the weapons tab, 1 the defenses tab (asking for the tab that is already
	 * showing closes the menu), -1 toggles the menu on its current tab.
	 * Shows / hides the overlay through the HUD and switches the input mode.
	 */
	void ToggleCommandMenu(int32 TabIndex = -1);
	void SetCommandTab(int32 TabIndex);

	/** Dir >= 0 selects the next blueprint, Dir < 0 the previous one. Wraps around. */
	void CycleBlueprint(int32 Dir);
	void SelectBlueprint(EDeadfallDefenseType Type);

	bool PlaceDefenseOnPad(int32 PadIndex, EDeadfallDefenseType Type);
	bool UpgradeDefenseOnPad(int32 PadIndex);
	bool RepairDefenseOnPad(int32 PadIndex);
	bool SellDefenseOnPad(int32 PadIndex);

	bool RepairCore();
	bool UpgradeCoreShield();

	bool BuyWeapon(EDeadfallWeaponId WeaponId);

	/** SupplyId is one of "ammo", "armor", "medkit", "frags" (case-insensitive). */
	bool BuySupply(const FString& SupplyId);

	/** Starts the next wave right away. Only valid in Prep / BetweenWaves. */
	bool SkipPrepPhase();

	void TriggerGameOver(const FString& Reason);

	/** Wipes the arena, the economy and the stats, respawns the operator and starts a new Prep phase. */
	void RestartRun();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	// --- Round flow -----------------------------------------------------------------------------

	/** NextWave becomes CurrentWave. Phase is Prep for wave 1, BetweenWaves afterwards. */
	void StartPrepPhase(float Seconds, int32 NextWave);
	void StartWave();
	void TickWave(float DeltaSeconds);
	void CompleteWave();
	void BuildSpawnQueue(int32 Wave);
	void SpawnNextZombie();

	/** Drops dead / destroyed zombies from ActiveZombies and refreshes AliveCount. */
	void PruneZombies();

	/** Counts down every HUD-facing timer. */
	void TickPresentation(float DeltaSeconds);

	// --- World setup ----------------------------------------------------------------------------

	/** Finds the level's Power Core and build pads, spawning the default layout if they are missing. */
	void DiscoverOrSpawnWorldActors();
	void BindPowerCore();
	void HandleCoreHit();
	void ResetRunState();

	// --- Helpers --------------------------------------------------------------------------------

	ADeadfallBuildPad* FindPad(int32 PadIndex) const;
	APlayerController* GetPrimaryPlayerController() const;
	ADeadfallCharacter* GetPlayerCharacter() const;

	void SetCommandMenuOpen(bool bOpen);
	void SetCommandFeedback(const FString& Message, bool bOk);

	/** Reports a refused command (message + error blip). Always returns false. */
	bool FailCommand(const FString& Message);
	bool FailInsufficientCredits(int32 Cost);
	bool TrySpend(int32 Cost);

	// --- World references -----------------------------------------------------------------------

	UPROPERTY(Transient)
	TObjectPtr<UDeadfallSoundSynthesizer> SoundSynth;

	UPROPERTY(Transient)
	TObjectPtr<ADeadfallPowerCore> PowerCore;

	UPROPERTY(Transient)
	TObjectPtr<ADeadfallVfxManager> VfxManager;

	UPROPERTY(Transient)
	TObjectPtr<ADeadfallStormDirector> StormDirector;

	/** Sorted by PadIndex. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<ADeadfallBuildPad>> BuildPads;

	TArray<TWeakObjectPtr<ADeadfallZombie>> ActiveZombies;

	/** Type of every zombie this director spawned, so kills can be named without asking the zombie. */
	TMap<TWeakObjectPtr<ADeadfallZombie>, EDeadfallZombieType> ZombieTypes;

	TWeakObjectPtr<ADeadfallZombie> ActiveBoss;

	// --- Round state ----------------------------------------------------------------------------

	EDeadfallGamePhase GamePhase = EDeadfallGamePhase::Prep;
	int32 CurrentWave = 1;
	float PrepTimer = 0.f;

	/** Seconds since the current prep phase started. */
	float PrepElapsed = 0.f;

	/** Zombies still to spawn this wave, in spawn order. */
	TArray<EDeadfallZombieType> SpawnQueue;
	float SpawnTimer = 0.f;
	int32 AliveCount = 0;

	FString GameOverReason;

	// --- Economy / stats ------------------------------------------------------------------------

	int32 SupplyCredits = DeadfallConfig::StartCredits;
	int32 TotalKills = 0;
	int32 TotalHeadshots = 0;
	int32 Score = 0;
	int32 ShotsFired = 0;
	int32 ShotsHit = 0;

	// --- Command menu ---------------------------------------------------------------------------

	EDeadfallDefenseType SelectedBlueprint = EDeadfallDefenseType::Sentry;
	bool bCommandMenuOpen = false;
	int32 ActiveCommandTab = 0;

	FString CommandMessage;
	bool bCommandMessageOk = true;
	float CommandMessageTimer = 0.f;

	// --- HUD state ------------------------------------------------------------------------------

	TArray<FDeadfallKillFeedItem> KillFeed;

	FString BannerTitle;
	FString BannerSub;
	float BannerTimer = 0.f;
	FLinearColor BannerColor = FLinearColor::White;

	FString ToastText;
	float ToastTimer = 0.f;
	bool bToastWarning = false;

	float HitmarkerTimer = 0.f;
	bool bHitmarkerHead = false;
	bool bHitmarkerKill = false;

	float DamageFlash = 0.f;

	/** Throttles the "core under attack" toast. */
	float CoreAlertCooldown = 0.f;
};
