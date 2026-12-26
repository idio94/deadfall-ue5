// DEADFALL - Quarantine Sector 07
// ADeadfallGameMode - round-based tower defense director, economy, command menu controller
// and state hub.
//
// Calls this file makes into sibling gameplay classes (everything else goes through engine API):
//
//   ADeadfallZombie
//     void InitZombie(EDeadfallZombieType InType, int32 InWave);   // once, right after spawning
//     bool IsAlive() const;
//
//   ADeadfallCharacter
//     void TakePlayerDamage(float Amount, const FVector& SourceLocation);
//     bool IsWeaponOwned(EDeadfallWeaponId WeaponId) const;
//     bool UnlockWeapon(EDeadfallWeaponId WeaponId, bool bAutoEquip);
//     void RefillAllAmmo();
//     void AddArmorFull();
//     void HealFull();
//     void RestockFrags();
//
//   ADeadfallHUD
//     void SetCommandMenuVisible(bool bVisible);
//
// The operator is expected to call TriggerGameOver() itself when it dies.

#include "DeadfallGameMode.h"

#include "Deadfall.h"
#include "DeadfallBuildPad.h"
#include "DeadfallCharacter.h"
#include "DeadfallDefense.h"
#include "DeadfallHUD.h"
#include "DeadfallPowerCore.h"
#include "DeadfallSoundSynthesizer.h"
#include "DeadfallStormDirector.h"
#include "DeadfallVfx.h"
#include "DeadfallZombie.h"

#include "Algo/Sort.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "InputCoreTypes.h"

// Named (not anonymous) so nothing collides with other .cpp files in unity builds.
namespace DeadfallGameModePrivate
{
	// --- Wave director ------------------------------------------------------------------------

	const int32 MinWaveSize = 8;
	const int32 MaxWaveSize = 90;
	const int32 BossWaveInterval = 5;

	/** Zero-based position of the Alpha in a boss wave's spawn order: it is the 3rd spawn. */
	const int32 BossSpawnSlot = 2;

	/** Spawning pauses while this many zombies are alive, so late waves stay playable. */
	const int32 MaxAliveZombies = 40;

	const int32 WaveClearBaseCredits = 350;
	const int32 WaveClearCreditsPerWave = 100;

	const float FirstSpawnDelay = 1.6f;
	const float SpawnIntervalBase = 1.25f;
	const float SpawnIntervalPerWave = 0.06f;
	const float SpawnIntervalMin = 0.3f;

	/** Seconds a prep phase ignores the polled Enter key, so the key press that restarted the run cannot skip it. */
	const float SkipKeyLockout = 0.35f;

	/** Zombies spawn this high above the ground plane and are pushed out of geometry if needed. */
	const float ZombieSpawnZ = 110.f;

	/** A spawn rectangle on the arena perimeter (cm). */
	struct FBreachPoint
	{
		float X;
		float Y;
		float HalfX;
		float HalfY;
	};

	// Four breaches across the north viaduct (X 2800..3200, Y -1800..1800) and one on each flank
	// (X 600..1600, Y -2800 / +2800).
	const FBreachPoint BreachPoints[] =
	{
		{ 3000.f, -1350.f, 200.f, 450.f },
		{ 3000.f,  -450.f, 200.f, 450.f },
		{ 3000.f,   450.f, 200.f, 450.f },
		{ 3000.f,  1350.f, 200.f, 450.f },
		{ 1100.f, -2800.f, 500.f,   0.f },
		{ 1100.f,  2800.f, 500.f,   0.f }
	};

	/** The Alpha always comes straight down the viaduct, through one of the two centre breaches. */
	const int32 BossBreachFirst = 1;
	const int32 BossBreachLast = 2;

	// --- Targeting ----------------------------------------------------------------------------

	/** Barricades count as this much closer than they are when zombies pick a defense to attack. */
	const float BarricadeTargetBias = 0.8f;

	// --- Command menu -------------------------------------------------------------------------

	const int32 NumCommandTabs = 2;
	const float CommandMessageSeconds = 2.8f;

	// --- HUD ----------------------------------------------------------------------------------

	const int32 MaxKillFeedItems = 6;
	const float KillFeedSeconds = 4.5f;
	const float ToastSeconds = 2.6f;
	const float WarningToastSeconds = 3.4f;
	const float HitmarkerSeconds = 0.18f;
	const float KillHitmarkerSeconds = 0.32f;
	const float DamageFlashDecayPerSecond = 1.8f;
	const float CoreAlertToastInterval = 6.f;

	const FLinearColor BannerCyan(0.1f, 0.85f, 1.f);
	const FLinearColor BannerAmber(1.f, 0.62f, 0.05f);
	const FLinearColor BannerEmerald(0.06f, 0.92f, 0.42f);
	const FLinearColor BannerCrimson(1.f, 0.1f, 0.12f);

	const FLinearColor FeedKillColor(0.92f, 0.94f, 0.96f);
	const FLinearColor FeedHeadshotColor(1.f, 0.8f, 0.15f);
	const FLinearColor FeedTurretColor(0.35f, 0.95f, 1.f);
	const FLinearColor FeedBossColor(1.f, 0.25f, 0.3f);

	bool IsBossWave(int32 Wave)
	{
		return Wave > 0 && (Wave % BossWaveInterval) == 0;
	}

	/** Regular zombies in a wave (the Alpha of a boss wave comes on top). */
	int32 GetWaveSize(int32 Wave)
	{
		const float W = static_cast<float>(Wave);
		return FMath::Clamp(8 + FMath::FloorToInt(W * 3.5f + W * W * 0.15f), MinWaveSize, MaxWaveSize);
	}

	/** Walkers only at first; Runners join on wave 2, Spitters on wave 3, Brutes on wave 4. */
	EDeadfallZombieType RollZombieType(int32 Wave)
	{
		const float W = static_cast<float>(Wave);
		const float BruteChance = Wave >= 4 ? FMath::Min(0.14f, 0.02f + 0.015f * W) : 0.f;
		const float SpitterChance = Wave >= 3 ? FMath::Min(0.20f, 0.05f + 0.02f * W) : 0.f;
		const float RunnerChance = Wave >= 2 ? FMath::Min(0.34f, 0.10f + 0.03f * W) : 0.f;

		float Roll = FMath::FRand();
		if (Roll < BruteChance)
		{
			return EDeadfallZombieType::Brute;
		}
		Roll -= BruteChance;
		if (Roll < SpitterChance)
		{
			return EDeadfallZombieType::Spitter;
		}
		Roll -= SpitterChance;
		if (Roll < RunnerChance)
		{
			return EDeadfallZombieType::Runner;
		}
		return EDeadfallZombieType::Walker;
	}

