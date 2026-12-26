// DEADFALL - Quarantine Sector 07
// ADeadfallHUD - immediate-mode Canvas HUD and owner of the Slate command menu overlay.

#include "DeadfallHUD.h"

#include "DeadfallBuildPad.h"
#include "DeadfallCharacter.h"
#include "DeadfallDefense.h"
#include "DeadfallGameMode.h"
#include "DeadfallPowerCore.h"
#include "DeadfallTypes.h"
#include "DeadfallZombie.h"
#include "SDeadfallCommandOverlay.h"

#include "Camera/PlayerCameraManager.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Math/UnrealMathUtility.h"
#include "Widgets/SWeakWidget.h"
#include "Widgets/SWidget.h"

// ---------------------------------------------------------------------------------------------
// File-local helpers
// ---------------------------------------------------------------------------------------------

namespace DeadfallHudPrivate
{
	/** Z order of the command overlay inside the game viewport. */
	const int32 CommandOverlayZOrder = 100;

	/** World distance (cm) mapped to the rim of the radar. */
	const float RadarRangeCm = 4500.f;

	const UFont* BodyFont()
	{
		return GEngine ? GEngine->GetMediumFont() : nullptr;
	}

	/** Distance field font: stays crisp when scaled up for titles. Falls back to the body font. */
	const UFont* DisplayFont()
	{
		const UFont* Font = GEngine ? GEngine->GetSubtitleFont() : nullptr;
		return Font ? Font : BodyFont();
	}

	/** Small text uses the bitmap body font, large text the distance field font. */
	const UFont* PickFont(float PixelHeight)
	{
		return PixelHeight >= 22.f ? DisplayFont() : BodyFont();
	}

	/** Text scale that makes a line of Font exactly PixelHeight Canvas pixels tall. */
	float FontScale(const UFont* Font, float PixelHeight)
	{
		const float NativeHeight = Font ? Font->GetMaxCharHeight() : 0.f;
		return NativeHeight > 1.f ? PixelHeight / NativeHeight : 1.f;
	}

	float RealTime(const UWorld* World)
	{
		return World ? static_cast<float>(World->GetRealTimeSeconds()) : 0.f;
	}

	/** 0..1 sine pulse. */
	float Pulse(float Time, float Speed)
	{
		return 0.5f + 0.5f * FMath::Sin(Time * Speed);
	}

	void Line(UCanvas* Canvas, float X0, float Y0, float X1, float Y1, const FLinearColor& Color, float Thickness)
	{
		if (!Canvas || Color.A <= 0.f)
		{
			return;
		}

		FCanvasLineItem Item(FVector2D(X0, Y0), FVector2D(X1, Y1));
		Item.SetColor(Color);
		Item.LineThickness = FMath::Max(1.f, Thickness);
		Item.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Item);
	}

	void NGon(UCanvas* Canvas, float CenterX, float CenterY, float Radius, int32 Sides, const FLinearColor& Color)
	{
		if (!Canvas || Color.A <= 0.f || Radius <= 0.f)
		{
			return;
		}

		const float Step = Radius > 16.f ? 2.f : 1.f;
		const bool bDiamond = (Sides == 4);

		for (float Dy = -Radius; Dy < Radius; Dy += Step)
		{
			const float SampleY = Dy + Step * 0.5f;
			float HalfW = 0.f;
			if (bDiamond)
			{
				HalfW = FMath::Max(0.f, Radius - FMath::Abs(SampleY));
			}
			else
			{
				const float Inside = Radius * Radius - SampleY * SampleY;
				HalfW = Inside > 0.f ? FMath::Sqrt(Inside) : 0.f;
			}

			if (HalfW <= 0.25f)
			{
				continue;
			}

			const float StripH = FMath::Min(Step, Radius - Dy);
			FCanvasTileItem Tile(FVector2D(CenterX - HalfW, CenterY + Dy), FVector2D(HalfW * 2.f, StripH), Color);
			Tile.BlendMode = SE_BLEND_Translucent;
			Canvas->DrawItem(Tile);
		}
	}

	void Ring(UCanvas* Canvas, float CenterX, float CenterY, float Radius, int32 Segments, const FLinearColor& Color, float Thickness)
	{
		if (!Canvas || Color.A <= 0.f || Radius <= 0.f || Segments < 3)
		{
			return;
		}

		const float Step = 2.f * PI / static_cast<float>(Segments);
		float PrevX = CenterX + Radius;
		float PrevY = CenterY;
		for (int32 Index = 1; Index <= Segments; ++Index)
		{
			const float Angle = Step * static_cast<float>(Index);
			const float NextX = CenterX + Radius * FMath::Cos(Angle);
			const float NextY = CenterY + Radius * FMath::Sin(Angle);
			Line(Canvas, PrevX, PrevY, NextX, NextY, Color, Thickness);
			PrevX = NextX;
			PrevY = NextY;
		}
	}

	FLinearColor HealthColor(float Ratio)
	{
		if (Ratio > 0.5f)
		{
			return DeadfallOverlayStyle::Emerald();
		}
		return Ratio > 0.25f ? DeadfallOverlayStyle::Amber() : DeadfallOverlayStyle::Crimson();
	}
}

// Declares the local "Txt" helper used by every panel: text authored by its pixel height.
#define DEADFALL_HUD_DECLARE_TXT() \
	auto Txt = [this](const FString& InText, float InX, float InY, float InPixelHeight, const FLinearColor& InColor, EHudTextAlign InAlign = EHudTextAlign::Left) -> FVector2D \
	{ \
		const UFont* UseFont = DeadfallHudPrivate::PickFont(InPixelHeight); \
		return DrawTextShadowed(InText, InX, InY, InColor, DeadfallHudPrivate::FontScale(UseFont, InPixelHeight), InAlign, UseFont); \
	}

// ---------------------------------------------------------------------------------------------
// AHUD
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::DrawHUD()
{
	Super::DrawHUD();

	if (!Canvas || !GEngine)
	{
		return;
	}

	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const ADeadfallGameMode* GM = World->GetAuthGameMode<ADeadfallGameMode>();
	if (!GM)
	{
		return;
	}

	const ADeadfallCharacter* Player = Cast<ADeadfallCharacter>(GetOwningPawn());
	const float Scale = FMath::Clamp(Canvas->SizeY / 1080.f, 0.6f, 2.0f);

	if (GM->GetGamePhase() == EDeadfallGamePhase::GameOver)
	{
		DrawGameOverScreen(*GM, Scale);
		return;
	}

	// Full screen effects first, so every panel draws on top of the damage vignette.
	DrawCenterReticleAndAlerts(*GM, Player, Scale);
	DrawHoverPrompt(*GM, Player, Scale);

	DrawTopLeftStatus(*GM, Scale);
	DrawTopCenterCoreAndBoss(*GM, Scale);
	DrawTopRightRadarAndFeed(*GM, Player, Scale);
	DrawBottomLeftVitals(Player, Scale);
	DrawBottomRightLoadout(*GM, Player, Scale);
}

void ADeadfallHUD::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RemoveCommandOverlayWidget();
	Super::EndPlay(EndPlayReason);
}

// ---------------------------------------------------------------------------------------------
// Slate command overlay
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::SetCommandMenuVisible(bool bVisible)
{
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport.Get() : nullptr;

	if (!bVisible)
	{
		if (CommandOverlayContainer.IsValid())
		{
			if (Viewport)
			{
				Viewport->RemoveViewportWidgetContent(CommandOverlayContainer.ToSharedRef());
			}
			CommandOverlayContainer.Reset();
		}

		bCommandMenuVisible = false;
		return;
	}

	if (!Viewport || !FSlateApplication::IsInitialized())
	{
		return;
	}

	if (!CommandOverlay.IsValid())
	{
		const UWorld* World = GetWorld();
		ADeadfallGameMode* GM = World ? World->GetAuthGameMode<ADeadfallGameMode>() : nullptr;
		if (!GM)
		{
			return;
		}

		CommandOverlay = SNew(SDeadfallCommandOverlay)
			.GameMode(TWeakObjectPtr<ADeadfallGameMode>(GM));
	}

	if (!CommandOverlayContainer.IsValid())
	{
		const TSharedPtr<SWidget> OverlayContent = CommandOverlay;
		const TSharedRef<SWidget> Container = SNew(SWeakWidget)
			.PossiblyNullContent(OverlayContent);

		CommandOverlayContainer = Container;
		Viewport->AddViewportWidgetContent(Container, DeadfallHudPrivate::CommandOverlayZOrder);
	}

	bCommandMenuVisible = true;

	CommandOverlay->RefreshView();
	FSlateApplication::Get().SetKeyboardFocus(CommandOverlay, EFocusCause::SetDirectly);
}

void ADeadfallHUD::RemoveCommandOverlayWidget()
{
	if (CommandOverlayContainer.IsValid())
	{
		if (GEngine && GEngine->GameViewport)
		{
			GEngine->GameViewport->RemoveViewportWidgetContent(CommandOverlayContainer.ToSharedRef());
		}
		CommandOverlayContainer.Reset();
	}

	CommandOverlay.Reset();
	bCommandMenuVisible = false;
}

// ---------------------------------------------------------------------------------------------
// Canvas primitives
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::DrawRectFilled(float X, float Y, float Width, float Height, const FLinearColor& Color)
{
	if (!Canvas || Width <= 0.f || Height <= 0.f || Color.A <= 0.f)
	{
		return;
	}

	FCanvasTileItem Tile(FVector2D(X, Y), FVector2D(Width, Height), Color);
	Tile.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Tile);
}

