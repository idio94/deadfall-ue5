// DEADFALL - Quarantine Sector 07
// ADeadfallHUD - immediate-mode Canvas HUD (status, core / boss bars, radar, kill feed, reticle,
// vitals, loadout, game over screen) and owner of the Slate command menu overlay.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "Templates/SharedPointer.h"
#include "DeadfallHUD.generated.h"

class ADeadfallCharacter;
class ADeadfallGameMode;
class SDeadfallCommandOverlay;
class SWidget;
class UFont;

/**
 * The in-game HUD.
 *
 * Everything on screen during play is drawn straight onto the Canvas in DrawHUD, every frame,
 * from state read off ADeadfallGameMode and ADeadfallCharacter. The HUD keeps no gameplay state
 * of its own.
 *
 * Layout is authored for a 1080p viewport: every panel helper receives
 * Scale = viewport height / 1080.f and multiplies its sizes and offsets by it. The four
 * primitive helpers (DrawRectFilled, DrawRectOutline, DrawTextShadowed, DrawProgressBar) take
 * final Canvas pixels and do no scaling of their own.
 *
 * The command menu (Tab) is a Slate widget, SDeadfallCommandOverlay. The HUD creates it on
 * demand, adds it to the game viewport and removes it again; the game mode only ever calls
 * SetCommandMenuVisible.
 */
UCLASS()
class DEADFALL_API ADeadfallHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/**
	 * Shows or hides the Slate command overlay. Called by ADeadfallGameMode whenever the command
	 * menu opens or closes; the game mode owns the input mode and the mouse cursor.
	 * Safe to call repeatedly with the same value.
	 */
	void SetCommandMenuVisible(bool bVisible);

private:
	/** Horizontal anchor of a DrawTextShadowed call, relative to its X. */
	enum class EHudTextAlign : uint8
	{
		Left,
		Center,
		Right
	};

	// --- Canvas primitives (Canvas pixels, no scaling applied) -----------------------------------

	void DrawRectFilled(float X, float Y, float Width, float Height, const FLinearColor& Color);

	/** Border drawn inside the given rectangle. */
	void DrawRectOutline(float X, float Y, float Width, float Height, const FLinearColor& Color, float Thickness = 1.f);

	/**
	 * Text with a one pixel drop shadow. Y is the top of the text.
	 * Font == nullptr uses the default HUD font.
	 * @return the size of the drawn text, in Canvas pixels.
	 */
	FVector2D DrawTextShadowed(const FString& Text, float X, float Y, const FLinearColor& Color, float TextScale = 1.f, EHudTextAlign Align = EHudTextAlign::Left, const UFont* Font = nullptr);

	/** Background, fill (Ratio is clamped to [0, 1], growing left to right) and a thin border. */
	void DrawProgressBar(float X, float Y, float Width, float Height, float Ratio, const FLinearColor& FillColor, const FLinearColor& BackColor, const FLinearColor& BorderColor);

	// --- HUD panels ------------------------------------------------------------------------------
	// Scale is viewport height / 1080.f. Player may be nullptr (no pawn possessed yet); every
	// helper that takes it must cope.

	/** Wave number, phase and prep countdown, infected remaining, credits, score. */
	void DrawTopLeftStatus(const ADeadfallGameMode& GM, float Scale);

	/** Power Core HP bar with shield level and under-attack flash, plus the Alpha boss bar. */
	void DrawTopCenterCoreAndBoss(const ADeadfallGameMode& GM, float Scale);

	/** Player-centred radar (infected, defenses, core) with the kill feed stacked underneath. */
	void DrawTopRightRadarAndFeed(const ADeadfallGameMode& GM, const ADeadfallCharacter* Player, float Scale);

	/** Spread crosshair, hitmarker, reload ring, damage flash, wave banner and toast. */
	void DrawCenterReticleAndAlerts(const ADeadfallGameMode& GM, const ADeadfallCharacter* Player, float Scale);

	/** Contextual prompt for whatever the crosshair is on: pad, defense, power core or armory. */
	void DrawHoverPrompt(const ADeadfallGameMode& GM, const ADeadfallCharacter* Player, float Scale);

	/** Health, armor and stamina bars. */
	void DrawBottomLeftVitals(const ADeadfallCharacter* Player, float Scale);

	/** Weapon in hand with ammo, frags, the six weapon slots and the selected blueprint. */
	void DrawBottomRightLoadout(const ADeadfallGameMode& GM, const ADeadfallCharacter* Player, float Scale);

	/** Full screen run summary. Drawn instead of the regular panels once the run is over. */
	void DrawGameOverScreen(const ADeadfallGameMode& GM, float Scale);

	// --- Slate command overlay -------------------------------------------------------------------

	/** Takes the overlay out of the game viewport and releases both widgets. Safe to call twice. */
	void RemoveCommandOverlayWidget();

	/** The command menu itself. Created the first time the menu is shown. */
	TSharedPtr<SDeadfallCommandOverlay> CommandOverlay;

	/** The widget actually added to the viewport (wraps CommandOverlay); kept so it can be removed. */
	TSharedPtr<SWidget> CommandOverlayContainer;

	bool bCommandMenuVisible = false;
};
