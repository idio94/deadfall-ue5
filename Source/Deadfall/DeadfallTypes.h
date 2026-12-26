// DEADFALL - Quarantine Sector 07
// Shared gameplay enums, structs, the static balance tables (DeadfallConfig) and the
// imported-art orientation probe (DeadfallAssets::GetNormalizedAssetForwardYawOffset).

#pragma once

#include "CoreMinimal.h"
#include "Engine/StaticMesh.h"
#include "Logging/LogMacros.h"
#include "Misc/PackageName.h"
#include "UObject/UObjectGlobals.h"
#include "DeadfallTypes.generated.h"

// ---------------------------------------------------------------------------------------------
// Enums
// ---------------------------------------------------------------------------------------------

UENUM(BlueprintType)
enum class EDeadfallWeaponId : uint8
{
	M9 = 0,
	MP7,
	MK18,
	M870,
	M249,
	M110,
	Count UMETA(Hidden)
};

UENUM(BlueprintType)
enum class EDeadfallDefenseType : uint8
{
	Sentry = 0,
	Barricade,
	Flamer,
	Tesla,
	Count UMETA(Hidden)
};

UENUM(BlueprintType)
enum class EDeadfallZombieType : uint8
{
	Walker = 0,
	Runner,
	Spitter,
	Brute,
	AlphaBoss,
	Count UMETA(Hidden)
};

UENUM(BlueprintType)
enum class EDeadfallGamePhase : uint8
{
	Prep = 0,
	WaveActive,
	BetweenWaves,
	GameOver
};

UENUM(BlueprintType)
enum class EDeadfallHoverKind : uint8
{
	None = 0,
	EmptyPad,
	Defense,
	PowerCore,
	Armory
};

// ---------------------------------------------------------------------------------------------
// Structs
// ---------------------------------------------------------------------------------------------

USTRUCT(BlueprintType)
struct FDeadfallWeaponConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	EDeadfallWeaponId Id = EDeadfallWeaponId::M9;

	/** 1-based weapon slot (number key). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	int32 Slot = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	FText Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	FText Category;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	int32 Price = 0;

	/** Damage per pellet (total per shot = Damage * Pellets). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	float Damage = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	int32 Pellets = 1;

	/** Rounds per minute. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	float RPM = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	int32 MagSize = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	int32 ReserveStart = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	float RangeCm = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	float HeadshotMult = 1.f;

	/** Cone half-angle, in degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	float SpreadDeg = 0.f;

	/** Upward kick per shot, in degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	float RecoilPitchDeg = 0.f;

	/** Seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	float ReloadTime = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	bool bFullAuto = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	bool bStartsOwned = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	FText Description;

	/** Exact content path of the first-person mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	FString AssetPath;

	/** Asset name used for the folder-scan fallback (see DeadfallAssets::LoadStaticMesh). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Weapon")
	FString AssetHint;
};

USTRUCT(BlueprintType)
struct FDeadfallDefenseConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	EDeadfallDefenseType Type = EDeadfallDefenseType::Sentry;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	FText Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	FText ShortName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	int32 Price = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	int32 UpgradeCostLv2 = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	int32 UpgradeCostLv3 = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	float MaxHp = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	float Damage = 0.f;

	/** Attacks per second. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	float FireRate = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	float RangeCm = 0.f;

	/** Burn damage per second applied on hit (0 = no burn). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	float BurnDps = 0.f;

	/** Seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	float BurnDuration = 0.f;

	/** Number of chain-lightning jumps (0 = no chaining). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	int32 TeslaChains = 0;

	/** Seconds (0 = no slow). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	float SlowDuration = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	FLinearColor AccentColor = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	FText Description;

	/** Exact content path of the base (or the full, single-piece) mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	FString BaseAssetPath;

	/** Exact content path of the rotating head mesh. Empty for single-piece defenses. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	FString HeadAssetPath;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	FString BaseHint;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Defense")
	FString HeadHint;
};

USTRUCT(BlueprintType)
struct FDeadfallPadSpec
{
	GENERATED_BODY()

	FDeadfallPadSpec() = default;

	FDeadfallPadSpec(int32 InPadIndex, const FText& InLabel, const FVector& InLocation, float InYawDeg)
		: PadIndex(InPadIndex)
		, Label(InLabel)
		, Location(InLocation)
		, YawDeg(InYawDeg)
	{
	}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Pad")
	int32 PadIndex = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Pad")
	FText Label;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Pad")
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|Pad")
	float YawDeg = 0.f;
};

USTRUCT(BlueprintType)
struct FDeadfallKillFeedItem
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	FText Text;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	int32 Points = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	FLinearColor Color = FLinearColor::White;

	/** Seconds left before the entry fades out. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	float TimeRemaining = 0.f;
};

USTRUCT(BlueprintType)
struct FDeadfallHoverInfo
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	EDeadfallHoverKind Kind = EDeadfallHoverKind::None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	int32 PadIndex = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	EDeadfallDefenseType DefenseType = EDeadfallDefenseType::Sentry;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	int32 DefenseLevel = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	float Hp = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	float MaxHp = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	int32 UpgradeCost = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	int32 RepairCost = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	int32 SellRefund = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	bool bCanAfford = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	bool bNeedsRepair = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	bool bCanUpgrade = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deadfall|HUD")
	FText Label;
};

// ---------------------------------------------------------------------------------------------
// Static balance tables
// ---------------------------------------------------------------------------------------------

/**
 * Static game configuration.
 *
 * World space is UE5 centimetres:
 *   +X = North = -ThreeZ * 100
 *   +Y = East  = +ThreeX * 100
 *   +Z = Up
 */