	float GetSpawnInterval(int32 Wave)
	{
		const float Interval = FMath::Max(SpawnIntervalMin, SpawnIntervalBase - SpawnIntervalPerWave * static_cast<float>(Wave));
		return Interval * FMath::FRandRange(0.75f, 1.25f);
	}

	const TCHAR* GetZombieName(EDeadfallZombieType Type)
	{
		switch (Type)
		{
		case EDeadfallZombieType::Walker:    return TEXT("WALKER");
		case EDeadfallZombieType::Runner:    return TEXT("RUNNER");
		case EDeadfallZombieType::Spitter:   return TEXT("SPITTER");
		case EDeadfallZombieType::Brute:     return TEXT("BRUTE");
		case EDeadfallZombieType::AlphaBoss: return TEXT("ALPHA");
		default:                             return TEXT("HOSTILE");
		}
	}
}

ADeadfallGameMode::ADeadfallGameMode()
{
	DefaultPawnClass = ADeadfallCharacter::StaticClass();
	HUDClass = ADeadfallHUD::StaticClass();
	PrimaryActorTick.bCanEverTick = true;
}

// ============================================================================
// Lifecycle
// ============================================================================

void ADeadfallGameMode::BeginPlay()
{
	Super::BeginPlay();

	SoundSynth = NewObject<UDeadfallSoundSynthesizer>(this);
	SoundSynth->Initialize(this);

	DiscoverOrSpawnWorldActors();
	BindPowerCore();

	ResetRunState();
	StartPrepPhase(DeadfallConfig::PrepSeconds, 1);

	UE_LOG(LogDeadfall, Log, TEXT("Run started: core=%s pads=%d credits=%d"),
		PowerCore ? TEXT("yes") : TEXT("no"), BuildPads.Num(), SupplyCredits);
}

void ADeadfallGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (PowerCore)
	{
		PowerCore->OnCoreHitAlert = nullptr;
		PowerCore->OnCoreDestroyed = nullptr;
	}

	Super::EndPlay(EndPlayReason);
}

void ADeadfallGameMode::RestartPlayer(AController* NewPlayer)
{
	// A level with PlayerStarts keeps the stock behaviour. A blank test level gets the operator
	// at the configured spawn, facing north toward the viaduct.
	if (NewPlayer)
	{
		if (UWorld* World = GetWorld())
		{
			TActorIterator<APlayerStart> StartIt(World);
			if (!StartIt)
			{
				RestartPlayerAtTransform(NewPlayer, FTransform(FRotator::ZeroRotator, DeadfallConfig::PlayerSpawn));
				return;
			}
		}
	}

	Super::RestartPlayer(NewPlayer);
}

void ADeadfallGameMode::Tick(float DeltaSeconds)
{
	using namespace DeadfallGameModePrivate;

	Super::Tick(DeltaSeconds);

	TickPresentation(DeltaSeconds);
	PruneZombies();

	switch (GamePhase)
	{
	case EDeadfallGamePhase::Prep:
	case EDeadfallGamePhase::BetweenWaves:
	{
		PrepElapsed += DeltaSeconds;
		PrepTimer = FMath::Max(0.f, PrepTimer - DeltaSeconds);

		// Enter skips the countdown. Polled here so it works whatever the pawn binds; a second
		// SkipPrepPhase() call from the pawn in the same frame is a harmless no-op.
		bool bSkipPressed = false;
		if (PrepElapsed >= SkipKeyLockout)
		{
			if (const APlayerController* PC = GetPrimaryPlayerController())
			{
				bSkipPressed = PC->WasInputKeyJustPressed(EKeys::Enter);
			}
		}

		if (PrepTimer <= 0.f || bSkipPressed)
		{
			StartWave();
		}
		break;
	}

	case EDeadfallGamePhase::WaveActive:
		TickWave(DeltaSeconds);
		break;

	default:
		break;
	}
}

void ADeadfallGameMode::TickPresentation(float DeltaSeconds)
{
	using namespace DeadfallGameModePrivate;

	BannerTimer = FMath::Max(0.f, BannerTimer - DeltaSeconds);
	ToastTimer = FMath::Max(0.f, ToastTimer - DeltaSeconds);
	HitmarkerTimer = FMath::Max(0.f, HitmarkerTimer - DeltaSeconds);
	CommandMessageTimer = FMath::Max(0.f, CommandMessageTimer - DeltaSeconds);
	CoreAlertCooldown = FMath::Max(0.f, CoreAlertCooldown - DeltaSeconds);
	DamageFlash = FMath::Max(0.f, DamageFlash - DamageFlashDecayPerSecond * DeltaSeconds);

	for (int32 Index = KillFeed.Num() - 1; Index >= 0; --Index)
	{
		KillFeed[Index].TimeRemaining -= DeltaSeconds;
		if (KillFeed[Index].TimeRemaining <= 0.f)
		{
			KillFeed.RemoveAt(Index);
		}
	}
}

// ============================================================================
// World setup
// ============================================================================