void ADeadfallHUD::DrawRectOutline(float X, float Y, float Width, float Height, const FLinearColor& Color, float Thickness)
{
	if (Width <= 0.f || Height <= 0.f)
	{
		return;
	}

	const float T = FMath::Clamp(Thickness, 1.f, FMath::Max(1.f, FMath::Min(Width, Height) * 0.5f));

	DrawRectFilled(X, Y, Width, T, Color);
	DrawRectFilled(X, Y + Height - T, Width, T, Color);
	DrawRectFilled(X, Y + T, T, Height - 2.f * T, Color);
	DrawRectFilled(X + Width - T, Y + T, T, Height - 2.f * T, Color);
}

FVector2D ADeadfallHUD::DrawTextShadowed(const FString& Text, float X, float Y, const FLinearColor& Color, float TextScale, EHudTextAlign Align, const UFont* Font)
{
	if (!Canvas || Text.IsEmpty())
	{
		return FVector2D::ZeroVector;
	}

	const UFont* UseFont = Font ? Font : DeadfallHudPrivate::BodyFont();
	if (!UseFont)
	{
		return FVector2D::ZeroVector;
	}

	float TextWidth = 0.f;
	float TextHeight = 0.f;
	Canvas->TextSize(UseFont, Text, TextWidth, TextHeight);
	TextWidth *= TextScale;
	TextHeight *= TextScale;

	float DrawX = X;
	if (Align == EHudTextAlign::Center)
	{
		DrawX = X - TextWidth * 0.5f;
	}
	else if (Align == EHudTextAlign::Right)
	{
		DrawX = X - TextWidth;
	}

	if (Color.A > 0.f)
	{
		FCanvasTextItem Item(FVector2D(FMath::RoundToFloat(DrawX), FMath::RoundToFloat(Y)), FText::FromString(Text), UseFont, Color);
		Item.Scale = FVector2D(TextScale, TextScale);
		Item.BlendMode = SE_BLEND_Translucent;
		Item.EnableShadow(FLinearColor(0.f, 0.f, 0.f, Color.A * 0.85f), FVector2D(1.f, 1.f));
		Canvas->DrawItem(Item);
	}

	return FVector2D(TextWidth, TextHeight);
}

void ADeadfallHUD::DrawProgressBar(float X, float Y, float Width, float Height, float Ratio, const FLinearColor& FillColor, const FLinearColor& BackColor, const FLinearColor& BorderColor)
{
	const float Clamped = FMath::Clamp(Ratio, 0.f, 1.f);

	DrawRectFilled(X, Y, Width, Height, BackColor);
	DrawRectFilled(X, Y, Width * Clamped, Height, FillColor);
	DrawRectOutline(X, Y, Width, Height, BorderColor, 1.f);
}

// ---------------------------------------------------------------------------------------------
// Top-left: wave, infected, credits, score
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::DrawTopLeftStatus(const ADeadfallGameMode& GM, float Scale)
{
	using namespace DeadfallOverlayStyle;
	DEADFALL_HUD_DECLARE_TXT();

	const float X = 24.f * Scale;
	const float Y = 24.f * Scale;
	const float W = 310.f * Scale;
	const float H = 142.f * Scale;
	const float Pad = 14.f * Scale;
	const float Right = X + W - Pad;

	DrawRectFilled(X, Y, W, H, Ink(0.62f));
	DrawRectFilled(X, Y, 3.f * Scale, H, Amber());

	// Wave number.
	Txt(TEXT("WAVE"), X + Pad, Y + 10.f * Scale, 14.f * Scale, TextMuted());
	Txt(FString::Printf(TEXT("%02d"), GM.GetCurrentWave()), X + Pad, Y + 28.f * Scale, 46.f * Scale, TextPrimary());

	// Phase tag.
	FString PhaseText = TEXT("WAVE ACTIVE");
	FLinearColor PhaseColor = Crimson();
	switch (GM.GetGamePhase())
	{
	case EDeadfallGamePhase::Prep:
		PhaseText = TEXT("PREP PHASE");
		PhaseColor = Cyan();
		break;
	case EDeadfallGamePhase::BetweenWaves:
		PhaseText = TEXT("INTERMISSION");
		PhaseColor = Cyan();
		break;
	default:
		break;
	}
	Txt(PhaseText, Right, Y + 10.f * Scale, 14.f * Scale, PhaseColor, EHudTextAlign::Right);

	// Infected remaining.
	const int32 Remaining = FMath::Max(0, GM.GetRemainingZombies());
	Txt(TEXT("INFECTED"), Right, Y + 32.f * Scale, 13.f * Scale, TextMuted(), EHudTextAlign::Right);
	Txt(FString::Printf(TEXT("%d"), Remaining), Right, Y + 46.f * Scale, 28.f * Scale, Remaining > 0 ? Crimson() : TextMuted(), EHudTextAlign::Right);

	DrawRectFilled(X + Pad, Y + 84.f * Scale, W - 2.f * Pad, FMath::Max(1.f, Scale), DeadfallOverlayStyle::Line(0.9f));

	// Credits and score.
	Txt(TEXT("CREDITS"), X + Pad, Y + 90.f * Scale, 12.f * Scale, TextMuted());
	Txt(FString::Printf(TEXT("$%d"), GM.GetCredits()), X + Pad, Y + 104.f * Scale, 28.f * Scale, Amber());

	Txt(TEXT("SCORE"), Right, Y + 90.f * Scale, 12.f * Scale, TextMuted(), EHudTextAlign::Right);
	Txt(FString::Printf(TEXT("%d"), GM.GetScore()), Right, Y + 106.f * Scale, 24.f * Scale, TextPrimary(), EHudTextAlign::Right);

	// Bodycam stamp.
	const ADeadfallCharacter* Player = Cast<ADeadfallCharacter>(GetOwningPawn());
	if (Player && Player->bBodycamMode)
	{
		const float Time = DeadfallHudPrivate::RealTime(GetWorld());
		const float StampY = Y + H + 12.f * Scale;
		const bool bDotOn = FMath::Fmod(Time, 1.f) < 0.6f;

		DeadfallHudPrivate::NGon(Canvas, X + 8.f * Scale, StampY + 9.f * Scale, 6.f * Scale, 16, Crimson(bDotOn ? 1.f : 0.25f));
		Txt(TEXT("REC // BODYCAM"), X + 22.f * Scale, StampY, 17.f * Scale, TextPrimary(0.92f));
	}
}