namespace DeadfallConfig
{
	// --- World --------------------------------------------------------------------------------

	inline const FVector PlayerSpawn(-2450.f, 0.f, 110.f);
	inline const FVector CoreLocation(-1400.f, 0.f, 0.f);
	inline const FVector ArmoryLocation(-250.f, 1450.f, 0.f);

	/** Half-extent of the playable arena on X and Y. */
	inline constexpr float ArenaLimitCm = 3550.f;

	// --- Economy / round flow -----------------------------------------------------------------

	inline constexpr int32 StartCredits = 950;
	inline constexpr float PrepSeconds = 15.f;
	inline constexpr float BetweenWaveSeconds = 20.f;
	inline constexpr float PostBossPrepSeconds = 25.f;

	inline constexpr int32 DefenseRepairCost = 100;
	inline constexpr int32 CoreRepairCost = 200;
	inline constexpr float CoreRepairAmount = 250.f;
	inline constexpr int32 CoreUpgradeCost = 500;
	inline constexpr int32 CoreMaxLevel = 3;

	// --- Armory supplies ----------------------------------------------------------------------

	inline constexpr int32 SupplyAmmoCost = 250;
	inline constexpr int32 SupplyArmorCost = 400;
	inline constexpr int32 SupplyMedkitCost = 300;
	inline constexpr int32 SupplyFragsCost = 200;

	// --- Content folders (FolderFallback for the DeadfallAssets loaders) ------------------------

	inline constexpr const TCHAR* WeaponAssetFolder = TEXT("/Game/Deadfall/Weapons");
	inline constexpr const TCHAR* DefenseAssetFolder = TEXT("/Game/Deadfall/Defenses");

	// --- Weapons ------------------------------------------------------------------------------