void ADeadfallGameMode::DiscoverOrSpawnWorldActors()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// ---- Power Core -------------------------------------------------------
	PowerCore = nullptr;
	for (TActorIterator<ADeadfallPowerCore> It(World); It; ++It)
	{
		PowerCore = *It;
		break;
	}
	if (!PowerCore)
	{
		PowerCore = World->SpawnActor<ADeadfallPowerCore>(ADeadfallPowerCore::StaticClass(), DeadfallConfig::CoreLocation, FRotator::ZeroRotator, SpawnParams);
		UE_LOG(LogDeadfall, Log, TEXT("No Power Core in the level: spawned one at %s"), *DeadfallConfig::CoreLocation.ToString());
	}

	// ---- Build pads -------------------------------------------------------
	TArray<ADeadfallBuildPad*> FoundPads;
	for (TActorIterator<ADeadfallBuildPad> It(World); It; ++It)
	{
		FoundPads.Add(*It);
	}

	if (FoundPads.Num() == 0)
	{
		for (const FDeadfallPadSpec& Spec : DeadfallConfig::GetPadSpecs())
		{
			ADeadfallBuildPad* Pad = World->SpawnActor<ADeadfallBuildPad>(ADeadfallBuildPad::StaticClass(), Spec.Location, FRotator(0.f, Spec.YawDeg, 0.f), SpawnParams);
			if (Pad)
			{
				Pad->SetPadInfo(Spec.PadIndex, Spec.Label.ToString());
				FoundPads.Add(Pad);
			}
		}
		UE_LOG(LogDeadfall, Log, TEXT("No build pads in the level: spawned %d from the default layout"), FoundPads.Num());
	}

	Algo::SortBy(FoundPads, [](const ADeadfallBuildPad* Pad) { return Pad->PadIndex; });

	BuildPads.Reset(FoundPads.Num());
	for (ADeadfallBuildPad* Pad : FoundPads)
	{
		BuildPads.Add(Pad);
	}

	// ---- VFX Manager ------------------------------------------------------
	VfxManager = nullptr;
	for (TActorIterator<ADeadfallVfxManager> It(World); It; ++It)
	{
		VfxManager = *It;
		break;
	}
	if (!VfxManager)
	{
		VfxManager = World->SpawnActor<ADeadfallVfxManager>(ADeadfallVfxManager::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
		UE_LOG(LogDeadfall, Log, TEXT("No VFX manager in the level: spawned ADeadfallVfxManager"));
	}

	// ---- Storm Director ---------------------------------------------------
	StormDirector = nullptr;
	for (TActorIterator<ADeadfallStormDirector> It(World); It; ++It)
	{
		StormDirector = *It;
		break;
	}
	if (!StormDirector)
	{
		StormDirector = World->SpawnActor<ADeadfallStormDirector>(ADeadfallStormDirector::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
		UE_LOG(LogDeadfall, Log, TEXT("No Storm director in the level: spawned ADeadfallStormDirector"));
	}
}

void ADeadfallGameMode::BindPowerCore()
{
	if (!PowerCore)
	{
		UE_LOG(LogDeadfall, Warning, TEXT("ADeadfallGameMode: no Power Core - the run cannot be lost through a core breach."));
		return;
	}

	// Weak captures: the core clears both callbacks in its EndPlay, and so does ours.
	const TWeakObjectPtr<ADeadfallGameMode> WeakThis(this);

	PowerCore->OnCoreHitAlert = [WeakThis]()
	{
		if (ADeadfallGameMode* GameMode = WeakThis.Get())
		{
			GameMode->HandleCoreHit();
		}
	};

	PowerCore->OnCoreDestroyed = [WeakThis]()
	{
		if (ADeadfallGameMode* GameMode = WeakThis.Get())
		{
			GameMode->TriggerGameOver(TEXT("POWER CORE BREACHED"));
		}
	};
}

void ADeadfallGameMode::HandleCoreHit()
{
	using namespace DeadfallGameModePrivate;

	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		return;
	}

	if (SoundSynth)
	{
		SoundSynth->PlayCoreAlert();
	}

	if (CoreAlertCooldown <= 0.f)
	{
		CoreAlertCooldown = CoreAlertToastInterval;
		ShowToast(TEXT("POWER CORE UNDER ATTACK"), /*bWarning=*/ true);
	}
}

void ADeadfallGameMode::ResetRunState()
{
	if (VfxManager)
	{
		VfxManager->ClearAllEffects();
	}

	GamePhase = EDeadfallGamePhase::Prep;
	CurrentWave = 1;
	PrepTimer = 0.f;
	PrepElapsed = 0.f;
	SpawnQueue.Reset();
	SpawnTimer = 0.f;
	GameOverReason.Reset();

	SupplyCredits = DeadfallConfig::StartCredits;
	TotalKills = 0;
	TotalHeadshots = 0;
	Score = 0;
	ShotsFired = 0;
	ShotsHit = 0;

	SelectedBlueprint = EDeadfallDefenseType::Sentry;
	ActiveCommandTab = 0;
	CommandMessage.Reset();
	bCommandMessageOk = true;
	CommandMessageTimer = 0.f;

	KillFeed.Reset();
	BannerTitle.Reset();
	BannerSub.Reset();
	BannerTimer = 0.f;
	ToastText.Reset();
	ToastTimer = 0.f;
	bToastWarning = false;
	HitmarkerTimer = 0.f;
	bHitmarkerHead = false;
	bHitmarkerKill = false;
	DamageFlash = 0.f;
	CoreAlertCooldown = 0.f;
}

// ============================================================================
// Round flow
// ============================================================================

void ADeadfallGameMode::StartPrepPhase(float Seconds, int32 NextWave)
{
	using namespace DeadfallGameModePrivate;

	CurrentWave = FMath::Max(NextWave, 1);
	GamePhase = CurrentWave <= 1 ? EDeadfallGamePhase::Prep : EDeadfallGamePhase::BetweenWaves;
	PrepTimer = FMath::Max(Seconds, 0.f);
	PrepElapsed = 0.f;
	SpawnQueue.Reset();
	SpawnTimer = 0.f;

	if (GamePhase == EDeadfallGamePhase::Prep)
	{
		ShowBanner(
			TEXT("PREPARE DEFENSES"),
			FString::Printf(TEXT("WAVE 1 IN %d SECONDS  -  PRESS ENTER TO START EARLY"), FMath::RoundToInt(PrepTimer)),
			BannerCyan,
			4.5f);
	}
}

bool ADeadfallGameMode::SkipPrepPhase()
{
	if (GamePhase != EDeadfallGamePhase::Prep && GamePhase != EDeadfallGamePhase::BetweenWaves)
	{
		return false;
	}

	StartWave();
	return true;
}