// ---------------------------------------------------------------------------------------------
// Top-center: Power Core, prep countdown, boss bar
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::DrawTopCenterCoreAndBoss(const ADeadfallGameMode& GM, float Scale)
{
	using namespace DeadfallOverlayStyle;
	DEADFALL_HUD_DECLARE_TXT();

	const float Time = DeadfallHudPrivate::RealTime(GetWorld());
	const float CenterX = Canvas->ClipX * 0.5f;
	float Y = 22.f * Scale;

	// --- Power Core ------------------------------------------------------------------------------
	if (const ADeadfallPowerCore* Core = GM.GetPowerCore())
	{
		const float BarW = 480.f * Scale;
		const float BarH = 16.f * Scale;
		const float X = CenterX - BarW * 0.5f;

		const float Ratio = Core->GetHpRatio();
		const bool bUnderAttack = Core->IsUnderAttack() && !Core->IsDestroyed();
		const float AttackPulse = DeadfallHudPrivate::Pulse(Time, 11.f);

		FLinearColor Fill = Cyan();
		if (Ratio <= 0.30f)
		{
			Fill = Crimson();
		}
		else if (Ratio <= 0.55f)
		{
			Fill = Amber();
		}

		Txt(FString::Printf(TEXT("POWER CORE  //  SHIELD LV.%d"), Core->CoreLevel), X, Y, 15.f * Scale, TextPrimary());
		Txt(FString::Printf(TEXT("%d / %d"), FMath::RoundToInt(FMath::Max(0.f, Core->CoreHp)), FMath::RoundToInt(Core->CoreMaxHp)),
			X + BarW, Y, 15.f * Scale, Fill, EHudTextAlign::Right);
		Y += 20.f * Scale;

		const FLinearColor Border = bUnderAttack
			? FMath::Lerp(DeadfallOverlayStyle::Line(), Crimson(), AttackPulse)
			: DeadfallOverlayStyle::Line();

		DrawProgressBar(X, Y, BarW, BarH, Ratio, Fill.CopyWithNewOpacity(0.92f), Ink(0.72f), Border);

		// Quarter ticks.
		for (int32 Tick = 1; Tick < 4; ++Tick)
		{
			DrawRectFilled(X + BarW * 0.25f * static_cast<float>(Tick), Y + 1.f, FMath::Max(1.f, Scale), BarH - 2.f, Ink(0.55f));
		}

		// White flash on every hit.
		const float HitFlash = FMath::Clamp(Core->GetHitFlash(), 0.f, 1.f);
		DrawRectFilled(X, Y, BarW, BarH, FLinearColor(1.f, 1.f, 1.f, HitFlash * 0.35f));

		if (bUnderAttack)
		{
			DrawRectOutline(X - 2.f * Scale, Y - 2.f * Scale, BarW + 4.f * Scale, BarH + 4.f * Scale, Crimson(0.25f + 0.55f * AttackPulse), FMath::Max(1.f, Scale));
		}

		Y += BarH + 6.f * Scale;

		if (bUnderAttack)
		{
			Txt(TEXT("CORE UNDER ATTACK"), CenterX, Y, 18.f * Scale, Crimson(0.35f + 0.65f * AttackPulse), EHudTextAlign::Center);
			Y += 24.f * Scale;
		}
	}

	// --- Prep countdown --------------------------------------------------------------------------
	const EDeadfallGamePhase Phase = GM.GetGamePhase();
	if (Phase == EDeadfallGamePhase::Prep || Phase == EDeadfallGamePhase::BetweenWaves)
	{
		const float PillW = 400.f * Scale;
		const float PillH = 30.f * Scale;
		const float X = CenterX - PillW * 0.5f;
		const float TextPx = 15.f * Scale;
		const float TextY = Y + (PillH - TextPx) * 0.5f;

		const int32 Seconds = FMath::Max(0, FMath::CeilToInt(GM.GetPrepTimer()));
		const bool bUrgent = Seconds <= 5;
		const FLinearColor Accent = bUrgent ? Amber() : Cyan();

		DrawRectFilled(X, Y, PillW, PillH, Ink(0.70f));
		DrawRectOutline(X, Y, PillW, PillH, Accent.CopyWithNewOpacity(0.60f), 1.f);
		DrawRectFilled(X, Y, 3.f * Scale, PillH, Accent);

		Txt(FString::Printf(TEXT("WAVE %d IN %d:%02d"), GM.GetCurrentWave(), Seconds / 60, Seconds % 60),
			X + 14.f * Scale, TextY, TextPx, Accent);
		Txt(TEXT("[ENTER] START WAVE"), X + PillW - 12.f * Scale, TextY, TextPx,
			TextPrimary(0.65f + 0.35f * DeadfallHudPrivate::Pulse(Time, 4.f)), EHudTextAlign::Right);

		Y += PillH + 10.f * Scale;
	}

	// --- Boss ------------------------------------------------------------------------------------
	const ADeadfallZombie* Boss = GM.GetActiveBoss();
	if (IsValid(Boss) && Boss->IsAlive())
	{
		const float BarW = 620.f * Scale;
		const float BarH = 14.f * Scale;
		const float X = CenterX - BarW * 0.5f;
		const float Ratio = Boss->GetMaxHp() > 0.f ? Boss->GetHp() / Boss->GetMaxHp() : 0.f;

		Y += 4.f * Scale;
		Txt(Boss->GetDisplayName(), CenterX, Y, 18.f * Scale, Crimson(), EHudTextAlign::Center);
		Y += 23.f * Scale;

		DrawProgressBar(X, Y, BarW, BarH, Ratio, Crimson(0.95f), Ink(0.75f), Crimson(0.45f + 0.35f * DeadfallHudPrivate::Pulse(Time, 3.f)));
		Txt(FString::Printf(TEXT("%d%%"), FMath::Clamp(FMath::CeilToInt(Ratio * 100.f), 0, 100)),
			X + BarW + 10.f * Scale, Y - 1.f * Scale, 15.f * Scale, TextPrimary());
	}
}

// ---------------------------------------------------------------------------------------------
// Top-right: radar and kill feed
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::DrawTopRightRadarAndFeed(const ADeadfallGameMode& GM, const ADeadfallCharacter* Player, float Scale)
{
	using namespace DeadfallOverlayStyle;
	DEADFALL_HUD_DECLARE_TXT();

	const float Time = DeadfallHudPrivate::RealTime(GetWorld());
	const float Margin = 24.f * Scale;
	const float Radius = 105.f * Scale;
	const float CenterX = Canvas->ClipX - Margin - Radius;
	const float CenterY = Margin + Radius;
	const float Hair = FMath::Max(1.f, Scale);

	// --- View origin and heading -------------------------------------------------------------------
	FVector Origin = FVector::ZeroVector;
	float YawDeg = 0.f;
	bool bHasView = false;

	if (Player)
	{
		Origin = Player->GetActorLocation();
		YawDeg = static_cast<float>(Player->GetControlRotation().Yaw);
		bHasView = true;
	}
	else if (const APlayerController* PC = GetOwningPlayerController())
	{
		FVector ViewLocation = FVector::ZeroVector;
		FRotator ViewRotation = FRotator::ZeroRotator;
		PC->GetPlayerViewPoint(ViewLocation, ViewRotation);
		Origin = ViewLocation;
		YawDeg = static_cast<float>(ViewRotation.Yaw);
		bHasView = true;
	}

	const float YawRad = FMath::DegreesToRadians(YawDeg);
	const float CosYaw = FMath::Cos(YawRad);
	const float SinYaw = FMath::Sin(YawRad);
	const float MaxBlipRadius = Radius - 7.f * Scale;

	// World position -> radar pixel. Forward is up. Returns true if the point was inside the range.
	auto ToRadar = [&](const FVector& WorldLocation, float& OutX, float& OutY) -> bool
	{
		const float DeltaX = static_cast<float>(WorldLocation.X - Origin.X);
		const float DeltaY = static_cast<float>(WorldLocation.Y - Origin.Y);

		const float RightAmount = -DeltaX * SinYaw + DeltaY * CosYaw;
		const float ForwardAmount = DeltaX * CosYaw + DeltaY * SinYaw;

		float Px = RightAmount * Radius / DeadfallHudPrivate::RadarRangeCm;
		float Py = -ForwardAmount * Radius / DeadfallHudPrivate::RadarRangeCm;

		const float Length = FMath::Sqrt(Px * Px + Py * Py);
		const bool bInside = Length <= MaxBlipRadius;
		if (!bInside && Length > KINDA_SMALL_NUMBER)
		{
			Px *= MaxBlipRadius / Length;
			Py *= MaxBlipRadius / Length;
		}

		OutX = CenterX + Px;
		OutY = CenterY + Py;
		return bInside;
	};

	// --- Dish ----------------------------------------------------------------------------------------
	DeadfallHudPrivate::NGon(Canvas, CenterX, CenterY, Radius, 48, Ink(0.70f));
	DeadfallHudPrivate::Ring(Canvas, CenterX, CenterY, Radius, 48, Cyan(0.55f), Hair);
	DeadfallHudPrivate::Ring(Canvas, CenterX, CenterY, Radius * 0.66f, 40, DeadfallOverlayStyle::Line(0.70f), Hair);
	DeadfallHudPrivate::Ring(Canvas, CenterX, CenterY, Radius * 0.33f, 32, DeadfallOverlayStyle::Line(0.70f), Hair);
	DeadfallHudPrivate::Line(Canvas, CenterX - Radius, CenterY, CenterX + Radius, CenterY, DeadfallOverlayStyle::Line(0.45f), Hair);
	DeadfallHudPrivate::Line(Canvas, CenterX, CenterY - Radius, CenterX, CenterY + Radius, DeadfallOverlayStyle::Line(0.45f), Hair);

	if (bHasView)
	{
		// North marker (world +X) rotating around the rim.
		const float NorthX = CenterX - SinYaw * (Radius - 12.f * Scale);
		const float NorthY = CenterY - CosYaw * (Radius - 12.f * Scale);
		Txt(TEXT("N"), NorthX, NorthY - 7.f * Scale, 13.f * Scale, TextMuted(), EHudTextAlign::Center);

		// --- Build pads and defenses ---------------------------------------------------------------
		for (const TObjectPtr<ADeadfallBuildPad>& PadPtr : GM.GetBuildPads())
		{
			const ADeadfallBuildPad* Pad = PadPtr.Get();
			if (!IsValid(Pad))
			{
				continue;
			}

			float Bx = 0.f;
			float By = 0.f;
			const bool bInside = ToRadar(Pad->GetActorLocation(), Bx, By);

			const ADeadfallDefense* Defense = Pad->DeployedDefense.Get();
			if (IsValid(Defense) && Defense->IsAlive())
			{
				const bool bDamaged = Defense->GetHpRatio() < 0.5f;
				const FLinearColor Color = bDamaged ? Amber() : Emerald();
				DeadfallHudPrivate::NGon(Canvas, Bx, By, 4.5f * Scale, 10, Color.CopyWithNewOpacity(bInside ? 1.f : 0.5f));
			}
			else if (bInside)
			{
				const float Size = 5.f * Scale;
				DrawRectOutline(Bx - Size * 0.5f, By - Size * 0.5f, Size, Size, TextMuted(0.55f), 1.f);
			}
		}

		// --- Power Core ----------------------------------------------------------------------------
		if (const ADeadfallPowerCore* Core = GM.GetPowerCore())
		{
			float Bx = 0.f;
			float By = 0.f;
			ToRadar(Core->GetActorLocation(), Bx, By);

			const bool bAlert = Core->IsUnderAttack();
			const FLinearColor CoreColor = bAlert ? FMath::Lerp(Cyan(), Crimson(), DeadfallHudPrivate::Pulse(Time, 11.f)) : Cyan();

			// A four sided n-gon is a diamond.
			DeadfallHudPrivate::NGon(Canvas, Bx, By, 7.5f * Scale, 4, CoreColor);
			DeadfallHudPrivate::NGon(Canvas, Bx, By, 3.f * Scale, 4, Ink(0.85f));
		}

		// --- Infected ------------------------------------------------------------------------------
		for (const TWeakObjectPtr<ADeadfallZombie>& ZombiePtr : GM.GetActiveZombies())
		{
			const ADeadfallZombie* Zombie = ZombiePtr.Get();
			if (!Zombie || !Zombie->IsAlive())
			{
				continue;
			}

			float Bx = 0.f;
			float By = 0.f;
			const bool bInside = ToRadar(Zombie->GetActorLocation(), Bx, By);

			if (Zombie->IsBoss())
			{
				const float BossPulse = DeadfallHudPrivate::Pulse(Time, 6.f);
				DeadfallHudPrivate::NGon(Canvas, Bx, By, 5.f * Scale, 12, Crimson());
				DeadfallHudPrivate::Ring(Canvas, Bx, By, (7.f + 6.f * BossPulse) * Scale, 20, Crimson(1.f - 0.65f * BossPulse), FMath::Max(1.f, 1.5f * Scale));
			}
			else
			{
				const float Size = (bInside ? 4.f : 3.f) * Scale;
				DrawRectFilled(Bx - Size * 0.5f, By - Size * 0.5f, Size, Size, Crimson(bInside ? 0.95f : 0.45f));
			}
		}

		// --- Player chevron (always facing up) -----------------------------------------------------
		const float Tip = 7.f * Scale;
		const float Wing = 5.f * Scale;
		const float Thick = FMath::Max(1.f, 1.5f * Scale);
		DeadfallHudPrivate::Line(Canvas, CenterX, CenterY - Tip, CenterX - Wing, CenterY + Wing, TextPrimary(), Thick);
		DeadfallHudPrivate::Line(Canvas, CenterX, CenterY - Tip, CenterX + Wing, CenterY + Wing, TextPrimary(), Thick);
		DeadfallHudPrivate::Line(Canvas, CenterX - Wing, CenterY + Wing, CenterX, CenterY + Wing * 0.35f, TextPrimary(), Thick);
		DeadfallHudPrivate::Line(Canvas, CenterX + Wing, CenterY + Wing, CenterX, CenterY + Wing * 0.35f, TextPrimary(), Thick);
	}

	// --- Kill feed -------------------------------------------------------------------------------
	const TArray<FDeadfallKillFeedItem>& Feed = GM.GetKillFeed();
	const float RightEdge = Canvas->ClipX - Margin;
	const float RowH = 24.f * Scale;
	const float TextPx = 15.f * Scale;
	float RowY = CenterY + Radius + 16.f * Scale;

	const int32 MaxRows = 6;
	int32 Rows = 0;
	for (const FDeadfallKillFeedItem& Entry : Feed)
	{
		if (Rows >= MaxRows)
		{
			break;
		}

		const float Alpha = FMath::Clamp(Entry.TimeRemaining, 0.f, 1.f);
		if (Alpha <= 0.f)
		{
			continue;
		}

		const float RowW = 2.f * Radius;
		DrawRectFilled(RightEdge - RowW, RowY, RowW, RowH - 3.f * Scale, Ink(0.50f * Alpha));
		DrawRectFilled(RightEdge - 3.f * Scale, RowY, 3.f * Scale, RowH - 3.f * Scale, Entry.Color.CopyWithNewOpacity(Alpha));

		const float TextY = RowY + (RowH - 3.f * Scale - TextPx) * 0.5f;
		float TextRight = RightEdge - 10.f * Scale;

		if (Entry.Points != 0)
		{
			const FVector2D PointsSize = Txt(FString::Printf(TEXT("+%d"), Entry.Points), TextRight, TextY, TextPx, Amber(Alpha), EHudTextAlign::Right);
			TextRight -= static_cast<float>(PointsSize.X) + 8.f * Scale;
		}

		Txt(Entry.Text.ToString(), TextRight, TextY, TextPx, Entry.Color.CopyWithNewOpacity(Alpha), EHudTextAlign::Right);

		RowY += RowH;
		++Rows;
	}
}