	/** All weapons, indexed by EDeadfallWeaponId. */
	inline const TArray<FDeadfallWeaponConfig>& GetWeaponConfigs()
	{
		static const TArray<FDeadfallWeaponConfig> Weapons = []()
		{
			TArray<FDeadfallWeaponConfig> Out;
			Out.Reserve(static_cast<int32>(EDeadfallWeaponId::Count));

			{
				FDeadfallWeaponConfig& W = Out.AddDefaulted_GetRef();
				W.Id = EDeadfallWeaponId::M9;
				W.Slot = 1;
				W.Name = INVTEXT("M9");
				W.Category = INVTEXT("SIDEARM");
				W.Price = 0;
				W.Damage = 38.f;
				W.Pellets = 1;
				W.RPM = 450.f;
				W.MagSize = 15;
				W.ReserveStart = 60;
				W.RangeCm = 6000.f;
				W.HeadshotMult = 2.0f;
				W.SpreadDeg = 1.1f;
				W.RecoilPitchDeg = 1.2f;
				W.ReloadTime = 1.5f;
				W.bFullAuto = false;
				W.bStartsOwned = true;
				W.Description = INVTEXT("Standard-issue sidearm. Reliable, accurate, always on your hip.");
				W.AssetPath = TEXT("/Game/Deadfall/Weapons/SM_FPS_M9");
				W.AssetHint = TEXT("SM_FPS_M9");
			}

			{
				FDeadfallWeaponConfig& W = Out.AddDefaulted_GetRef();
				W.Id = EDeadfallWeaponId::MP7;
				W.Slot = 2;
				W.Name = INVTEXT("MP7");
				W.Category = INVTEXT("SMG");
				W.Price = 850;
				W.Damage = 24.f;
				W.Pellets = 1;
				W.RPM = 920.f;
				W.MagSize = 40;
				W.ReserveStart = 160;
				W.RangeCm = 5000.f;
				W.HeadshotMult = 1.8f;
				W.SpreadDeg = 1.9f;
				W.RecoilPitchDeg = 0.55f;
				W.ReloadTime = 1.9f;
				W.bFullAuto = true;
				W.bStartsOwned = false;
				W.Description = INVTEXT("Compact SMG with a blistering fire rate. Shreds anything up close.");
				W.AssetPath = TEXT("/Game/Deadfall/Weapons/SM_FPS_MP7");
				W.AssetHint = TEXT("SM_FPS_MP7");
			}

			{
				FDeadfallWeaponConfig& W = Out.AddDefaulted_GetRef();
				W.Id = EDeadfallWeaponId::MK18;
				W.Slot = 3;
				W.Name = INVTEXT("MK18");
				W.Category = INVTEXT("CARBINE");
				W.Price = 0;
				W.Damage = 32.f;
				W.Pellets = 1;
				W.RPM = 760.f;
				W.MagSize = 30;
				W.ReserveStart = 120;
				W.RangeCm = 9000.f;
				W.HeadshotMult = 2.0f;
				W.SpreadDeg = 1.2f;
				W.RecoilPitchDeg = 0.75f;
				W.ReloadTime = 2.1f;
				W.bFullAuto = true;
				W.bStartsOwned = true;
				W.Description = INVTEXT("Short-barrel carbine. The all-round workhorse of Sector 07.");
				W.AssetPath = TEXT("/Game/Deadfall/Weapons/SM_FPS_MK18");
				W.AssetHint = TEXT("SM_FPS_MK18");
			}

			{
				// 24.75 x 8 pellets = 198 damage per shell.
				FDeadfallWeaponConfig& W = Out.AddDefaulted_GetRef();
				W.Id = EDeadfallWeaponId::M870;
				W.Slot = 4;
				W.Name = INVTEXT("M870");
				W.Category = INVTEXT("SHOTGUN");
				W.Price = 1100;
				W.Damage = 24.75f;
				W.Pellets = 8;
				W.RPM = 72.f;
				W.MagSize = 8;
				W.ReserveStart = 32;
				W.RangeCm = 2800.f;
				W.HeadshotMult = 1.5f;
				W.SpreadDeg = 5.5f;
				W.RecoilPitchDeg = 4.5f;
				W.ReloadTime = 3.2f;
				W.bFullAuto = false;
				W.bStartsOwned = false;
				W.Description = INVTEXT("Pump-action shotgun. Eight pellets of close-range crowd control.");
				W.AssetPath = TEXT("/Game/Deadfall/Weapons/SM_FPS_M870");
				W.AssetHint = TEXT("SM_FPS_M870");
			}

			{
				FDeadfallWeaponConfig& W = Out.AddDefaulted_GetRef();
				W.Id = EDeadfallWeaponId::M249;
				W.Slot = 5;
				W.Name = INVTEXT("M249");
				W.Category = INVTEXT("LMG");
				W.Price = 2400;
				W.Damage = 34.f;
				W.Pellets = 1;
				W.RPM = 820.f;
				W.MagSize = 100;
				W.ReserveStart = 200;
				W.RangeCm = 10000.f;
				W.HeadshotMult = 1.8f;
				W.SpreadDeg = 1.8f;
				W.RecoilPitchDeg = 0.85f;
				W.ReloadTime = 4.8f;
				W.bFullAuto = true;
				W.bStartsOwned = false;
				W.Description = INVTEXT("Belt-fed light machine gun. A hundred rounds of sustained suppression.");
				W.AssetPath = TEXT("/Game/Deadfall/Weapons/SM_FPS_M249");
				W.AssetHint = TEXT("SM_FPS_M249");
			}

			{
				FDeadfallWeaponConfig& W = Out.AddDefaulted_GetRef();
				W.Id = EDeadfallWeaponId::M110;
				W.Slot = 6;
				W.Name = INVTEXT("M110");
				W.Category = INVTEXT("MARKSMAN");
				W.Price = 2100;
				W.Damage = 155.f;
				W.Pellets = 1;
				W.RPM = 190.f;
				W.MagSize = 20;
				W.ReserveStart = 40;
				W.RangeCm = 20000.f;
				W.HeadshotMult = 3.0f;
				W.SpreadDeg = 0.15f;
				W.RecoilPitchDeg = 3.2f;
				W.ReloadTime = 2.6f;
				W.bFullAuto = false;
				W.bStartsOwned = false;
				W.Description = INVTEXT("Semi-automatic marksman rifle. Drops heavy targets at any range.");
				W.AssetPath = TEXT("/Game/Deadfall/Weapons/SM_FPS_M110");
				W.AssetHint = TEXT("SM_FPS_M110");
			}

			checkf(Out.Num() == static_cast<int32>(EDeadfallWeaponId::Count), TEXT("Weapon table must have one entry per EDeadfallWeaponId, in enum order."));
			return Out;
		}();

		return Weapons;
	}