void ADeadfallGameMode::StartWave()
{
	using namespace DeadfallGameModePrivate;

	CurrentWave = FMath::Max(CurrentWave, 1);
	GamePhase = EDeadfallGamePhase::WaveActive;
	PrepTimer = 0.f;

	BuildSpawnQueue(CurrentWave);
	SpawnTimer = FirstSpawnDelay;

	const bool bBossWave = IsBossWave(CurrentWave);
	const FString Sub = bBossWave
		? FString(TEXT("ALPHA SIGNATURE DETECTED  -  HOLD THE CORE"))
		: FString::Printf(TEXT("%d HOSTILES INBOUND"), SpawnQueue.Num());
	ShowBanner(FString::Printf(TEXT("WAVE %d"), CurrentWave), Sub, bBossWave ? BannerCrimson : BannerAmber);

	if (SoundSynth)
	{
		SoundSynth->PlayWaveHorn(bBossWave);
	}

	UE_LOG(LogDeadfall, Log, TEXT("Wave %d started: %d zombies%s"), CurrentWave, SpawnQueue.Num(), bBossWave ? TEXT(" (boss wave)") : TEXT(""));
}

void ADeadfallGameMode::BuildSpawnQueue(int32 Wave)
{
	using namespace DeadfallGameModePrivate;

	const int32 Total = GetWaveSize(Wave);

	SpawnQueue.Reset(Total + 1);
	for (int32 Index = 0; Index < Total; ++Index)
	{
		SpawnQueue.Add(RollZombieType(Wave));
	}

	if (IsBossWave(Wave))
	{
		SpawnQueue.Insert(EDeadfallZombieType::AlphaBoss, FMath::Min(BossSpawnSlot, SpawnQueue.Num()));
	}
}

void ADeadfallGameMode::TickWave(float DeltaSeconds)
{
	using namespace DeadfallGameModePrivate;

	SpawnTimer -= DeltaSeconds;
	if (SpawnQueue.Num() > 0 && SpawnTimer <= 0.f && AliveCount < MaxAliveZombies)
	{
		SpawnNextZombie();
		SpawnTimer = GetSpawnInterval(CurrentWave);
	}

	if (SpawnQueue.Num() == 0 && AliveCount == 0)
	{
		CompleteWave();
	}
}

void ADeadfallGameMode::SpawnNextZombie()
{
	using namespace DeadfallGameModePrivate;

	UWorld* World = GetWorld();
	if (!World || SpawnQueue.Num() == 0)
	{
		return;
	}

	// Popped up front: a failed spawn must not stall the wave.
	const EDeadfallZombieType Type = SpawnQueue[0];
	SpawnQueue.RemoveAt(0);

	const bool bBoss = Type == EDeadfallZombieType::AlphaBoss;
	const int32 BreachIndex = bBoss
		? FMath::RandRange(BossBreachFirst, BossBreachLast)
		: FMath::RandRange(0, static_cast<int32>(UE_ARRAY_COUNT(BreachPoints)) - 1);
	const FBreachPoint& Breach = BreachPoints[BreachIndex];

	const FVector Location(
		Breach.X + FMath::FRandRange(-Breach.HalfX, Breach.HalfX),
		Breach.Y + FMath::FRandRange(-Breach.HalfY, Breach.HalfY),
		ZombieSpawnZ);

	// Face the Power Core.
	const FVector ToCore = DeadfallConfig::CoreLocation - Location;
	const FRotator Rotation(0.f, static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(ToCore.Y, ToCore.X))), 0.f);

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;

	ADeadfallZombie* Zombie = World->SpawnActor<ADeadfallZombie>(ADeadfallZombie::StaticClass(), Location, Rotation, SpawnParams);
	if (!Zombie)
	{
		UE_LOG(LogDeadfall, Warning, TEXT("Wave %d: failed to spawn zombie type %d at breach %d"), CurrentWave, static_cast<int32>(Type), BreachIndex);
		return;
	}

	Zombie->InitZombie(Type, CurrentWave);

	const TWeakObjectPtr<ADeadfallZombie> WeakZombie(Zombie);
	ActiveZombies.Add(WeakZombie);
	ZombieTypes.Add(WeakZombie, Type);
	AliveCount = ActiveZombies.Num();

	if (bBoss)
	{
		ActiveBoss = Zombie;
		ShowBanner(TEXT("ALPHA INBOUND"), TEXT("CONCENTRATE ALL FIRE"), BannerCrimson, 3.6f);
		if (SoundSynth)
		{
			SoundSynth->PlayWaveHorn(/*bBoss=*/ true);
		}
	}
}

void ADeadfallGameMode::PruneZombies()
{
	// Covers zombies that left the world without reporting a kill (fell out of the map, deleted
	// by hand, ...), so a wave can never hang on a ghost entry.
	for (int32 Index = ActiveZombies.Num() - 1; Index >= 0; --Index)
	{
		// Non-const on purpose: this must compile whether or not ADeadfallZombie::IsAlive() is const.
		ADeadfallZombie* Zombie = ActiveZombies[Index].Get();
		if (!IsValid(Zombie) || !Zombie->IsAlive())
		{
			ZombieTypes.Remove(ActiveZombies[Index]);
			ActiveZombies.RemoveAtSwap(Index);
		}
	}

	AliveCount = ActiveZombies.Num();
}

void ADeadfallGameMode::CompleteWave()
{
	using namespace DeadfallGameModePrivate;

	if (GamePhase != EDeadfallGamePhase::WaveActive)
	{
		return;
	}

	const int32 ClearedWave = CurrentWave;
	const int32 Reward = WaveClearBaseCredits + ClearedWave * WaveClearCreditsPerWave;
	SupplyCredits += Reward;

	const bool bBossWave = IsBossWave(ClearedWave);
	const float PrepSeconds = bBossWave ? DeadfallConfig::PostBossPrepSeconds : DeadfallConfig::BetweenWaveSeconds;

	ActiveBoss.Reset();
	StartPrepPhase(PrepSeconds, ClearedWave + 1);

	ShowBanner(
		FString::Printf(TEXT("WAVE %d CLEARED"), ClearedWave),
		FString::Printf(TEXT("+%d CR  -  WAVE %d IN %d SECONDS  -  PRESS ENTER TO SKIP"), Reward, ClearedWave + 1, FMath::RoundToInt(PrepSeconds)),
		BannerEmerald,
		4.f);

	if (SoundSynth)
	{
		SoundSynth->PlayBuyResult(/*bSuccess=*/ true);
	}

	UE_LOG(LogDeadfall, Log, TEXT("Wave %d cleared: +%d credits (now %d)"), ClearedWave, Reward, SupplyCredits);
}