// ---------------------------------------------------------------------------------------------
// Center: vignette, crosshair, hitmarker, reload bar, banner, toast
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::DrawCenterReticleAndAlerts(const ADeadfallGameMode& GM, const ADeadfallCharacter* Player, float Scale)
{
	using namespace DeadfallOverlayStyle;
	DEADFALL_HUD_DECLARE_TXT();

	const float Time = DeadfallHudPrivate::RealTime(GetWorld());
	const float ScreenW = Canvas->ClipX;
	const float ScreenH = Canvas->ClipY;
	const float CenterX = ScreenW * 0.5f;
	const float CenterY = ScreenH * 0.5f;

	// --- M110 sniper scope -----------------------------------------------------------------------
	// The character hides the rifle above the same 0.62 threshold (its scope glass is opaque).
	// Drawn first, so the damage vignette, the hitmarker and every panel stay on top of the black surround.
	const bool bSniperScope = Player && !Player->bIsDead && !GM.IsCommandMenuOpen()
		&& Player->GetCurrentWeaponConfig().Id == EDeadfallWeaponId::M110
		&& Player->GetAdsAlpha() > 0.62f;
	if (bSniperScope)
	{
		const FLinearColor ScopeBlack(0.f, 0.f, 0.f, 1.f);
		const float ScopeRadius = FMath::FloorToFloat(FMath::Min(ScreenH * 0.46f, ScreenW * 0.48f));
		const float ScopeLeft = CenterX - ScopeRadius;
		const float ScopeRight = CenterX + ScopeRadius;
		const float ScopeTop = CenterY - ScopeRadius;
		const float ScopeBottom = CenterY + ScopeRadius;

		// Four bars around the square that encloses the aperture.
		DrawRectFilled(0.f, 0.f, ScreenW, ScopeTop, ScopeBlack);
		DrawRectFilled(0.f, ScopeBottom, ScreenW, ScreenH - ScopeBottom, ScopeBlack);
		DrawRectFilled(0.f, ScopeTop, ScopeLeft, 2.f * ScopeRadius, ScopeBlack);
		DrawRectFilled(ScopeRight, ScopeTop, ScreenW - ScopeRight, 2.f * ScopeRadius, ScopeBlack);

		// Corner strips turn the square into a circle.
		const float ScopeRowStep = FMath::Max(2.f, FMath::RoundToFloat(2.f * Scale));
		for (float ScopeRow = -ScopeRadius; ScopeRow < ScopeRadius; ScopeRow += ScopeRowStep)
		{
			const float ScopeRowH = FMath::Min(ScopeRowStep, ScopeRadius - ScopeRow);
			const float ScopeSampleY = ScopeRow + ScopeRowH * 0.5f;
			const float ScopeInside = ScopeRadius * ScopeRadius - ScopeSampleY * ScopeSampleY;
			const float ScopeHalfW = ScopeInside > 0.f ? FMath::Sqrt(ScopeInside) : 0.f;
			const float ScopeCornerW = ScopeRadius - ScopeHalfW;

			DrawRectFilled(ScopeLeft, CenterY + ScopeRow, ScopeCornerW, ScopeRowH, ScopeBlack);
			DrawRectFilled(CenterX + ScopeHalfW, CenterY + ScopeRow, ScopeCornerW, ScopeRowH, ScopeBlack);
		}

		// Rim: a solid ring over the strip edges, then two softer ones for the tube shadow.
		DeadfallHudPrivate::Ring(Canvas, CenterX, CenterY, ScopeRadius - 1.f * Scale, 96, ScopeBlack, 5.f * Scale);
		DeadfallHudPrivate::Ring(Canvas, CenterX, CenterY, ScopeRadius - 7.f * Scale, 96, FLinearColor(0.f, 0.f, 0.f, 0.45f), 7.f * Scale);
		DeadfallHudPrivate::Ring(Canvas, CenterX, CenterY, ScopeRadius - 16.f * Scale, 96, FLinearColor(0.f, 0.f, 0.f, 0.20f), 10.f * Scale);

		// Reticle: hairlines across the aperture, heavy posts from the rim.
		const FLinearColor ReticleInk(0.f, 0.f, 0.f, 0.92f);
		const float HairT = FMath::Max(1.f, FMath::RoundToFloat(Scale));
		const float PostT = FMath::Max(3.f, FMath::RoundToFloat(4.f * Scale));
		const float PostInner = ScopeRadius * 0.42f;
		const float PostLen = ScopeRadius - PostInner;

		DrawRectFilled(ScopeLeft, CenterY - HairT * 0.5f, 2.f * ScopeRadius, HairT, ReticleInk);
		DrawRectFilled(CenterX - HairT * 0.5f, ScopeTop, HairT, 2.f * ScopeRadius, ReticleInk);

		DrawRectFilled(ScopeLeft, CenterY - PostT * 0.5f, PostLen, PostT, ReticleInk);
		DrawRectFilled(CenterX + PostInner, CenterY - PostT * 0.5f, PostLen, PostT, ReticleInk);
		DrawRectFilled(CenterX - PostT * 0.5f, ScopeTop, PostT, PostLen, ReticleInk);
		DrawRectFilled(CenterX - PostT * 0.5f, CenterY + PostInner, PostT, PostLen, ReticleInk);

		// Four dots per arm, with a fine half-step tick between them.
		const float DotSpacing = ScopeRadius * 0.08f;
		const float DotRadius = FMath::Max(2.f, 2.5f * Scale);
		const float TickHalfLen = FMath::Max(2.f, 3.f * Scale);
		for (int32 DotIndex = 1; DotIndex <= 4; ++DotIndex)
		{
			const float DotOffset = DotSpacing * static_cast<float>(DotIndex);
			DeadfallHudPrivate::NGon(Canvas, CenterX - DotOffset, CenterY, DotRadius, 12, ReticleInk);
			DeadfallHudPrivate::NGon(Canvas, CenterX + DotOffset, CenterY, DotRadius, 12, ReticleInk);
			DeadfallHudPrivate::NGon(Canvas, CenterX, CenterY - DotOffset, DotRadius, 12, ReticleInk);
			DeadfallHudPrivate::NGon(Canvas, CenterX, CenterY + DotOffset, DotRadius, 12, ReticleInk);

			const float TickOffset = DotOffset - DotSpacing * 0.5f;
			DrawRectFilled(CenterX - TickOffset - HairT * 0.5f, CenterY - TickHalfLen, HairT, 2.f * TickHalfLen, ReticleInk);
			DrawRectFilled(CenterX + TickOffset - HairT * 0.5f, CenterY - TickHalfLen, HairT, 2.f * TickHalfLen, ReticleInk);
			DrawRectFilled(CenterX - TickHalfLen, CenterY - TickOffset - HairT * 0.5f, 2.f * TickHalfLen, HairT, ReticleInk);
			DrawRectFilled(CenterX - TickHalfLen, CenterY + TickOffset - HairT * 0.5f, 2.f * TickHalfLen, HairT, ReticleInk);
		}

		// Illuminated aiming point.
		DeadfallHudPrivate::NGon(Canvas, CenterX, CenterY, FMath::Max(3.f, 4.5f * Scale), 12, FLinearColor(1.0f, 0.30f, 0.10f, 0.28f));
		DeadfallHudPrivate::NGon(Canvas, CenterX, CenterY, FMath::Max(1.5f, 1.8f * Scale), 12, FLinearColor(1.0f, 0.16f, 0.14f, 0.95f));
	}

	// --- Damage vignette -------------------------------------------------------------------------
	float Vignette = FMath::Clamp(GM.GetDamageFlash(), 0.f, 1.f);
	if (Player && !Player->bIsDead && Player->MaxHealth > 0.f)
	{
		// Persistent heartbeat when close to death.
		const float HealthRatio = Player->Health / Player->MaxHealth;
		if (HealthRatio < 0.30f)
		{
			const float LowHealth = (0.30f - HealthRatio) / 0.30f;
			Vignette = FMath::Max(Vignette, LowHealth * (0.30f + 0.25f * DeadfallHudPrivate::Pulse(Time, 5.f)));
		}
	}

	if (Vignette > 0.01f)
	{
		// Nested frames fading toward the middle of the screen approximate a radial falloff.
		const int32 Steps = 14;
		const float Band = FMath::Max(2.f, ScreenH * 0.20f / static_cast<float>(Steps));
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			const float Falloff = 1.f - static_cast<float>(Step) / static_cast<float>(Steps);
			const float Inset = Band * static_cast<float>(Step);
			DrawRectOutline(Inset, Inset, ScreenW - 2.f * Inset, ScreenH - 2.f * Inset, Crimson(Vignette * 0.60f * Falloff * Falloff), Band);
		}
	}

	const bool bMenuOpen = GM.IsCommandMenuOpen();
	const bool bCanAim = Player && !Player->bIsDead && !bMenuOpen;

	// --- Crosshair -------------------------------------------------------------------------------
	// Skipped inside the M110 scope, which has its own reticle (drawn above).
	if (bCanAim && !bSniperScope)
	{
		float FovDeg = 90.f;
		if (const APlayerController* PC = GetOwningPlayerController())
		{
			if (PC->PlayerCameraManager)
			{
				FovDeg = PC->PlayerCameraManager->GetFOVAngle();
			}
		}
		FovDeg = FMath::Clamp(FovDeg, 10.f, 170.f);

		// Project the spread cone onto the screen so the gap matches where shots can land.
		const float SpreadRad = FMath::DegreesToRadians(FMath::Clamp(Player->CurrentSpreadDeg, 0.f, 30.f));
		const float HalfFovRad = FMath::DegreesToRadians(FovDeg * 0.5f);
		float Gap = FMath::Tan(SpreadRad) / FMath::Tan(HalfFovRad) * (ScreenW * 0.5f);

		float Alpha = 0.92f;
		if (Player->bIsAds)
		{
			Gap *= 0.55f;
			Alpha = 0.28f;
		}
		else if (Player->bIsSprinting)
		{
			Alpha = 0.50f;
		}
		if (Player->bIsReloading)
		{
			Alpha *= 0.55f;
		}

		Gap = FMath::Clamp(Gap, 3.f * Scale, 130.f * Scale);

		const float Len = (Player->bIsAds ? 6.f : 10.f) * Scale;
		const float Thick = FMath::Max(2.f, FMath::RoundToFloat(2.f * Scale));
		const float HalfThick = Thick * 0.5f;
		const FLinearColor Core = TextPrimary(Alpha);
		const FLinearColor Edge = FLinearColor(0.f, 0.f, 0.f, Alpha * 0.55f);

		auto Tick = [&](float X, float Y, float W, float H)
		{
			DrawRectFilled(X - 1.f, Y - 1.f, W + 2.f, H + 2.f, Edge);
			DrawRectFilled(X, Y, W, H, Core);
		};

		Tick(CenterX - Gap - Len, CenterY - HalfThick, Len, Thick);
		Tick(CenterX + Gap, CenterY - HalfThick, Len, Thick);
		Tick(CenterX - HalfThick, CenterY - Gap - Len, Thick, Len);
		Tick(CenterX - HalfThick, CenterY + Gap, Thick, Len);

		// Center dot. Aiming through the translucent lens of an optic swaps it for a red dot.
		const EDeadfallWeaponId ReticleWeaponId = Player->GetCurrentWeaponConfig().Id;
		const bool bOpticDot = Player->bIsAds
			&& (ReticleWeaponId == EDeadfallWeaponId::MK18 || ReticleWeaponId == EDeadfallWeaponId::MP7 || ReticleWeaponId == EDeadfallWeaponId::M249);
		if (bOpticDot)
		{
			const float OpticBlend = Player->GetAdsAlpha();
			const float OpticDotSize = FMath::Max(2.f, FMath::RoundToFloat(3.f * Scale));
			const float OpticGlowSize = OpticDotSize + FMath::Max(2.f, FMath::RoundToFloat(2.f * Scale));
			DrawRectFilled(CenterX - OpticGlowSize * 0.5f, CenterY - OpticGlowSize * 0.5f, OpticGlowSize, OpticGlowSize, FLinearColor(1.0f, 0.16f, 0.14f, 0.22f * OpticBlend));
			DrawRectFilled(CenterX - OpticDotSize * 0.5f, CenterY - OpticDotSize * 0.5f, OpticDotSize, OpticDotSize, FLinearColor(1.0f, 0.16f, 0.14f, 0.85f * OpticBlend));
		}
		else
		{
			Tick(CenterX - HalfThick, CenterY - HalfThick, Thick, Thick);
		}

		// Pellet weapons also show the spread circle.
		if (Player->GetCurrentWeaponConfig().Pellets > 1)
		{
			DeadfallHudPrivate::Ring(Canvas, CenterX, CenterY, Gap, 40, TextPrimary(Alpha * 0.45f), FMath::Max(1.f, Scale));
		}
	}

	// --- Hitmarker -------------------------------------------------------------------------------
	const float HitTimer = GM.GetHitmarkerTimer();
	if (HitTimer > 0.f && !bMenuOpen)
	{
		const bool bKill = GM.WasHitmarkerKill();
		const bool bHead = GM.WasHitmarkerHeadshot();
		const float Alpha = FMath::Clamp(HitTimer / 0.15f, 0.f, 1.f);

		FLinearColor Color = FLinearColor(1.f, 1.f, 1.f, Alpha);
		if (bKill)
		{
			Color = Crimson(Alpha);
		}
		else if (bHead)
		{
			Color = Amber(Alpha);
		}

		// The X pops outward as it fades.
		const float Spread = (1.f - Alpha) * 4.f * Scale;
		const float Inner = (bKill ? 8.f : 6.f) * Scale + Spread;
		const float Outer = (bKill ? 20.f : 15.f) * Scale + Spread;
		const float Thick = FMath::Max(2.f, (bKill ? 3.f : 2.f) * Scale);

		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			const float Sx = (Corner & 1) ? 1.f : -1.f;
			const float Sy = (Corner & 2) ? 1.f : -1.f;
			DeadfallHudPrivate::Line(Canvas, CenterX + Sx * Inner, CenterY + Sy * Inner, CenterX + Sx * Outer, CenterY + Sy * Outer, Color, Thick);
		}
	}

	// --- Reload bar / ammo warnings --------------------------------------------------------------
	if (bCanAim)
	{
		const float BarW = 150.f * Scale;
		const float BarH = 6.f * Scale;
		const float BarX = CenterX - BarW * 0.5f;
		const float BarY = CenterY + 56.f * Scale;

		if (Player->bIsReloading)
		{
			Txt(TEXT("RELOADING"), CenterX, BarY - 20.f * Scale, 14.f * Scale, Amber(), EHudTextAlign::Center);
			DrawProgressBar(BarX, BarY, BarW, BarH, Player->ReloadProgress, Amber(), Ink(0.70f), DeadfallOverlayStyle::Line());
		}
		else if (Player->GetAmmoInMag() <= 0)
		{
			const float Blink = 0.55f + 0.45f * DeadfallHudPrivate::Pulse(Time, 8.f);
			if (Player->GetAmmoReserve() > 0)
			{
				Txt(TEXT("[R] RELOAD"), CenterX, BarY - 14.f * Scale, 16.f * Scale, Amber(Blink), EHudTextAlign::Center);
			}
			else
			{
				Txt(TEXT("NO AMMO"), CenterX, BarY - 14.f * Scale, 16.f * Scale, Crimson(Blink), EHudTextAlign::Center);
			}
		}
	}

	// --- Wave banner -----------------------------------------------------------------------------
	const float BannerTimer = GM.GetBannerTimer();
	if (BannerTimer > 0.f)
	{
		const FString Title = GM.GetBannerTitle();
		const FString Sub = GM.GetBannerSub();
		const float Alpha = FMath::Clamp(BannerTimer / 0.5f, 0.f, 1.f);
		const FLinearColor BannerColor = GM.GetBannerColor().CopyWithNewOpacity(Alpha);

		const float TitlePx = 56.f * Scale;
		const float SubPx = 20.f * Scale;
		const float StripH = (Sub.IsEmpty() ? 84.f : 116.f) * Scale;
		const float StripY = ScreenH * 0.22f;

		DrawRectFilled(0.f, StripY, ScreenW, StripH, Ink(0.42f * Alpha));
		DrawRectFilled(0.f, StripY, ScreenW, FMath::Max(1.f, Scale), BannerColor.CopyWithNewOpacity(Alpha * 0.55f));
		DrawRectFilled(0.f, StripY + StripH - FMath::Max(1.f, Scale), ScreenW, FMath::Max(1.f, Scale), BannerColor.CopyWithNewOpacity(Alpha * 0.55f));

		Txt(Title, CenterX, StripY + 12.f * Scale, TitlePx, BannerColor, EHudTextAlign::Center);
		if (!Sub.IsEmpty())
		{
			Txt(Sub, CenterX, StripY + 80.f * Scale, SubPx, TextPrimary(Alpha), EHudTextAlign::Center);
		}
	}

	// --- Toast -----------------------------------------------------------------------------------
	const float ToastTimer = GM.GetToastTimer();
	const FString ToastText = GM.GetToastText();
	if (ToastTimer > 0.f && !ToastText.IsEmpty())
	{
		const float Alpha = FMath::Clamp(ToastTimer / 0.4f, 0.f, 1.f);
		const FLinearColor Accent = GM.IsToastWarning() ? Crimson(Alpha) : Cyan(Alpha);

		const float TextPx = 17.f * Scale;
		const UFont* ToastFont = DeadfallHudPrivate::PickFont(TextPx);
		float TextW = 0.f;
		float TextH = 0.f;
		if (ToastFont)
		{
			Canvas->TextSize(ToastFont, ToastText, TextW, TextH);
			TextW *= DeadfallHudPrivate::FontScale(ToastFont, TextPx);
		}

		const float PillH = 34.f * Scale;
		const float PillW = TextW + 44.f * Scale;
		const float PillX = CenterX - PillW * 0.5f;
		const float PillY = ScreenH * 0.62f;

		DrawRectFilled(PillX, PillY, PillW, PillH, Ink(0.72f * Alpha));
		DrawRectOutline(PillX, PillY, PillW, PillH, Accent.CopyWithNewOpacity(Alpha * 0.55f), 1.f);
		DrawRectFilled(PillX, PillY, 3.f * Scale, PillH, Accent);

		Txt(ToastText, CenterX, PillY + (PillH - TextPx) * 0.5f, TextPx,
			GM.IsToastWarning() ? Crimson(Alpha) : TextPrimary(Alpha), EHudTextAlign::Center);
	}
}