	inline const FDeadfallWeaponConfig& GetWeaponConfig(EDeadfallWeaponId Id)
	{
		const TArray<FDeadfallWeaponConfig>& Weapons = GetWeaponConfigs();
		const int32 Index = static_cast<int32>(Id);
		return Weapons.IsValidIndex(Index) ? Weapons[Index] : Weapons[0];
	}

	// --- Defenses -----------------------------------------------------------------------------

	/** All defenses, indexed by EDeadfallDefenseType. */
	inline const TArray<FDeadfallDefenseConfig>& GetDefenseConfigs()
	{
		static const TArray<FDeadfallDefenseConfig> Defenses = []()
		{
			TArray<FDeadfallDefenseConfig> Out;
			Out.Reserve(static_cast<int32>(EDeadfallDefenseType::Count));

			{
				FDeadfallDefenseConfig& D = Out.AddDefaulted_GetRef();
				D.Type = EDeadfallDefenseType::Sentry;
				D.Name = INVTEXT("SENTRY TURRET");
				D.ShortName = INVTEXT("SENTRY");
				D.Price = 550;
				D.UpgradeCostLv2 = 450;
				D.UpgradeCostLv3 = 700;
				D.MaxHp = 320.f;
				D.Damage = 24.f;
				D.FireRate = 6.5f;
				D.RangeCm = 2200.f;
				D.AccentColor = FLinearColor(0.05f, 0.85f, 0.45f);
				D.Description = INVTEXT("Auto-tracking machine gun turret. Long range, steady damage.");
				D.BaseAssetPath = TEXT("/Game/Deadfall/Defenses/SM_Sentry_Base");
				D.HeadAssetPath = TEXT("/Game/Deadfall/Defenses/SM_Sentry_Head");
				D.BaseHint = TEXT("SM_Sentry_Base");
				D.HeadHint = TEXT("SM_Sentry_Head");
			}

			{
				FDeadfallDefenseConfig& D = Out.AddDefaulted_GetRef();
				D.Type = EDeadfallDefenseType::Barricade;
				D.Name = INVTEXT("SHOCK BARRICADE");
				D.ShortName = INVTEXT("BARRICADE");
				D.Price = 300;
				D.UpgradeCostLv2 = 250;
				D.UpgradeCostLv3 = 400;
				D.MaxHp = 650.f;
				D.Damage = 22.f;
				D.FireRate = 1.5f;
				D.RangeCm = 340.f;
				D.AccentColor = FLinearColor(0.0f, 0.75f, 1.0f);
				D.Description = INVTEXT("Heavy barrier that blocks the horde and punishes anything clawing at it.");
				D.BaseAssetPath = TEXT("/Game/Deadfall/Defenses/SM_Barricade_Full");
				D.BaseHint = TEXT("SM_Barricade_Full");
			}

			{
				FDeadfallDefenseConfig& D = Out.AddDefaulted_GetRef();
				D.Type = EDeadfallDefenseType::Flamer;
				D.Name = INVTEXT("FLAME TURRET");
				D.ShortName = INVTEXT("FLAMER");
				D.Price = 850;
				D.UpgradeCostLv2 = 600;
				D.UpgradeCostLv3 = 900;
				D.MaxHp = 360.f;
				D.Damage = 34.f;
				D.FireRate = 4.0f;
				D.RangeCm = 1150.f;
				D.BurnDps = 18.f;
				D.BurnDuration = 3.5f;
				D.AccentColor = FLinearColor(1.0f, 0.42f, 0.05f);
				D.Description = INVTEXT("Short-range flamethrower. Sets targets ablaze for damage over time.");
				D.BaseAssetPath = TEXT("/Game/Deadfall/Defenses/SM_Flamer_Base");
				D.HeadAssetPath = TEXT("/Game/Deadfall/Defenses/SM_Flamer_Head");
				D.BaseHint = TEXT("SM_Flamer_Base");
				D.HeadHint = TEXT("SM_Flamer_Head");
			}

			{
				FDeadfallDefenseConfig& D = Out.AddDefaulted_GetRef();
				D.Type = EDeadfallDefenseType::Tesla;
				D.Name = INVTEXT("TESLA COIL");
				D.ShortName = INVTEXT("TESLA");
				D.Price = 900;
				D.UpgradeCostLv2 = 650;
				D.UpgradeCostLv3 = 950;
				D.MaxHp = 340.f;
				D.Damage = 52.f;
				D.FireRate = 1.15f;
				D.RangeCm = 1750.f;
				D.TeslaChains = 3;
				D.SlowDuration = 2.2f;
				D.AccentColor = FLinearColor(0.35f, 0.95f, 1.0f);
				D.Description = INVTEXT("Arc emitter. Lightning chains between targets and slows them.");
				D.BaseAssetPath = TEXT("/Game/Deadfall/Defenses/SM_Tesla_Full");
				D.BaseHint = TEXT("SM_Tesla_Full");
			}

			checkf(Out.Num() == static_cast<int32>(EDeadfallDefenseType::Count), TEXT("Defense table must have one entry per EDeadfallDefenseType, in enum order."));
			return Out;
		}();

		return Defenses;
	}