void ADeadfallGameMode::TriggerGameOver(const FString& Reason)
{
	using namespace DeadfallGameModePrivate;

	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		return;
	}

	GamePhase = EDeadfallGamePhase::GameOver;
	GameOverReason = Reason;
	PrepTimer = 0.f;
	SpawnQueue.Reset();

	if (bCommandMenuOpen)
	{
		SetCommandMenuOpen(false);
	}

	ShowBanner(TEXT("MISSION FAILED"), Reason, BannerCrimson, 6.f);
	if (SoundSynth)
	{
		SoundSynth->PlayWaveHorn(/*bBoss=*/ true);
	}

	UE_LOG(LogDeadfall, Log, TEXT("Game over on wave %d: %s (kills=%d score=%d)"), CurrentWave, *Reason, TotalKills, Score);
}

void ADeadfallGameMode::RestartRun()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (bCommandMenuOpen)
	{
		SetCommandMenuOpen(false);
	}

	// ---- Arena ------------------------------------------------------------
	for (TActorIterator<ADeadfallZombie> It(World); It; ++It)
	{
		It->Destroy();
	}
	ActiveZombies.Reset();
	ZombieTypes.Reset();
	ActiveBoss.Reset();
	AliveCount = 0;

	for (ADeadfallBuildPad* Pad : BuildPads)
	{
		if (IsValid(Pad))
		{
			Pad->ClearDefense();
		}
	}

	if (PowerCore)
	{
		PowerCore->ResetCore();
	}

	// ---- Operator ---------------------------------------------------------
	// A brand new pawn is the simplest way to get full health, the starting loadout and the
	// spawn position back, without this class knowing anything about the pawn's internals.
	if (APlayerController* PC = GetPrimaryPlayerController())
	{
		if (APawn* OldPawn = PC->GetPawn())
		{
			PC->UnPossess();
			OldPawn->Destroy();
		}
		RestartPlayer(PC);
	}

	// ---- Run --------------------------------------------------------------
	ResetRunState();
	StartPrepPhase(DeadfallConfig::PrepSeconds, 1);

	UE_LOG(LogDeadfall, Log, TEXT("Run restarted."));
}

// ============================================================================
// Getters
// ============================================================================

int32 ADeadfallGameMode::GetRemainingZombies() const
{
	return SpawnQueue.Num() + AliveCount;
}

float ADeadfallGameMode::GetAccuracy() const
{
	return ShotsFired > 0 ? 100.f * static_cast<float>(ShotsHit) / static_cast<float>(ShotsFired) : 0.f;
}

ADeadfallZombie* ADeadfallGameMode::GetActiveBoss() const
{
	ADeadfallZombie* Boss = ActiveBoss.Get();
	return (IsValid(Boss) && Boss->IsAlive()) ? Boss : nullptr;
}

// ============================================================================
// World & gameplay
// ============================================================================

ADeadfallDefense* ADeadfallGameMode::FindNearestDefense(const FVector& Origin, float MaxRangeCm) const
{
	using namespace DeadfallGameModePrivate;

	ADeadfallDefense* Best = nullptr;
	double BestWeightedDist = TNumericLimits<double>::Max();

	for (const ADeadfallBuildPad* Pad : BuildPads)
	{
		if (!IsValid(Pad))
		{
			continue;
		}

		ADeadfallDefense* Defense = Pad->DeployedDefense.Get();
		if (!IsValid(Defense) || !Defense->IsAlive())
		{
			continue;
		}

		// The range check uses the real distance; only the ranking is biased.
		const double Dist = FVector::Dist2D(Origin, Defense->GetActorLocation());
		if (Dist > MaxRangeCm)
		{
			continue;
		}

		const double WeightedDist = Defense->DefenseType == EDeadfallDefenseType::Barricade ? Dist * BarricadeTargetBias : Dist;
		if (WeightedDist < BestWeightedDist)
		{
			BestWeightedDist = WeightedDist;
			Best = Defense;
		}
	}

	return Best;
}

void ADeadfallGameMode::DamagePlayer(float Amount, const FVector& SourceLocation)
{
	if (GamePhase == EDeadfallGamePhase::GameOver || Amount <= 0.f)
	{
		return;
	}

	ADeadfallCharacter* Player = GetPlayerCharacter();
	if (!Player)
	{
		return;
	}

	Player->TakePlayerDamage(Amount, SourceLocation);
	NotifyDamageFlash(FMath::Clamp(Amount / 40.f, 0.3f, 1.f));
}

void ADeadfallGameMode::NotifyZombieKilled(ADeadfallZombie* Zombie, bool bHeadshot, bool bFromTurret, const FString& SourceTag, int32 ScoreValue, int32 CreditValue)
{
	using namespace DeadfallGameModePrivate;

	// ---- Bookkeeping ------------------------------------------------------
	EDeadfallZombieType Type = EDeadfallZombieType::Count;
	bool bBoss = false;

	if (Zombie)
	{
		const TWeakObjectPtr<ADeadfallZombie> Key(Zombie);
		if (const EDeadfallZombieType* KnownType = ZombieTypes.Find(Key))
		{
			Type = *KnownType;
		}
		ZombieTypes.Remove(Key);
		ActiveZombies.RemoveSwap(Key);

		const ADeadfallZombie* Boss = ActiveBoss.Get();
		bBoss = (Boss && Boss == Zombie) || Type == EDeadfallZombieType::AlphaBoss;
		if (Boss && Boss == Zombie)
		{
			ActiveBoss.Reset();
		}
	}
	AliveCount = ActiveZombies.Num();

	// ---- Rewards ----------------------------------------------------------
	++TotalKills;
	if (bHeadshot && !bFromTurret)
	{
		++TotalHeadshots;
	}
	Score += FMath::Max(ScoreValue, 0);
	SupplyCredits += FMath::Max(CreditValue, 0);

	// ---- HUD --------------------------------------------------------------
	const TCHAR* ZombieName = GetZombieName(bBoss ? EDeadfallZombieType::AlphaBoss : Type);

	if (bBoss)
	{
		AddKillFeed(TEXT("ALPHA ELIMINATED"), ScoreValue, FeedBossColor);
		ShowBanner(TEXT("ALPHA ELIMINATED"), FString::Printf(TEXT("+%d CR BOUNTY"), FMath::Max(CreditValue, 0)), BannerEmerald, 3.6f);
	}
	else if (bFromTurret)
	{
		const FString Source = SourceTag.IsEmpty() ? FString(TEXT("TURRET")) : SourceTag.ToUpper();
		AddKillFeed(FString::Printf(TEXT("%s > %s"), *Source, ZombieName), ScoreValue, FeedTurretColor);
	}
	else if (bHeadshot)
	{
		AddKillFeed(FString::Printf(TEXT("HEADSHOT - %s"), ZombieName), ScoreValue, FeedHeadshotColor);
	}
	else
	{
		AddKillFeed(FString::Printf(TEXT("%s DOWN"), ZombieName), ScoreValue, FeedKillColor);
	}
}