// ---------------------------------------------------------------------------------------------
// Center-bottom: contextual interaction prompt
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::DrawHoverPrompt(const ADeadfallGameMode& GM, const ADeadfallCharacter* Player, float Scale)
{
	using namespace DeadfallOverlayStyle;
	DEADFALL_HUD_DECLARE_TXT();

	if (!Player || Player->bIsDead || GM.IsCommandMenuOpen())
	{
		return;
	}

	const FDeadfallHoverInfo& Hover = Player->CurrentHover;
	if (Hover.Kind == EDeadfallHoverKind::None)
	{
		return;
	}

	struct FPromptLine
	{
		FString Text;
		FLinearColor Color;
	};

	const int32 Credits = GM.GetCredits();

	FString Title;
	FString Subtitle;
	FLinearColor Accent = Cyan();
	float HpRatio = -1.f;
	TArray<FPromptLine, TInlineAllocator<4>> Lines;

	switch (Hover.Kind)
	{
	case EDeadfallHoverKind::EmptyPad:
	{
		const FDeadfallDefenseConfig& Blueprint = DeadfallConfig::GetDefenseConfig(GM.GetSelectedBlueprint());
		const bool bAffordable = Credits >= Blueprint.Price;

		Title = Hover.Label.IsEmpty() ? FString(TEXT("BUILD PAD")) : Hover.Label.ToString();
		Subtitle = TEXT("EMPTY PAD");
		Accent = bAffordable ? Emerald() : Crimson();

		Lines.Add({ FString::Printf(TEXT("[E] BUILD %s  -  $%d"), *Blueprint.ShortName.ToString(), Blueprint.Price), bAffordable ? Emerald() : Crimson() });
		Lines.Add({ TEXT("[X] CYCLE BLUEPRINT"), TextPrimary() });
		break;
	}

	case EDeadfallHoverKind::Defense:
	{
		const FDeadfallDefenseConfig& Config = DeadfallConfig::GetDefenseConfig(Hover.DefenseType);

		Title = FString::Printf(TEXT("%s  LV.%d"), *Config.ShortName.ToString(), Hover.DefenseLevel);
		Subtitle = Hover.Label.ToString();
		Accent = Emerald();
		HpRatio = Hover.MaxHp > 0.f ? FMath::Clamp(Hover.Hp / Hover.MaxHp, 0.f, 1.f) : 0.f;

		if (Hover.bCanUpgrade)
		{
			const bool bAffordable = Credits >= Hover.UpgradeCost;
			Lines.Add({ FString::Printf(TEXT("[E] UPGRADE  -  $%d"), Hover.UpgradeCost), bAffordable ? Emerald() : Crimson() });
		}
		else
		{
			Lines.Add({ TEXT("MAX LEVEL"), TextMuted() });
		}

		if (Hover.bNeedsRepair)
		{
			const int32 RepairCost = Hover.RepairCost > 0 ? Hover.RepairCost : DeadfallConfig::DefenseRepairCost;
			Lines.Add({ FString::Printf(TEXT("[H] REPAIR  -  $%d"), RepairCost), Credits >= RepairCost ? Amber() : Crimson() });
		}

		Lines.Add({ FString::Printf(TEXT("[V] SELL  +$%d"), Hover.SellRefund), TextPrimary() });
		break;
	}

	case EDeadfallHoverKind::PowerCore:
	{
		Title = TEXT("EVACUATION POWER CORE");
		Subtitle = Hover.DefenseLevel > 0 ? FString::Printf(TEXT("SHIELD LV.%d"), Hover.DefenseLevel) : FString();
		Accent = Cyan();
		HpRatio = Hover.MaxHp > 0.f ? FMath::Clamp(Hover.Hp / Hover.MaxHp, 0.f, 1.f) : -1.f;

		if (Hover.bCanUpgrade)
		{
			const int32 UpgradeCost = Hover.UpgradeCost > 0 ? Hover.UpgradeCost : DeadfallConfig::CoreUpgradeCost;
			Lines.Add({ FString::Printf(TEXT("[E] UPGRADE SHIELD  -  $%d"), UpgradeCost), Credits >= UpgradeCost ? Emerald() : Crimson() });
		}
		else
		{
			Lines.Add({ TEXT("SHIELD AT MAX LEVEL"), TextMuted() });
		}

		if (Hover.bNeedsRepair)
		{
			const int32 RepairCost = Hover.RepairCost > 0 ? Hover.RepairCost : DeadfallConfig::CoreRepairCost;
			Lines.Add({ FString::Printf(TEXT("[H] REPAIR  -  $%d"), RepairCost), Credits >= RepairCost ? Amber() : Crimson() });
		}
		break;
	}

	case EDeadfallHoverKind::Armory:
	{
		Title = TEXT("FIELD ARMORY");
		Subtitle = TEXT("WEAPONS  //  AMMO  //  ARMOR  //  MEDKITS");
		Accent = Amber();
		Lines.Add({ TEXT("[E] ARMORY"), Amber() });
		break;
	}

	default:
		return;
	}

	// --- Layout ----------------------------------------------------------------------------------
	const float PanelW = 440.f * Scale;
	const float Pad = 14.f * Scale;
	const float TitlePx = 19.f * Scale;
	const float SubPx = 13.f * Scale;
	const float LinePx = 17.f * Scale;
	const float LineH = 24.f * Scale;
	const bool bHasBar = HpRatio >= 0.f;

	float PanelH = Pad + TitlePx + 4.f * Scale;
	if (!Subtitle.IsEmpty())
	{
		PanelH += SubPx + 4.f * Scale;
	}
	if (bHasBar)
	{
		PanelH += 14.f * Scale;
	}
	PanelH += 6.f * Scale + LineH * static_cast<float>(Lines.Num()) + Pad * 0.5f;

	const float PanelX = Canvas->ClipX * 0.5f - PanelW * 0.5f;
	const float PanelY = Canvas->ClipY * 0.70f;
	const float CenterX = Canvas->ClipX * 0.5f;

	DrawRectFilled(PanelX, PanelY, PanelW, PanelH, Ink(0.70f));
	DrawRectOutline(PanelX, PanelY, PanelW, PanelH, DeadfallOverlayStyle::Line(0.85f), 1.f);
	DrawRectFilled(PanelX, PanelY, PanelW, FMath::Max(2.f, 2.f * Scale), Accent);

	float Y = PanelY + Pad;
	Txt(Title, CenterX, Y, TitlePx, TextPrimary(), EHudTextAlign::Center);
	Y += TitlePx + 4.f * Scale;

	if (!Subtitle.IsEmpty())
	{
		Txt(Subtitle, CenterX, Y, SubPx, TextMuted(), EHudTextAlign::Center);
		Y += SubPx + 4.f * Scale;
	}

	if (bHasBar)
	{
		const float BarW = PanelW - 2.f * Pad;
		DrawProgressBar(PanelX + Pad, Y + 3.f * Scale, BarW, 7.f * Scale, HpRatio, DeadfallHudPrivate::HealthColor(HpRatio), Ink(0.75f), DeadfallOverlayStyle::Line());
		Y += 14.f * Scale;
	}

	Y += 6.f * Scale;
	for (const FPromptLine& PromptLine : Lines)
	{
		Txt(PromptLine.Text, CenterX, Y + (LineH - LinePx) * 0.5f, LinePx, PromptLine.Color, EHudTextAlign::Center);
		Y += LineH;
	}
}

