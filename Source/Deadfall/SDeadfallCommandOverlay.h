// DEADFALL - Quarantine Sector 07
// SDeadfallCommandOverlay - the full-screen tactical command menu (pure Slate, no UObject).
//
//   Tab 0  WEAPONS & GEAR    3x2 grid of the six weapons + four armory supplies
//   Tab 1  DEFENSES & CORE   core control strip + four blueprint cards + 4x2 grid of the eight pads
//
// How it stays flicker-free:
//   * The whole widget tree is built exactly once, in Construct. Both tabs live in a widget
//     switcher, so changing tab never recreates a widget either.
//   * Every dynamic text / colour / enabled flag is bound (lambda attributes) to the display cache
//     below (HeaderView, WeaponViews, PadViews, ...). Buttons are never destroyed while hovered.
//   * Tick polls the game on a throttle into the raw Last* snapshot. Only when one of those values
//     really changed is the display cache re-derived. Nothing is formatted per frame.
//
// The overlay only reads state and forwards clicks to ADeadfallGameMode, which owns every rule.

#pragma once

#include "CoreMinimal.h"
#include "Brushes/SlateColorBrush.h"
#include "Fonts/SlateFontInfo.h"
#include "Input/Reply.h"
#include "Layout/Margin.h"
#include "Misc/Attribute.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "DeadfallTypes.h"

class ADeadfallBuildPad;
class ADeadfallCharacter;
class ADeadfallDefense;
class ADeadfallGameMode;
class ADeadfallPowerCore;
class SWidget;
struct FGeometry;
struct FKeyEvent;
struct FPointerEvent;

// ---------------------------------------------------------------------------------------------
// Palette / flat style factories
// ---------------------------------------------------------------------------------------------

/**
 * Tactical palette of the command overlay.
 *
 * Functions rather than globals, so nothing here depends on static initialisation order.
 * Every colour is authored as an sRGB hex value and converted to the linear space Slate expects.
 */
namespace DeadfallOverlayStyle
{
	inline FLinearColor FromSRGB(uint8 R, uint8 G, uint8 B, float Alpha = 1.f)
	{
		FLinearColor Out = FLinearColor::FromSRGBColor(FColor(R, G, B));
		Out.A = Alpha;
		return Out;
	}

	/** #D6A13C - credits, prices, selection. */
	inline FLinearColor Amber(float Alpha = 1.f) { return FromSRGB(0xD6, 0xA1, 0x3C, Alpha); }

	/** #38D8FF - power core, information, active tab. */
	inline FLinearColor Cyan(float Alpha = 1.f) { return FromSRGB(0x38, 0xD8, 0xFF, Alpha); }

	/** #4CFF88 - owned, affordable, healthy. */
	inline FLinearColor Emerald(float Alpha = 1.f) { return FromSRGB(0x4C, 0xFF, 0x88, Alpha); }

	/** #D9433C - unaffordable, damaged, sell, errors. */
	inline FLinearColor Crimson(float Alpha = 1.f) { return FromSRGB(0xD9, 0x43, 0x3C, Alpha); }

	/** #070A0D - backdrop and panel base. */
	inline FLinearColor Ink(float Alpha = 1.f) { return FromSRGB(0x07, 0x0A, 0x0D, Alpha); }

	/** #141B22 - cards and strips. */
	inline FLinearColor Steel(float Alpha = 1.f) { return FromSRGB(0x14, 0x1B, 0x22, Alpha); }

	/** #2A3642 - dividers, idle accents, hovered cards. */
	inline FLinearColor Line(float Alpha = 1.f) { return FromSRGB(0x2A, 0x36, 0x42, Alpha); }

	/** #E6EDF2 - primary text. */
	inline FLinearColor TextPrimary(float Alpha = 1.f) { return FromSRGB(0xE6, 0xED, 0xF2, Alpha); }

	/** #8A97A3 - secondary text and key hints. */
	inline FLinearColor TextMuted(float Alpha = 1.f) { return FromSRGB(0x8A, 0x97, 0xA3, Alpha); }

	/** Flat, borderless button style. The style owns its four brushes by value. */
	inline FButtonStyle MakeFlatButtonStyle(const FLinearColor& Normal, const FLinearColor& Hovered, const FLinearColor& Pressed, const FLinearColor& Disabled)
	{
		FButtonStyle Style;
		Style.SetNormal(FSlateColorBrush(Normal));
		Style.SetHovered(FSlateColorBrush(Hovered));
		Style.SetPressed(FSlateColorBrush(Pressed));
		Style.SetDisabled(FSlateColorBrush(Disabled));
		Style.SetNormalPadding(FMargin(0.f));
		Style.SetPressedPadding(FMargin(0.f));
		return Style;
	}