void ADeadfallGameMode::OnDefenseDestroyed(int32 PadIndex)
{
	// Called from ADeadfallDefense::Explode(), before the actor is destroyed: the pad still
	// points at it here and frees itself through its own OnDestroyed handler.
	FString What(TEXT("DEFENSE"));
	FString Where;

	if (const ADeadfallBuildPad* Pad = FindPad(PadIndex))
	{
		Where = Pad->PadLabel;
		if (const ADeadfallDefense* Defense = Pad->DeployedDefense.Get())
		{
			What = DeadfallConfig::GetDefenseConfig(Defense->DefenseType).ShortName.ToString();
		}
	}

	ShowToast(
		Where.IsEmpty()
			? FString::Printf(TEXT("%s DESTROYED"), *What)
			: FString::Printf(TEXT("%s DESTROYED - %s"), *What, *Where),
		/*bWarning=*/ true);
}

void ADeadfallGameMode::NotifyHitmarker(bool bHeadshot, bool bKill)
{
	using namespace DeadfallGameModePrivate;

	HitmarkerTimer = bKill ? KillHitmarkerSeconds : HitmarkerSeconds;
	bHitmarkerHead = bHeadshot;
	bHitmarkerKill = bKill;

	if (SoundSynth)
	{
		SoundSynth->PlayHitmarker(bHeadshot, bKill);
	}
}

void ADeadfallGameMode::NotifyDamageFlash(float Intensity)
{
	DamageFlash = FMath::Max(DamageFlash, FMath::Clamp(Intensity, 0.f, 1.f));
}

void ADeadfallGameMode::RecordShot(bool bHit)
{
	++ShotsFired;
	if (bHit)
	{
		++ShotsHit;
	}
}

void ADeadfallGameMode::ShowToast(const FString& Text, bool bWarning)
{
	using namespace DeadfallGameModePrivate;

	ToastText = Text;
	bToastWarning = bWarning;
	ToastTimer = bWarning ? WarningToastSeconds : ToastSeconds;
}

void ADeadfallGameMode::ShowBanner(const FString& Title, const FString& Sub, const FLinearColor& Color, float Duration)
{
	BannerTitle = Title;
	BannerSub = Sub;
	BannerColor = Color;
	BannerTimer = FMath::Max(Duration, 0.f);
}

void ADeadfallGameMode::AddKillFeed(const FString& Text, int32 Points, const FLinearColor& Color)
{
	using namespace DeadfallGameModePrivate;

	FDeadfallKillFeedItem Item;
	Item.Text = FText::FromString(Text);
	Item.Points = Points;
	Item.Color = Color;
	Item.TimeRemaining = KillFeedSeconds;

	KillFeed.Insert(Item, 0);
	if (KillFeed.Num() > MaxKillFeedItems)
	{
		KillFeed.SetNum(MaxKillFeedItems);
	}
}

// ============================================================================
// Command menu
// ============================================================================

void ADeadfallGameMode::ToggleCommandMenu(int32 TabIndex)
{
	using namespace DeadfallGameModePrivate;

	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		if (bCommandMenuOpen)
		{
			SetCommandMenuOpen(false);
		}
		return;
	}

	if (TabIndex < 0)
	{
		SetCommandMenuOpen(!bCommandMenuOpen);
		return;
	}

	const int32 Tab = FMath::Clamp(TabIndex, 0, NumCommandTabs - 1);
	if (bCommandMenuOpen && ActiveCommandTab == Tab)
	{
		SetCommandMenuOpen(false);
		return;
	}

	ActiveCommandTab = Tab;
	SetCommandMenuOpen(true);
}

void ADeadfallGameMode::SetCommandTab(int32 TabIndex)
{
	ActiveCommandTab = FMath::Clamp(TabIndex, 0, DeadfallGameModePrivate::NumCommandTabs - 1);
}

void ADeadfallGameMode::SetCommandMenuOpen(bool bOpen)
{
	bCommandMenuOpen = bOpen;

	APlayerController* PC = GetPrimaryPlayerController();
	if (!PC)
	{
		return;
	}

	if (ADeadfallHUD* HUD = Cast<ADeadfallHUD>(PC->GetHUD()))
	{
		HUD->SetCommandMenuVisible(bOpen);
	}

	if (bOpen)
	{
		// Game + UI: the overlay gets the mouse, while the keys that close the menu still reach the pawn.
		FInputModeGameAndUI InputMode;
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		InputMode.SetHideCursorDuringCapture(false);
		PC->SetInputMode(InputMode);
		PC->bShowMouseCursor = true;
		PC->SetIgnoreLookInput(true);
	}
	else
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->bShowMouseCursor = false;
		PC->ResetIgnoreLookInput();
	}
}

void ADeadfallGameMode::SetCommandFeedback(const FString& Message, bool bOk)
{
	CommandMessage = Message;
	bCommandMessageOk = bOk;
	CommandMessageTimer = DeadfallGameModePrivate::CommandMessageSeconds;

	// World interactions (building straight on a pad, cycling blueprints) happen with the menu closed.
	if (!bCommandMenuOpen)
	{
		ShowToast(Message, /*bWarning=*/ !bOk);
	}
}