// ---------------------------------------------------------------------------------------------
// Bottom-left: vitals
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::DrawBottomLeftVitals(const ADeadfallCharacter* Player, float Scale)
{
	using namespace DeadfallOverlayStyle;
	DEADFALL_HUD_DECLARE_TXT();

	if (!Player)
	{
		return;
	}

	const float Time = DeadfallHudPrivate::RealTime(GetWorld());
	const float W = 350.f * Scale;
	const float H = 152.f * Scale;
	const float X = 24.f * Scale;
	const float Y = Canvas->ClipY - 24.f * Scale - H;
	const float Pad = 14.f * Scale;

	const float HealthRatio = Player->MaxHealth > 0.f ? FMath::Clamp(Player->Health / Player->MaxHealth, 0.f, 1.f) : 0.f;
	const float ArmorRatio = Player->MaxArmor > 0.f ? FMath::Clamp(Player->Armor / Player->MaxArmor, 0.f, 1.f) : 0.f;
	const float StaminaRatio = Player->MaxStamina > 0.f ? FMath::Clamp(Player->Stamina / Player->MaxStamina, 0.f, 1.f) : 0.f;

	FLinearColor HealthFill = DeadfallHudPrivate::HealthColor(HealthRatio);
	if (HealthRatio <= 0.25f)
	{
		HealthFill.A = 0.65f + 0.35f * DeadfallHudPrivate::Pulse(Time, 7.f);
	}

	DrawRectFilled(X, Y, W, H, Ink(0.62f));
	DrawRectFilled(X, Y, 3.f * Scale, H, HealthFill);

	const float LabelPx = 13.f * Scale;
	const float LabelX = X + Pad;
	const float BarX = X + Pad + 76.f * Scale;
	const float ValueW = 46.f * Scale;
	const float BarW = W - Pad - (BarX - X) - ValueW;
	const float ValueRight = X + W - Pad;

	// Health.
	float RowY = Y + 14.f * Scale;
	float BarH = 16.f * Scale;
	Txt(TEXT("HEALTH"), LabelX, RowY + (BarH - LabelPx) * 0.5f, LabelPx, TextMuted());
	DrawProgressBar(BarX, RowY, BarW, BarH, HealthRatio, HealthFill, Ink(0.75f), DeadfallOverlayStyle::Line());
	Txt(FString::Printf(TEXT("%d"), FMath::Max(0, FMath::CeilToInt(Player->Health))), ValueRight, RowY + (BarH - 17.f * Scale) * 0.5f, 17.f * Scale, TextPrimary(), EHudTextAlign::Right);

	// Armor.
	RowY += 26.f * Scale;
	BarH = 12.f * Scale;
	Txt(TEXT("ARMOR"), LabelX, RowY + (BarH - LabelPx) * 0.5f, LabelPx, TextMuted());
	DrawProgressBar(BarX, RowY, BarW, BarH, ArmorRatio, Cyan(), Ink(0.75f), DeadfallOverlayStyle::Line());
	Txt(FString::Printf(TEXT("%d"), FMath::Max(0, FMath::CeilToInt(Player->Armor))), ValueRight, RowY + (BarH - 15.f * Scale) * 0.5f, 15.f * Scale,
		Player->Armor > 0.f ? Cyan() : TextMuted(), EHudTextAlign::Right);

	// Stamina.
	RowY += 22.f * Scale;
	BarH = 8.f * Scale;
	Txt(TEXT("STAMINA"), LabelX, RowY + (BarH - LabelPx) * 0.5f, LabelPx, TextMuted());
	DrawProgressBar(BarX, RowY, BarW + ValueW, BarH, StaminaRatio, StaminaRatio > 0.2f ? TextPrimary(0.85f) : Amber(), Ink(0.75f), DeadfallOverlayStyle::Line());

	// Frags.
	RowY += 22.f * Scale;
	const float PipSize = 14.f * Scale;
	Txt(TEXT("FRAG [G]"), LabelX, RowY + (PipSize - LabelPx) * 0.5f, LabelPx, TextMuted());

	const int32 MaxPips = FMath::Clamp(Player->MaxFrags, 0, 8);
	for (int32 Pip = 0; Pip < MaxPips; ++Pip)
	{
		const float PipX = BarX + static_cast<float>(Pip) * (PipSize + 5.f * Scale);
		if (Pip < Player->FragCount)
		{
			DrawRectFilled(PipX, RowY, PipSize, PipSize, Amber());
		}
		else
		{
			DrawRectFilled(PipX, RowY, PipSize, PipSize, Ink(0.75f));
			DrawRectOutline(PipX, RowY, PipSize, PipSize, DeadfallOverlayStyle::Line(), 1.f);
		}
	}
	Txt(FString::Printf(TEXT("x%d"), FMath::Max(0, Player->FragCount)), ValueRight, RowY + (PipSize - 15.f * Scale) * 0.5f, 15.f * Scale,
		Player->FragCount > 0 ? Amber() : TextMuted(), EHudTextAlign::Right);

	// Status pills.
	RowY += 24.f * Scale;
	const float PillH = 24.f * Scale;
	const float PillGap = 8.f * Scale;
	const float PillW = (W - 2.f * Pad - PillGap) * 0.5f;
	const float PillPx = 13.f * Scale;

	auto Pill = [&](float PillX, const FString& Label, bool bActive, const FLinearColor& ActiveColor)
	{
		const FLinearColor Color = bActive ? ActiveColor : TextMuted();
		DrawRectFilled(PillX, RowY, PillW, PillH, bActive ? ActiveColor.CopyWithNewOpacity(0.16f) : Steel(0.70f));
		DrawRectOutline(PillX, RowY, PillW, PillH, Color.CopyWithNewOpacity(bActive ? 0.80f : 0.35f), 1.f);
		Txt(Label, PillX + PillW * 0.5f, RowY + (PillH - PillPx) * 0.5f, PillPx, Color, EHudTextAlign::Center);
	};

	Pill(X + Pad, Player->bFlashlightOn ? TEXT("[F] LIGHT ON") : TEXT("[F] LIGHT OFF"), Player->bFlashlightOn, Amber());
	Pill(X + Pad + PillW + PillGap, Player->bBodycamMode ? TEXT("[B] BODYCAM") : TEXT("[B] CINEMA"), Player->bBodycamMode, Crimson());
}