	/** Translucent accent button: a faint tint at rest, brighter on hover / press. */
	inline FButtonStyle MakeAccentButtonStyle(const FLinearColor& Accent)
	{
		return MakeFlatButtonStyle(
			Accent.CopyWithNewOpacity(0.16f),
			Accent.CopyWithNewOpacity(0.34f),
			Accent.CopyWithNewOpacity(0.52f),
			Line(0.30f));
	}

	/** Flat bar style. The fill is white, so SProgressBar::FillColorAndOpacity sets its colour. */
	inline FProgressBarStyle MakeFlatBarStyle(const FLinearColor& Track)
	{
		FProgressBarStyle Style;
		Style.SetBackgroundImage(FSlateColorBrush(Track));
		Style.SetFillImage(FSlateColorBrush(FLinearColor::White));
		Style.SetMarqueeImage(FSlateColorBrush(FLinearColor::White));
		return Style;
	}
}

// ---------------------------------------------------------------------------------------------
// SDeadfallCommandOverlay
// ---------------------------------------------------------------------------------------------

class DEADFALL_API SDeadfallCommandOverlay : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDeadfallCommandOverlay) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ADeadfallGameMode>, GameMode)
	SLATE_END_ARGS()

	/** Builds the whole widget tree once and primes the state snapshot. */
	void Construct(const FArguments& InArgs);

	/**
	 * Re-reads the game state right now and re-derives the display cache, bypassing the Tick
	 * throttle. Call it when the menu opens and after any command, so feedback is instant.
	 * Never recreates widgets.
	 */
	void RefreshView();

	virtual bool SupportsKeyboardFocus() const override { return true; }

	/** Tab and Escape close the menu through ADeadfallGameMode::ToggleCommandMenu(-1). */
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	/** Throttled poll of the game state. Re-derives the display cache only when something changed. */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	// --- Layout constants -----------------------------------------------------------------------

	static constexpr int32 TabWeapons = 0;
	static constexpr int32 TabDefenses = 1;

	static constexpr int32 NumWeapons = static_cast<int32>(EDeadfallWeaponId::Count);
	static constexpr int32 WeaponGridColumns = 3;
	static constexpr int32 WeaponGridRows = 2;

	static constexpr int32 NumBlueprints = static_cast<int32>(EDeadfallDefenseType::Count);

	static constexpr int32 PadGridColumns = 4;
	static constexpr int32 PadGridRows = 2;
	static constexpr int32 NumPadCards = PadGridColumns * PadGridRows;

	/** Seconds between two state polls in Tick (10 Hz). */
	static constexpr double RefreshIntervalSeconds = 0.1;

	static_assert(NumWeapons == WeaponGridColumns * WeaponGridRows, "The weapon grid is laid out as 3x2: update it when EDeadfallWeaponId changes.");
	static_assert(NumBlueprints == 4, "The blueprint row is laid out for four defense types.");

	// --- Private types --------------------------------------------------------------------------

	/** The four armory supplies, in card order. */
	enum class ESupply : uint8
	{
		Ammo = 0,
		Armor,
		Medkit,
		Frags,
		Count
	};

	static constexpr int32 NumSupplies = static_cast<int32>(ESupply::Count);

	/** Semantic colour of a card. Resolved to the owned brushes / styles below. */
	enum class EAccent : uint8
	{
		Neutral = 0,
		Amber,
		Cyan,
		Emerald,
		Crimson
	};

	/** Raw, cheap-to-compare state of one build pad. */
	struct FPadState
	{
		bool bExists = false;
		bool bOccupied = false;
		bool bNeedsRepair = false;
		EDeadfallDefenseType Type = EDeadfallDefenseType::Sentry;
		int32 Level = 0;
		/** HP ratio in 1/1000ths, so bar updates are not triggered by float noise. */
		int32 HpPermille = 0;
		int32 UpgradeCost = 0;
		int32 SellRefund = 0;
		FString Label;

		bool operator==(const FPadState& Other) const
		{
			return bExists == Other.bExists
				&& bOccupied == Other.bOccupied
				&& bNeedsRepair == Other.bNeedsRepair
				&& Type == Other.Type
				&& Level == Other.Level
				&& HpPermille == Other.HpPermille
				&& UpgradeCost == Other.UpgradeCost
				&& SellRefund == Other.SellRefund
				&& Label == Other.Label;
		}

		bool operator!=(const FPadState& Other) const { return !(*this == Other); }
	};

	/** Display-ready state of the header and the footer. */
	struct FHeaderView
	{
		FText Credits;
		FText Wave;
		/** Phase line, e.g. "PREP 0:12", "WAVE ACTIVE - 14 HOSTILES". */
		FText Phase;
		EAccent PhaseAccent = EAccent::Neutral;

		/** Last command feedback from the game mode. */
		FText Message;
		EAccent MessageAccent = EAccent::Neutral;
		bool bMessageVisible = false;

		FText SkipPrepLabel;
		bool bSkipPrepEnabled = false;
	};

	/** Display-ready state of one weapon, supply or blueprint card. */
	struct FCardView
	{
		/** Right-hand status, e.g. "EQUIPPED", "850 CR", "NEED 120 CR". */
		FText Status;
		/** Verb on the card button, e.g. "BUY", "EQUIP", "SELECT". */
		FText Action;
		/** Optional live detail line, e.g. "ARMOR 40 / 100". */
		FText Detail;
		EAccent Accent = EAccent::Neutral;
		bool bEnabled = false;
		/** Equipped weapon / selected blueprint. */
		bool bHighlighted = false;
	};

	/** Display-ready state of the core control strip. */
	struct FCoreView
	{
		FText Hp;
		FText Level;
		FText Status;
		FText RepairLabel;
		FText UpgradeLabel;
		EAccent Accent = EAccent::Cyan;
		float HpFraction = 0.f;
		bool bRepairEnabled = false;
		bool bUpgradeEnabled = false;
	};

	/** Display-ready state of one pad card. */
	struct FPadView
	{
		FText Title;
		/** "EMPTY", "SENTRY LV.2", "OFFLINE". */
		FText State;
		/** Deploy when empty, upgrade when occupied. */
		FText PrimaryLabel;
		FText RepairLabel;
		FText SellLabel;
		EAccent Accent = EAccent::Neutral;
		float HpFraction = 0.f;
		bool bOccupied = false;
		bool bPrimaryEnabled = false;
		bool bRepairEnabled = false;
		bool bSellEnabled = false;
	};

	// --- Layout builders (each one is called once, from Construct) ------------------------------

	/** Title, wave / phase readout, credits and the close button. */
	TSharedRef<SWidget> BuildHeader();

	TSharedRef<SWidget> BuildTabBar();
	TSharedRef<SWidget> BuildTabButton(int32 TabIndex, const FText& Label);

	/** Tab 0 - WEAPONS & GEAR. */
	TSharedRef<SWidget> BuildWeaponsTab();
	TSharedRef<SWidget> BuildWeaponGrid();
	TSharedRef<SWidget> BuildWeaponCard(const FDeadfallWeaponConfig& Config);
	TSharedRef<SWidget> BuildSupplyRow();
	TSharedRef<SWidget> BuildSupplyCard(ESupply Supply);

	/** Tab 1 - DEFENSES & CORE. */
	TSharedRef<SWidget> BuildDefensesTab();
	TSharedRef<SWidget> BuildCoreControlStrip();
	TSharedRef<SWidget> BuildBlueprintRow();
	TSharedRef<SWidget> BuildBlueprintCard(const FDeadfallDefenseConfig& Config);
	TSharedRef<SWidget> BuildPadGrid();
	TSharedRef<SWidget> BuildPadCard(int32 PadIndex);

	/** Command feedback line and the key hints. */
	TSharedRef<SWidget> BuildFooter();

	// --- Small widget factories -----------------------------------------------------------------

	TSharedRef<SWidget> MakeLabel(const TAttribute<FText>& Text, int32 FontSize, const TAttribute<FSlateColor>& Color, bool bBold = false) const;
	TSharedRef<SWidget> MakeSectionTitle(const FText& Title, EAccent Accent) const;

	/** "LABEL  value" pair used for the static weapon / defense stats. */
	TSharedRef<SWidget> MakeStatLine(const FText& Label, const FText& Value) const;

	static FSlateFontInfo MakeFont(int32 Size, bool bBold = false);

	// --- Style lookup ---------------------------------------------------------------------------

	static FLinearColor GetAccentColor(EAccent Accent);

	/** Solid accent brush (strips, markers). Always returns one of the owned members. */
	const FSlateBrush* GetAccentBrush(EAccent Accent) const;

	/** Faint accent fill (highlighted cards). Always returns one of the owned members. */
	const FSlateBrush* GetAccentTintBrush(EAccent Accent) const;

	const FButtonStyle* GetAccentButtonStyle(EAccent Accent) const;

	// --- Supply metadata ------------------------------------------------------------------------

	/** The id ADeadfallGameMode::BuySupply expects: "ammo", "armor", "medkit" or "frags". */
	static const TCHAR* GetSupplyKey(ESupply Supply);
	static int32 GetSupplyCost(ESupply Supply);
	static FText GetSupplyName(ESupply Supply);
	static FText GetSupplyDescription(ESupply Supply);

	// --- State ----------------------------------------------------------------------------------

	/** Reads the game into the Last* snapshot. Returns true if any value changed. */
	bool CaptureState();

	/** Re-derives every display cache entry from the Last* snapshot. */
	void RebuildViewCache();
	void RebuildHeaderView();
	void RebuildWeaponViews();
	void RebuildSupplyViews();
	void RebuildCoreView();
	void RebuildBlueprintViews();
	void RebuildPadViews();

	/** Assigns NewValue to Cached and reports whether it actually changed. */
	template <typename ValueType>
	static bool UpdateCached(ValueType& Cached, const ValueType& NewValue)
	{
		if (Cached == NewValue)
		{
			return false;
		}

		Cached = NewValue;
		return true;
	}

	// --- Game access (all null-safe; defined in the .cpp, where the gameplay types are complete) --

	ADeadfallGameMode* GetGameMode() const;
	ADeadfallCharacter* GetOperator() const;
	ADeadfallPowerCore* GetCore() const;
	ADeadfallBuildPad* GetPad(int32 PadIndex) const;
	ADeadfallDefense* GetPadDefense(int32 PadIndex) const;

	void CloseMenu();

	// --- Input handlers -------------------------------------------------------------------------
	// Every handler forwards to the game mode and then calls RefreshView().

	FReply OnCloseClicked();
	FReply OnTabClicked(int32 TabIndex);

	/** Buys the weapon, or equips it when it is already owned. */
	FReply OnWeaponClicked(EDeadfallWeaponId WeaponId);
	FReply OnSupplyClicked(ESupply Supply);

	FReply OnCoreRepairClicked();
	FReply OnCoreUpgradeClicked();
	FReply OnSkipPrepClicked();

	FReply OnBlueprintClicked(EDeadfallDefenseType Type);

	/** Deploys the selected blueprint on an empty pad, upgrades the defense on an occupied one. */
	FReply OnPadPrimaryClicked(int32 PadIndex);
	FReply OnPadRepairClicked(int32 PadIndex);
	FReply OnPadSellClicked(int32 PadIndex);

	/** Swallows clicks on the backdrop, so keyboard focus (Tab / Escape) never falls to the viewport. */
	FReply HandleBackdropMouseDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);

	// --- Owned brushes --------------------------------------------------------------------------
	// Widgets take raw FSlateBrush / style pointers. Every pointer handed out by this overlay
	// targets one of the members below, which live exactly as long as the widget tree does.

	/** Full-screen dim behind the panel. */
	FSlateColorBrush BackdropBrush = FSlateColorBrush(DeadfallOverlayStyle::Ink(0.72f));

	/** Main panel body. */
	FSlateColorBrush PanelBrush = FSlateColorBrush(DeadfallOverlayStyle::Ink(0.92f));

	/** Header and footer strips. */
	FSlateColorBrush HeaderBrush = FSlateColorBrush(DeadfallOverlayStyle::Steel(0.96f));

	/** Card and control strip body. */
	FSlateColorBrush CardBrush = FSlateColorBrush(DeadfallOverlayStyle::Steel(0.86f));

	/** Recessed areas inside a card (stat blocks, bar tracks). */
	FSlateColorBrush InsetBrush = FSlateColorBrush(DeadfallOverlayStyle::Ink(0.60f));

	/** Dividers and idle accent strips. */
	FSlateColorBrush LineBrush = FSlateColorBrush(DeadfallOverlayStyle::Line(0.90f));

	/** Plain white, for anything tinted through a bound colour. */
	FSlateColorBrush WhiteBrush = FSlateColorBrush(FLinearColor::White);

	FSlateColorBrush AmberBrush = FSlateColorBrush(DeadfallOverlayStyle::Amber());
	FSlateColorBrush CyanBrush = FSlateColorBrush(DeadfallOverlayStyle::Cyan());
	FSlateColorBrush EmeraldBrush = FSlateColorBrush(DeadfallOverlayStyle::Emerald());
	FSlateColorBrush CrimsonBrush = FSlateColorBrush(DeadfallOverlayStyle::Crimson());

	FSlateColorBrush AmberTintBrush = FSlateColorBrush(DeadfallOverlayStyle::Amber(0.14f));
	FSlateColorBrush CyanTintBrush = FSlateColorBrush(DeadfallOverlayStyle::Cyan(0.14f));
	FSlateColorBrush EmeraldTintBrush = FSlateColorBrush(DeadfallOverlayStyle::Emerald(0.14f));
	FSlateColorBrush CrimsonTintBrush = FSlateColorBrush(DeadfallOverlayStyle::Crimson(0.14f));

	// --- Owned widget styles (each one holds its brushes by value) ------------------------------

	/** Whole-card buttons (weapons, supplies, blueprints). */
	FButtonStyle CardButtonStyle = DeadfallOverlayStyle::MakeFlatButtonStyle(
		DeadfallOverlayStyle::Steel(0.86f),
		DeadfallOverlayStyle::Line(0.95f),
		DeadfallOverlayStyle::Ink(0.95f),
		DeadfallOverlayStyle::Steel(0.45f));

	/** Tab buttons and the close button: invisible until hovered. */
	FButtonStyle TabButtonStyle = DeadfallOverlayStyle::MakeFlatButtonStyle(
		DeadfallOverlayStyle::Ink(0.f),
		DeadfallOverlayStyle::Line(0.55f),
		DeadfallOverlayStyle::Line(0.85f),
		DeadfallOverlayStyle::Ink(0.f));

	FButtonStyle AmberButtonStyle = DeadfallOverlayStyle::MakeAccentButtonStyle(DeadfallOverlayStyle::Amber());
	FButtonStyle CyanButtonStyle = DeadfallOverlayStyle::MakeAccentButtonStyle(DeadfallOverlayStyle::Cyan());
	FButtonStyle EmeraldButtonStyle = DeadfallOverlayStyle::MakeAccentButtonStyle(DeadfallOverlayStyle::Emerald());
	FButtonStyle CrimsonButtonStyle = DeadfallOverlayStyle::MakeAccentButtonStyle(DeadfallOverlayStyle::Crimson());

	/** Core and pad HP bars. */
	FProgressBarStyle HpBarStyle = DeadfallOverlayStyle::MakeFlatBarStyle(DeadfallOverlayStyle::Ink(0.60f));

	// --- Game reference -------------------------------------------------------------------------

	TWeakObjectPtr<ADeadfallGameMode> GameMode;

	// --- Raw state snapshot (what the game looked like at the last poll) ------------------------

	/** False until the first capture, so the first poll always counts as a change. */
	bool bSnapshotValid = false;

	/** Slate time of the next poll. */
	double NextRefreshTime = 0.0;

	bool bLastGameModeValid = false;
	bool bLastOperatorValid = false;
	bool bLastCoreValid = false;

	int32 LastCredits = 0;
	int32 LastTab = TabWeapons;
	int32 LastWave = 0;
	EDeadfallGamePhase LastPhase = EDeadfallGamePhase::Prep;

	/** Prep timer, rounded up to whole seconds. */
	int32 LastPrepSeconds = 0;
	int32 LastRemainingZombies = 0;

	EDeadfallDefenseType LastBlueprint = EDeadfallDefenseType::Sentry;

	FString LastMessage;
	bool bLastMessageOk = true;
	bool bLastMessageVisible = false;

	/** Bit N is set when the weapon with EDeadfallWeaponId value N is owned. */
	uint32 LastOwnedWeaponMask = 0;
	EDeadfallWeaponId LastEquippedWeapon = EDeadfallWeaponId::MK18;

	/** Operator vitals, rounded to whole points. */
	int32 LastHealth = 0;
	int32 LastMaxHealth = 0;
	int32 LastArmor = 0;
	int32 LastMaxArmor = 0;
	int32 LastFragCount = 0;
	int32 LastMaxFrags = 0;

	/** Core state, HP rounded to whole points. */
	int32 LastCoreHp = 0;
	int32 LastCoreMaxHp = 0;
	int32 LastCoreLevel = 0;
	bool bLastCoreUnderAttack = false;

	int32 LastPadCount = 0;
	FPadState LastPads[NumPadCards];

	// --- Display cache (what the bound attributes read) -----------------------------------------

	FHeaderView HeaderView;
	FCardView WeaponViews[NumWeapons];
	FCardView SupplyViews[NumSupplies];
	FCoreView CoreView;
	FCardView BlueprintViews[NumBlueprints];
	FPadView PadViews[NumPadCards];
};