bool ADeadfallGameMode::FailCommand(const FString& Message)
{
	SetCommandFeedback(Message, /*bOk=*/ false);
	if (SoundSynth)
	{
		SoundSynth->PlayBuyResult(/*bSuccess=*/ false);
	}
	return false;
}

bool ADeadfallGameMode::FailInsufficientCredits(int32 Cost)
{
	return FailCommand(FString::Printf(TEXT("INSUFFICIENT CREDITS - SHORT BY %d CR"), FMath::Max(Cost - SupplyCredits, 0)));
}

bool ADeadfallGameMode::TrySpend(int32 Cost)
{
	if (Cost < 0 || SupplyCredits < Cost)
	{
		return false;
	}

	SupplyCredits -= Cost;
	return true;
}

void ADeadfallGameMode::CycleBlueprint(int32 Dir)
{
	const int32 Count = static_cast<int32>(EDeadfallDefenseType::Count);
	const int32 Step = Dir >= 0 ? 1 : -1;
	const int32 Index = (static_cast<int32>(SelectedBlueprint) + Step + Count) % Count;

	SelectBlueprint(static_cast<EDeadfallDefenseType>(Index));
}

void ADeadfallGameMode::SelectBlueprint(EDeadfallDefenseType Type)
{
	if (Type >= EDeadfallDefenseType::Count)
	{
		return;
	}

	SelectedBlueprint = Type;

	const FDeadfallDefenseConfig& Config = DeadfallConfig::GetDefenseConfig(Type);
	SetCommandFeedback(FString::Printf(TEXT("BLUEPRINT: %s  -  %d CR"), *Config.Name.ToString(), Config.Price), /*bOk=*/ true);
}

// ============================================================================
// Defenses
// ============================================================================

bool ADeadfallGameMode::PlaceDefenseOnPad(int32 PadIndex, EDeadfallDefenseType Type)
{
	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		return false;
	}
	if (Type >= EDeadfallDefenseType::Count)
	{
		return FailCommand(TEXT("UNKNOWN BLUEPRINT"));
	}

	ADeadfallBuildPad* Pad = FindPad(PadIndex);
	if (!Pad)
	{
		return FailCommand(TEXT("NO BUILD PAD"));
	}
	if (Pad->IsOccupied())
	{
		return FailCommand(FString::Printf(TEXT("%s IS OCCUPIED"), *Pad->PadLabel));
	}

	const FDeadfallDefenseConfig& Config = DeadfallConfig::GetDefenseConfig(Type);
	if (SupplyCredits < Config.Price)
	{
		return FailInsufficientCredits(Config.Price);
	}

	// InitDefense plays the build sound.
	if (!Pad->PlaceDefense(Type))
	{
		return FailCommand(TEXT("DEPLOYMENT FAILED"));
	}

	SupplyCredits -= Config.Price;
	SetCommandFeedback(FString::Printf(TEXT("%s DEPLOYED - %s"), *Config.Name.ToString(), *Pad->PadLabel), /*bOk=*/ true);
	return true;
}

bool ADeadfallGameMode::UpgradeDefenseOnPad(int32 PadIndex)
{
	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		return false;
	}

	ADeadfallBuildPad* Pad = FindPad(PadIndex);
	ADeadfallDefense* Defense = Pad ? Pad->DeployedDefense.Get() : nullptr;
	if (!IsValid(Defense) || !Defense->IsAlive())
	{
		return FailCommand(TEXT("NOTHING TO UPGRADE"));
	}

	// Read before Upgrade(): it reports the cost of the following level afterwards.
	const int32 Cost = Defense->GetUpgradeCost();
	if (Cost <= 0)
	{
		return FailCommand(TEXT("ALREADY AT MAX LEVEL"));
	}
	if (SupplyCredits < Cost)
	{
		return FailInsufficientCredits(Cost);
	}

	// Upgrade() plays the upgrade sound.
	if (!Defense->Upgrade())
	{
		return FailCommand(TEXT("UPGRADE FAILED"));
	}

	SupplyCredits -= Cost;
	SetCommandFeedback(
		FString::Printf(TEXT("%s UPGRADED TO LV.%d"), *DeadfallConfig::GetDefenseConfig(Defense->DefenseType).ShortName.ToString(), Defense->Level),
		/*bOk=*/ true);
	return true;
}

bool ADeadfallGameMode::RepairDefenseOnPad(int32 PadIndex)
{
	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		return false;
	}

	ADeadfallBuildPad* Pad = FindPad(PadIndex);
	ADeadfallDefense* Defense = Pad ? Pad->DeployedDefense.Get() : nullptr;
	if (!IsValid(Defense) || !Defense->IsAlive())
	{
		return FailCommand(TEXT("NOTHING TO REPAIR"));
	}
	if (!Defense->NeedsRepair())
	{
		return FailCommand(TEXT("ALREADY AT FULL INTEGRITY"));
	}
	if (!TrySpend(DeadfallConfig::DefenseRepairCost))
	{
		return FailInsufficientCredits(DeadfallConfig::DefenseRepairCost);
	}

	Defense->Repair();

	SetCommandFeedback(
		FString::Printf(TEXT("%s REPAIRED"), *DeadfallConfig::GetDefenseConfig(Defense->DefenseType).ShortName.ToString()),
		/*bOk=*/ true);
	if (SoundSynth)
	{
		SoundSynth->PlayBuyResult(/*bSuccess=*/ true);
	}
	return true;
}

bool ADeadfallGameMode::SellDefenseOnPad(int32 PadIndex)
{
	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		return false;
	}

	ADeadfallBuildPad* Pad = FindPad(PadIndex);
	ADeadfallDefense* Defense = Pad ? Pad->DeployedDefense.Get() : nullptr;
	if (!IsValid(Defense) || !Defense->IsAlive())
	{
		return FailCommand(TEXT("NOTHING TO SELL"));
	}

	const int32 Refund = Defense->GetSellRefund();
	const FString ShortName = DeadfallConfig::GetDefenseConfig(Defense->DefenseType).ShortName.ToString();

	Pad->ClearDefense();
	SupplyCredits += Refund;

	SetCommandFeedback(FString::Printf(TEXT("%s SOLD  +%d CR"), *ShortName, Refund), /*bOk=*/ true);
	if (SoundSynth)
	{
		SoundSynth->PlayBuildSell();
	}
	return true;
}