// ---------------------------------------------------------------------------------------------
// Bottom-right: weapon, ammo, slots, blueprint
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::DrawBottomRightLoadout(const ADeadfallGameMode& GM, const ADeadfallCharacter* Player, float Scale)
{
	using namespace DeadfallOverlayStyle;
	DEADFALL_HUD_DECLARE_TXT();

	if (!Player)
	{
		return;
	}

	const float Time = DeadfallHudPrivate::RealTime(GetWorld());
	const float W = 390.f * Scale;
	const float H = 182.f * Scale;
	const float X = Canvas->ClipX - 24.f * Scale - W;
	const float Y = Canvas->ClipY - 24.f * Scale - H;
	const float Pad = 14.f * Scale;
	const float Right = X + W - Pad;

	DrawRectFilled(X, Y, W, H, Ink(0.62f));
	DrawRectFilled(X + W - 3.f * Scale, Y, 3.f * Scale, H, Amber());

	// --- Weapon in hand --------------------------------------------------------------------------
	const FDeadfallWeaponConfig& Weapon = Player->GetCurrentWeaponConfig();
	const int32 Mag = FMath::Max(0, Player->GetAmmoInMag());
	const int32 Reserve = FMath::Max(0, Player->GetAmmoReserve());

	Txt(Weapon.Name.ToString(), X + Pad, Y + 10.f * Scale, 32.f * Scale, TextPrimary());
	Txt(FString::Printf(TEXT("%s  //  %s"), *Weapon.Category.ToString(), Weapon.bFullAuto ? TEXT("AUTO") : TEXT("SEMI")),
		X + Pad, Y + 48.f * Scale, 13.f * Scale, TextMuted());

	if (Player->bIsReloading)
	{
		Txt(TEXT("RELOADING"), X + Pad, Y + 68.f * Scale, 14.f * Scale, Amber(0.6f + 0.4f * DeadfallHudPrivate::Pulse(Time, 8.f)));
	}

	const bool bLowMag = Weapon.MagSize > 0 && Mag * 4 <= Weapon.MagSize;
	FLinearColor MagColor = TextPrimary();
	if (Mag <= 0)
	{
		MagColor = Crimson(0.6f + 0.4f * DeadfallHudPrivate::Pulse(Time, 8.f));
	}
	else if (bLowMag)
	{
		MagColor = Amber();
	}

	const FVector2D ReserveSize = Txt(FString::Printf(TEXT("/ %d"), Reserve), Right, Y + 46.f * Scale, 26.f * Scale,
		Reserve > 0 ? TextMuted() : Crimson(), EHudTextAlign::Right);
	Txt(FString::Printf(TEXT("%d"), Mag), Right - static_cast<float>(ReserveSize.X) - 10.f * Scale, Y + 20.f * Scale, 56.f * Scale, MagColor, EHudTextAlign::Right);

	// --- Weapon slots ----------------------------------------------------------------------------
	const TArray<FDeadfallWeaponConfig>& Weapons = DeadfallConfig::GetWeaponConfigs();
	const int32 NumSlots = Weapons.Num();
	if (NumSlots > 0)
	{
		const float StripY = Y + 96.f * Scale;
		const float SlotGap = 4.f * Scale;
		const float SlotH = 40.f * Scale;
		const float SlotW = (W - 2.f * Pad - SlotGap * static_cast<float>(NumSlots - 1)) / static_cast<float>(NumSlots);

		for (int32 Index = 0; Index < NumSlots; ++Index)
		{
			const FDeadfallWeaponConfig& Slot = Weapons[Index];
			const float SlotX = X + Pad + static_cast<float>(Index) * (SlotW + SlotGap);
			const bool bOwned = Player->IsWeaponOwned(Slot.Id);
			const bool bEquipped = Slot.Id == Player->CurrentWeaponId;

			FLinearColor Back = Steel(0.75f);
			FLinearColor Border = DeadfallOverlayStyle::Line(0.80f);
			FLinearColor NameColor = TextPrimary();
			if (bEquipped)
			{
				Back = Amber(0.20f);
				Border = Amber();
				NameColor = Amber();
			}
			else if (!bOwned)
			{
				Back = Ink(0.55f);
				Border = DeadfallOverlayStyle::Line(0.40f);
				NameColor = TextMuted(0.45f);
			}

			DrawRectFilled(SlotX, StripY, SlotW, SlotH, Back);
			DrawRectOutline(SlotX, StripY, SlotW, SlotH, Border, bEquipped ? FMath::Max(1.f, 2.f * Scale) : 1.f);

			Txt(FString::Printf(TEXT("%d"), Slot.Slot), SlotX + 5.f * Scale, StripY + 3.f * Scale, 12.f * Scale, bEquipped ? Amber() : TextMuted(bOwned ? 1.f : 0.45f));
			Txt(Slot.Name.ToString(), SlotX + SlotW * 0.5f, StripY + 19.f * Scale, 14.f * Scale, NameColor, EHudTextAlign::Center);
		}
	}

	// --- Selected blueprint ----------------------------------------------------------------------
	const FDeadfallDefenseConfig& Blueprint = DeadfallConfig::GetDefenseConfig(GM.GetSelectedBlueprint());
	const float ChipY = Y + 146.f * Scale;
	const float ChipH = 24.f * Scale;
	const float ChipW = W - 2.f * Pad;
	const float ChipPx = 14.f * Scale;
	const float ChipTextY = ChipY + (ChipH - ChipPx) * 0.5f;
	const bool bAffordable = GM.GetCredits() >= Blueprint.Price;

	DrawRectFilled(X + Pad, ChipY, ChipW, ChipH, Steel(0.75f));
	DrawRectFilled(X + Pad, ChipY, 5.f * Scale, ChipH, Blueprint.AccentColor);

	const FVector2D HintSize = Txt(TEXT("[X] BLUEPRINT"), X + Pad + 13.f * Scale, ChipTextY, ChipPx, TextMuted());
	Txt(Blueprint.ShortName.ToString(), X + Pad + 13.f * Scale + static_cast<float>(HintSize.X) + 10.f * Scale, ChipTextY, ChipPx, TextPrimary());
	Txt(FString::Printf(TEXT("$%d"), Blueprint.Price), X + Pad + ChipW - 8.f * Scale, ChipTextY, ChipPx, bAffordable ? Amber() : Crimson(), EHudTextAlign::Right);
}