	inline const FDeadfallDefenseConfig& GetDefenseConfig(EDeadfallDefenseType Type)
	{
		const TArray<FDeadfallDefenseConfig>& Defenses = GetDefenseConfigs();
		const int32 Index = static_cast<int32>(Type);
		return Defenses.IsValidIndex(Index) ? Defenses[Index] : Defenses[0];
	}

	// --- Build pads ---------------------------------------------------------------------------

	/** The 8 defense pads, indexed by PadIndex. */
	inline const TArray<FDeadfallPadSpec>& GetPadSpecs()
	{
		static const TArray<FDeadfallPadSpec> Pads =
		{
			FDeadfallPadSpec(0, INVTEXT("CORE WEST"),       FVector(-1200.f, -550.f, 0.f), -14.f),
			FDeadfallPadSpec(1, INVTEXT("CORE EAST"),       FVector(-1200.f,  550.f, 0.f),  14.f),
			FDeadfallPadSpec(2, INVTEXT("BOULEVARD CHOKE"), FVector( -600.f,    0.f, 0.f),   0.f),
			FDeadfallPadSpec(3, INVTEXT("WEST FLANK"),      FVector( -150.f, -850.f, 0.f), -20.f),
			FDeadfallPadSpec(4, INVTEXT("ARMORY COURT"),    FVector( -150.f,  900.f, 0.f),  20.f),
			FDeadfallPadSpec(5, INVTEXT("GANTRY WEST"),     FVector(  350.f, -440.f, 0.f),  -6.f),
			FDeadfallPadSpec(6, INVTEXT("GANTRY EAST"),     FVector(  350.f,  440.f, 0.f),   6.f),
			FDeadfallPadSpec(7, INVTEXT("VIADUCT FORWARD"), FVector( 1600.f,    0.f, 0.f),   0.f)
		};

		return Pads;
	}
}

// ---------------------------------------------------------------------------------------------
// Imported-art orientation
// ---------------------------------------------------------------------------------------------