// ============================================================================
// Power Core
// ============================================================================

bool ADeadfallGameMode::RepairCore()
{
	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		return false;
	}
	if (!PowerCore)
	{
		return FailCommand(TEXT("NO POWER CORE"));
	}

	FString Message;
	if (!PowerCore->RepairCore(SupplyCredits, Message))
	{
		return FailCommand(Message);
	}

	SetCommandFeedback(Message, /*bOk=*/ true);
	if (SoundSynth)
	{
		SoundSynth->PlayBuyResult(/*bSuccess=*/ true);
	}
	return true;
}

bool ADeadfallGameMode::UpgradeCoreShield()
{
	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		return false;
	}
	if (!PowerCore)
	{
		return FailCommand(TEXT("NO POWER CORE"));
	}

	FString Message;
	if (!PowerCore->UpgradeCoreShield(SupplyCredits, Message))
	{
		return FailCommand(Message);
	}

	SetCommandFeedback(Message, /*bOk=*/ true);
	if (SoundSynth)
	{
		SoundSynth->PlayBuildUpgrade();
	}
	return true;
}

// ============================================================================
// Armory
// ============================================================================

bool ADeadfallGameMode::BuyWeapon(EDeadfallWeaponId WeaponId)
{
	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		return false;
	}
	if (WeaponId >= EDeadfallWeaponId::Count)
	{
		return FailCommand(TEXT("UNKNOWN WEAPON"));
	}

	ADeadfallCharacter* Player = GetPlayerCharacter();
	if (!Player)
	{
		return FailCommand(TEXT("NO OPERATOR"));
	}

	const FDeadfallWeaponConfig& Config = DeadfallConfig::GetWeaponConfig(WeaponId);
	const FString WeaponName = Config.Name.ToString();

	if (Player->IsWeaponOwned(WeaponId))
	{
		return FailCommand(FString::Printf(TEXT("%s ALREADY OWNED"), *WeaponName));
	}
	if (!TrySpend(Config.Price))
	{
		return FailInsufficientCredits(Config.Price);
	}

	Player->UnlockWeapon(WeaponId, /*bAutoEquip=*/ true);

	SetCommandFeedback(FString::Printf(TEXT("%s ACQUIRED - SLOT %d"), *WeaponName, Config.Slot), /*bOk=*/ true);
	if (SoundSynth)
	{
		SoundSynth->PlayBuyResult(/*bSuccess=*/ true);
	}
	return true;
}

bool ADeadfallGameMode::BuySupply(const FString& SupplyId)
{
	if (GamePhase == EDeadfallGamePhase::GameOver)
	{
		return false;
	}

	enum class ESupply : uint8 { Ammo, Armor, Medkit, Frags };

	ESupply Supply = ESupply::Ammo;
	int32 Cost = 0;
	if (SupplyId.Equals(TEXT("ammo"), ESearchCase::IgnoreCase))
	{
		Supply = ESupply::Ammo;
		Cost = DeadfallConfig::SupplyAmmoCost;
	}
	else if (SupplyId.Equals(TEXT("armor"), ESearchCase::IgnoreCase))
	{
		Supply = ESupply::Armor;
		Cost = DeadfallConfig::SupplyArmorCost;
	}
	else if (SupplyId.Equals(TEXT("medkit"), ESearchCase::IgnoreCase))
	{
		Supply = ESupply::Medkit;
		Cost = DeadfallConfig::SupplyMedkitCost;
	}
	else if (SupplyId.Equals(TEXT("frags"), ESearchCase::IgnoreCase))
	{
		Supply = ESupply::Frags;
		Cost = DeadfallConfig::SupplyFragsCost;
	}
	else
	{
		return FailCommand(FString::Printf(TEXT("UNKNOWN SUPPLY: %s"), *SupplyId.ToUpper()));
	}

	ADeadfallCharacter* Player = GetPlayerCharacter();
	if (!Player)
	{
		return FailCommand(TEXT("NO OPERATOR"));
	}

	if (Supply == ESupply::Armor && Player->Armor >= Player->MaxArmor - 0.5f)
	{
		return FailCommand(TEXT("ARMOR ALREADY FULL"));
	}
	if (Supply == ESupply::Medkit && Player->Health >= Player->MaxHealth - 0.5f)
	{
		return FailCommand(TEXT("HEALTH ALREADY FULL"));
	}
	if (Supply == ESupply::Frags && Player->FragCount >= Player->MaxFrags)
	{
		return FailCommand(TEXT("FRAGS ALREADY FULL"));
	}

	if (!TrySpend(Cost))
	{
		return FailInsufficientCredits(Cost);
	}

	FString Message;
	switch (Supply)
	{
	case ESupply::Ammo:
		Player->RefillAllAmmo();
		Message = TEXT("AMMO RESUPPLIED");
		break;

	case ESupply::Armor:
		Player->AddArmorFull();
		Message = TEXT("ARMOR PLATES FITTED");
		break;

	case ESupply::Medkit:
		Player->HealFull();
		Message = TEXT("MEDKIT APPLIED");
		break;

	case ESupply::Frags:
		Player->RestockFrags();
		Message = TEXT("FRAGS RESTOCKED");
		break;
	}

	SetCommandFeedback(Message, /*bOk=*/ true);
	if (SoundSynth)
	{
		SoundSynth->PlayBuyResult(/*bSuccess=*/ true);
	}
	return true;
}

// ============================================================================
// Helpers
// ============================================================================

ADeadfallBuildPad* ADeadfallGameMode::FindPad(int32 PadIndex) const
{
	// Pads placed by hand may carry any index, so this never assumes PadIndex == array index.
	for (ADeadfallBuildPad* Pad : BuildPads)
	{
		if (IsValid(Pad) && Pad->PadIndex == PadIndex)
		{
			return Pad;
		}
	}
	return nullptr;
}

APlayerController* ADeadfallGameMode::GetPrimaryPlayerController() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetFirstPlayerController() : nullptr;
}

ADeadfallCharacter* ADeadfallGameMode::GetPlayerCharacter() const
{
	const APlayerController* PC = GetPrimaryPlayerController();
	return PC ? Cast<ADeadfallCharacter>(PC->GetPawn()) : nullptr;
}