// ---------------------------------------------------------------------------------------------
// Game over
// ---------------------------------------------------------------------------------------------

void ADeadfallHUD::DrawGameOverScreen(const ADeadfallGameMode& GM, float Scale)
{
	using namespace DeadfallOverlayStyle;
	DEADFALL_HUD_DECLARE_TXT();

	const float Time = DeadfallHudPrivate::RealTime(GetWorld());
	const float ScreenW = Canvas->ClipX;
	const float ScreenH = Canvas->ClipY;
	const float CenterX = ScreenW * 0.5f;

	// Dim plus a crimson frame.
	DrawRectFilled(0.f, 0.f, ScreenW, ScreenH, Ink(0.84f));

	const int32 Steps = 12;
	const float Band = FMath::Max(2.f, ScreenH * 0.16f / static_cast<float>(Steps));
	for (int32 Step = 0; Step < Steps; ++Step)
	{
		const float Falloff = 1.f - static_cast<float>(Step) / static_cast<float>(Steps);
		const float Inset = Band * static_cast<float>(Step);
		DrawRectOutline(Inset, Inset, ScreenW - 2.f * Inset, ScreenH - 2.f * Inset, Crimson(0.30f * Falloff * Falloff), Band);
	}

	// Title.
	float Y = ScreenH * 0.16f;
	Txt(TEXT("QUARANTINE SECTOR 07"), CenterX, Y, 18.f * Scale, TextMuted(), EHudTextAlign::Center);
	Y += 30.f * Scale;

	Txt(TEXT("MISSION FAILED"), CenterX, Y, 92.f * Scale, Crimson(), EHudTextAlign::Center);
	Y += 108.f * Scale;

	const FString Reason = GM.GetGameOverReason();
	if (!Reason.IsEmpty())
	{
		Txt(Reason, CenterX, Y, 24.f * Scale, TextPrimary(), EHudTextAlign::Center);
	}
	Y += 52.f * Scale;

	// Run summary.
	struct FStatRow
	{
		const TCHAR* Label;
		FString Value;
		FLinearColor Color;
	};

	const FStatRow Rows[] =
	{
		{ TEXT("WAVE REACHED"), FString::Printf(TEXT("%d"), GM.GetCurrentWave()), TextPrimary() },
		{ TEXT("INFECTED KILLED"), FString::Printf(TEXT("%d"), GM.GetTotalKills()), TextPrimary() },
		{ TEXT("HEADSHOTS"), FString::Printf(TEXT("%d"), GM.GetTotalHeadshots()), Amber() },
		{ TEXT("ACCURACY"), FString::Printf(TEXT("%.1f%%"), FMath::Clamp(GM.GetAccuracy(), 0.f, 100.f)), TextPrimary() },
		{ TEXT("FINAL SCORE"), FString::Printf(TEXT("%d"), GM.GetScore()), Cyan() }
	};

	const float TableW = 520.f * Scale;
	const float RowH = 42.f * Scale;
	const float TableX = CenterX - TableW * 0.5f;
	const float TableH = RowH * static_cast<float>(UE_ARRAY_COUNT(Rows)) + 16.f * Scale;

	DrawRectFilled(TableX, Y, TableW, TableH, Steel(0.80f));
	DrawRectOutline(TableX, Y, TableW, TableH, DeadfallOverlayStyle::Line(), 1.f);
	DrawRectFilled(TableX, Y, TableW, FMath::Max(2.f, 2.f * Scale), Crimson());

	float RowY = Y + 8.f * Scale;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Rows); ++Index)
	{
		const FStatRow& Row = Rows[Index];
		if (Index > 0)
		{
			DrawRectFilled(TableX + 18.f * Scale, RowY, TableW - 36.f * Scale, 1.f, DeadfallOverlayStyle::Line(0.70f));
		}

		Txt(Row.Label, TableX + 22.f * Scale, RowY + (RowH - 16.f * Scale) * 0.5f, 16.f * Scale, TextMuted());
		Txt(Row.Value, TableX + TableW - 22.f * Scale, RowY + (RowH - 26.f * Scale) * 0.5f, 26.f * Scale, Row.Color, EHudTextAlign::Right);
		RowY += RowH;
	}

	Y += TableH + 44.f * Scale;

	// Restart prompt.
	const float PromptPulse = DeadfallHudPrivate::Pulse(Time, 4.f);
	const float PromptW = 300.f * Scale;
	const float PromptH = 50.f * Scale;
	const float PromptX = CenterX - PromptW * 0.5f;

	DrawRectFilled(PromptX, Y, PromptW, PromptH, Amber(0.10f + 0.10f * PromptPulse));
	DrawRectOutline(PromptX, Y, PromptW, PromptH, Amber(0.55f + 0.45f * PromptPulse), FMath::Max(1.f, Scale));
	Txt(TEXT("[R] RESTART"), CenterX, Y + (PromptH - 26.f * Scale) * 0.5f, 26.f * Scale, Amber(0.75f + 0.25f * PromptPulse), EHudTextAlign::Center);
}

#undef DEADFALL_HUD_DECLARE_TXT