/** Extends the DeadfallAssets namespace declared in Deadfall.h (the loaders themselves live there). */
namespace DeadfallAssets
{
	/**
	 * Yaw, in degrees, that turns the forward axis of the imported art onto UE5 +X.
	 *
	 * Every FPS weapon (SM_FPS_*), every zombie (SK_Zombie_*) and both turret heads (SM_Sentry_Head,
	 * SM_Flamer_Head) leave Blender facing the same way: +Y forward, -X left, +Z up (glTF -Z forward).
	 * Rather than guessing which UE5 axis the importer maps that onto, this measures it once on
	 * SM_FPS_MK18: its muzzle reaches about 58.6 cm from the origin, the stock about 40.8 cm and the
	 * sides at most 31.1 cm, so the horizontal half-axis with the largest extent is the muzzle.
	 *
	 *   +X largest ->    0      -X largest ->  180
	 *   +Y largest ->  -90      -Y largest ->   90
	 *
	 * The result is cached after the first successful measurement. While SM_FPS_MK18 is not
	 * available this returns 0 and tries again on the next call.
	 *
	 * Loads an asset: game thread only, and never from a constructor (CDO time).
	 */
	inline float GetNormalizedAssetForwardYawOffset()
	{
		static bool bResolved = false;
		static bool bMissingLogged = false;
		static float CachedYawOffset = 0.f;

		if (bResolved)
		{
			return CachedYawOffset;
		}

		// Checking the package first keeps missing content silent instead of spamming load errors.
		const FString ReferencePackage(TEXT("/Game/Deadfall/Weapons/SM_FPS_MK18"));
		const UStaticMesh* ReferenceAsset = FPackageName::DoesPackageExist(ReferencePackage)
			? LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Deadfall/Weapons/SM_FPS_MK18.SM_FPS_MK18"))
			: nullptr;
		const FBox ReferenceBox = ReferenceAsset ? ReferenceAsset->GetBoundingBox() : FBox(ForceInit);

		// Outward reach from the mesh origin along each horizontal half-axis, in cm.
		const float Extents[4] =
		{
			static_cast<float>(ReferenceBox.Max.X),
			static_cast<float>(-ReferenceBox.Min.X),
			static_cast<float>(ReferenceBox.Max.Y),
			static_cast<float>(-ReferenceBox.Min.Y)
		};
		static const float YawOffsets[4] = { 0.f, 180.f, -90.f, 90.f };
		static const TCHAR* const AxisNames[4] = { TEXT("+X"), TEXT("-X"), TEXT("+Y"), TEXT("-Y") };

		int32 BestIndex = 0;
		for (int32 Index = 1; Index < 4; ++Index)
		{
			if (Extents[Index] > Extents[BestIndex])
			{
				BestIndex = Index;
			}
		}

		if (!ReferenceBox.IsValid || Extents[BestIndex] <= KINDA_SMALL_NUMBER)
		{
			// Not imported yet (or no usable bounds): no correction for now, and nothing is cached.
			if (!bMissingLogged)
			{
				bMissingLogged = true;
				UE_LOG(LogTemp, Warning, TEXT("DeadfallAssets: SM_FPS_MK18 is %s, asset forward yaw offset stays 0 until it can be measured."),
					ReferenceAsset ? TEXT("loaded but has no usable bounds") : TEXT("not available"));
			}
			return 0.f;
		}

		float RunnerUp = Extents[BestIndex == 0 ? 1 : 0];
		for (int32 Index = 0; Index < 4; ++Index)
		{
			if (Index != BestIndex)
			{
				RunnerUp = FMath::Max(RunnerUp, Extents[Index]);
			}
		}

		CachedYawOffset = YawOffsets[BestIndex];
		bResolved = true;

		UE_LOG(LogTemp, Log, TEXT("DeadfallAssets: SM_FPS_MK18 bounds Min=(%s) Max=(%s); reach +X=%.1f -X=%.1f +Y=%.1f -Y=%.1f cm -> imported forward is %s, asset forward yaw offset = %.1f deg."),
			*ReferenceBox.Min.ToString(), *ReferenceBox.Max.ToString(),
			Extents[0], Extents[1], Extents[2], Extents[3], AxisNames[BestIndex], CachedYawOffset);

		if (RunnerUp > Extents[BestIndex] * 0.9f)
		{
			UE_LOG(LogTemp, Warning, TEXT("DeadfallAssets: SM_FPS_MK18 forward axis is ambiguous (best reach %.1f cm, runner-up %.1f cm). Check the export pivot and orientation."),
				Extents[BestIndex], RunnerUp);
		}

		const float VerticalReach = static_cast<float>(FMath::Max(ReferenceBox.Max.Z, -ReferenceBox.Min.Z));
		if (VerticalReach > Extents[BestIndex])
		{
			UE_LOG(LogTemp, Warning, TEXT("DeadfallAssets: SM_FPS_MK18 reaches further vertically (%.1f cm) than horizontally (%.1f cm). The import does not look Z-up, a yaw offset alone will not fix it."),
				VerticalReach, Extents[BestIndex]);
		}

		return CachedYawOffset;
	}
}
