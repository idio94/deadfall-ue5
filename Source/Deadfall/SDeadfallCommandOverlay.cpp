// DEADFALL - Quarantine Sector 07
// SDeadfallCommandOverlay - the full-screen tactical command menu (pure Slate, no UObject).
//
// The widget tree is built exactly once, in Construct. Tick only polls the game into the Last*
// snapshot and re-derives the display cache when something changed. No widget is ever recreated.

#include "SDeadfallCommandOverlay.h"

#include "DeadfallGameMode.h"
#include "DeadfallCharacter.h"
#include "DeadfallPowerCore.h"
#include "DeadfallBuildPad.h"
#include "DeadfallDefense.h"

#include "Engine/World.h"
#include "Framework/SlateDelegates.h"
#include "GameFramework/PlayerController.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/Visibility.h"
#include "Styling/CoreStyle.h"
#include "Types/SlateEnums.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

// ---------------------------------------------------------------------------------------------
// File-local helpers
// ---------------------------------------------------------------------------------------------

namespace DeadfallOverlayLocal
{
	static TAttribute<FText> FixedText(const FText& Text)
	{
		return TAttribute<FText>(Text);
	}

	static TAttribute<FSlateColor> FixedColor(const FLinearColor& Color)
	{
		return TAttribute<FSlateColor>(FSlateColor(Color));
	}

	static FText Str(const FString& String)
	{
		return FText::FromString(String);
	}

	static FText CreditsText(int32 Amount)
	{
		return FText::FromString(FString::Printf(TEXT("%d CR"), Amount));
	}

	static FText NeedText(int32 Missing)
	{
		return FText::FromString(FString::Printf(TEXT("NEED %d CR"), FMath::Max(0, Missing)));
	}

	static FString ClockString(int32 TotalSeconds)
	{
		const int32 Safe = FMath::Max(0, TotalSeconds);
		return FString::Printf(TEXT("%d:%02d"), Safe / 60, Safe % 60);
	}

	/** Thin vertical strip of a fixed width, tinted by an owned brush. */
	static TSharedRef<SWidget> VerticalStrip(const TAttribute<const FSlateBrush*>& Brush, float Width)
	{
		return SNew(SBox)
			.WidthOverride(Width)
			[
				SNew(SImage)
				.Image(Brush)
			];
	}

	/** Thin horizontal strip of a fixed height, tinted by an owned brush. */
	static TSharedRef<SWidget> HorizontalStrip(const TAttribute<const FSlateBrush*>& Brush, float Height)
	{
		return SNew(SBox)
			.HeightOverride(Height)
			[
				SNew(SImage)
				.Image(Brush)
			];
	}

	/** Small flat command button with a bound label. Never takes keyboard focus. */
	static TSharedRef<SWidget> MakeActionButton(
		const FButtonStyle* Style,
		const FSlateFontInfo& Font,
		const TAttribute<FText>& Label,
		const TAttribute<bool>& bEnabled,
		const FOnClicked& OnClicked)
	{
		return SNew(SButton)
			.ButtonStyle(Style)
			.IsFocusable(false)
			.ContentPadding(FMargin(10.f, 7.f))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.IsEnabled(bEnabled)
			.OnClicked(OnClicked)
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(Font)
				.Justification(ETextJustify::Center)
				.ColorAndOpacity(FSlateColor(DeadfallOverlayStyle::TextPrimary()))
			];
	}
}

// ---------------------------------------------------------------------------------------------
// Construct / refresh / tick
// ---------------------------------------------------------------------------------------------

void SDeadfallCommandOverlay::Construct(const FArguments& InArgs)
{
	GameMode = InArgs._GameMode;

	SetCanTick(true);

	// Prime the snapshot and the display cache before any bound attribute can be read.
	RefreshView();

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(&BackdropBrush)
		.Padding(FMargin(48.f, 36.f))
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.OnMouseButtonDown(this, &SDeadfallCommandOverlay::HandleBackdropMouseDown)
		[
			SNew(SBorder)
			.BorderImage(&PanelBrush)
			.Padding(FMargin(0.f))
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					BuildHeader()
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					DeadfallOverlayLocal::HorizontalStrip(&CyanBrush, 2.f)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					BuildTabBar()
				]

				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SWidgetSwitcher)
					.WidgetIndex_Lambda([this]() { return FMath::Clamp(LastTab, TabWeapons, TabDefenses); })

					+ SWidgetSwitcher::Slot()
					[
						BuildWeaponsTab()
					]

					+ SWidgetSwitcher::Slot()
					[
						BuildDefensesTab()
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					DeadfallOverlayLocal::HorizontalStrip(&LineBrush, 1.f)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					BuildFooter()
				]
			]
		]
	];
}

void SDeadfallCommandOverlay::RefreshView()
{
	CaptureState();
	RebuildViewCache();
}

FReply SDeadfallCommandOverlay::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	if (Key == EKeys::Tab || Key == EKeys::Escape)
	{
		CloseMenu();
		return FReply::Handled();
	}

	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

void SDeadfallCommandOverlay::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (InCurrentTime < NextRefreshTime)
	{
		return;
	}

	NextRefreshTime = InCurrentTime + RefreshIntervalSeconds;

	if (CaptureState())
	{
		RefreshView();
	}
}

// ---------------------------------------------------------------------------------------------
// Layout builders
// ---------------------------------------------------------------------------------------------

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildHeader()
{
	using namespace DeadfallOverlayLocal;

	return SNew(SBorder)
		.BorderImage(&HeaderBrush)
		.Padding(FMargin(20.f, 12.f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					MakeLabel(FixedText(INVTEXT("DEADFALL // TACTICAL COMMAND")), 20, FixedColor(DeadfallOverlayStyle::Cyan()), true)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 2.f, 0.f, 0.f))
				[
					MakeLabel(FixedText(INVTEXT("QUARANTINE SECTOR 07")), 10, FixedColor(DeadfallOverlayStyle::TextMuted()))
				]
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SSpacer)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, 32.f, 0.f))
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Right)
				[
					MakeLabel(
						TAttribute<FText>::CreateLambda([this]() { return HeaderView.Wave; }),
						16,
						FixedColor(DeadfallOverlayStyle::TextPrimary()),
						true)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Right)
				.Padding(FMargin(0.f, 2.f, 0.f, 0.f))
				[
					MakeLabel(
						TAttribute<FText>::CreateLambda([this]() { return HeaderView.Phase; }),
						11,
						TAttribute<FSlateColor>::CreateLambda([this]() { return FSlateColor(GetAccentColor(HeaderView.PhaseAccent)); }),
						true)
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, 28.f, 0.f))
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Right)
				[
					MakeLabel(FixedText(INVTEXT("SUPPLY CREDITS")), 10, FixedColor(DeadfallOverlayStyle::TextMuted()))
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Right)
				[
					MakeLabel(
						TAttribute<FText>::CreateLambda([this]() { return HeaderView.Credits; }),
						20,
						FixedColor(DeadfallOverlayStyle::Amber()),
						true)
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(&TabButtonStyle)
				.IsFocusable(false)
				.ContentPadding(FMargin(14.f, 8.f))
				.OnClicked(this, &SDeadfallCommandOverlay::OnCloseClicked)
				[
					MakeLabel(FixedText(INVTEXT("CLOSE  [TAB]")), 11, FixedColor(DeadfallOverlayStyle::TextMuted()), true)
				]
			]
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildTabBar()
{
	return SNew(SBorder)
		.BorderImage(&InsetBrush)
		.Padding(FMargin(12.f, 0.f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				BuildTabButton(TabWeapons, INVTEXT("WEAPONS & GEAR"))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				BuildTabButton(TabDefenses, INVTEXT("DEFENSES & CORE"))
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SSpacer)
			]
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildTabButton(int32 TabIndex, const FText& Label)
{
	using namespace DeadfallOverlayLocal;

	return SNew(SButton)
		.ButtonStyle(&TabButtonStyle)
		.IsFocusable(false)
		.ContentPadding(FMargin(0.f))
		.OnClicked(this, &SDeadfallCommandOverlay::OnTabClicked, TabIndex)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FMargin(22.f, 10.f, 22.f, 8.f))
			[
				MakeLabel(
					FixedText(Label),
					13,
					TAttribute<FSlateColor>::CreateLambda([this, TabIndex]()
					{
						return FSlateColor(LastTab == TabIndex ? DeadfallOverlayStyle::Cyan() : DeadfallOverlayStyle::TextMuted());
					}),
					true)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				HorizontalStrip(
					TAttribute<const FSlateBrush*>::CreateLambda([this, TabIndex]() -> const FSlateBrush*
					{
						return LastTab == TabIndex ? static_cast<const FSlateBrush*>(&CyanBrush) : static_cast<const FSlateBrush*>(&LineBrush);
					}),
					3.f)
			]
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildWeaponsTab()
{
	return SNew(SScrollBox)

		+ SScrollBox::Slot()
		.Padding(FMargin(20.f, 14.f, 20.f, 6.f))
		[
			MakeSectionTitle(INVTEXT("ARSENAL"), EAccent::Amber)
		]

		+ SScrollBox::Slot()
		.Padding(FMargin(14.f, 0.f))
		[
			BuildWeaponGrid()
		]

		+ SScrollBox::Slot()
		.Padding(FMargin(20.f, 14.f, 20.f, 6.f))
		[
			MakeSectionTitle(INVTEXT("ARMORY SUPPLIES"), EAccent::Emerald)
		]

		+ SScrollBox::Slot()
		.Padding(FMargin(14.f, 0.f, 14.f, 14.f))
		[
			BuildSupplyRow()
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildWeaponGrid()
{
	TSharedRef<SUniformGridPanel> Grid = SNew(SUniformGridPanel)
		.SlotPadding(FMargin(6.f));

	const TArray<FDeadfallWeaponConfig>& Weapons = DeadfallConfig::GetWeaponConfigs();
	const int32 Count = FMath::Min(Weapons.Num(), NumWeapons);

	for (int32 Index = 0; Index < Count; ++Index)
	{
		Grid->AddSlot(Index % WeaponGridColumns, Index / WeaponGridColumns)
		[
			BuildWeaponCard(Weapons[Index])
		];
	}

	return Grid;
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildWeaponCard(const FDeadfallWeaponConfig& Config)
{
	using namespace DeadfallOverlayLocal;

	const int32 Index = FMath::Clamp(static_cast<int32>(Config.Id), 0, NumWeapons - 1);
	const EDeadfallWeaponId WeaponId = Config.Id;

	const float TotalDamage = Config.Damage * static_cast<float>(FMath::Max(1, Config.Pellets));
	const FText DamageText = Config.Pellets > 1
		? Str(FString::Printf(TEXT("%d (%d pellets)"), FMath::RoundToInt(TotalDamage), Config.Pellets))
		: Str(FString::Printf(TEXT("%d"), FMath::RoundToInt(TotalDamage)));

	return SNew(SButton)
		.ButtonStyle(&CardButtonStyle)
		.IsFocusable(false)
		.ContentPadding(FMargin(0.f))
		.IsEnabled_Lambda([this, Index]() { return WeaponViews[Index].bEnabled; })
		.OnClicked(this, &SDeadfallCommandOverlay::OnWeaponClicked, WeaponId)
		[
			SNew(SOverlay)

			+ SOverlay::Slot()
			[
				SNew(SBorder)
				.Padding(FMargin(0.f))
				.BorderImage_Lambda([this, Index]() -> const FSlateBrush* { return GetAccentTintBrush(WeaponViews[Index].Accent); })
				.Visibility_Lambda([this, Index]()
				{
					return WeaponViews[Index].bHighlighted ? EVisibility::HitTestInvisible : EVisibility::Hidden;
				})
			]

			+ SOverlay::Slot()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					VerticalStrip(
						TAttribute<const FSlateBrush*>::CreateLambda([this, Index]() -> const FSlateBrush* { return GetAccentBrush(WeaponViews[Index].Accent); }),
						4.f)
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.Padding(FMargin(12.f, 10.f))
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)

						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
						[
							MakeLabel(FixedText(Str(FString::Printf(TEXT("[%d]"), Config.Slot))), 11, FixedColor(DeadfallOverlayStyle::TextMuted()), true)
						]

						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							MakeLabel(FixedText(Config.Name), 16, FixedColor(DeadfallOverlayStyle::TextPrimary()), true)
						]

						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						[
							SNew(SSpacer)
						]

						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							MakeLabel(
								TAttribute<FText>::CreateLambda([this, Index]() { return WeaponViews[Index].Status; }),
								12,
								TAttribute<FSlateColor>::CreateLambda([this, Index]() { return FSlateColor(GetAccentColor(WeaponViews[Index].Accent)); }),
								true)
						]
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(0.f, 2.f, 0.f, 0.f))
					[
						MakeLabel(
							FixedText(Str(FString::Printf(TEXT("%s  -  %s"), *Config.Category.ToString(), Config.bFullAuto ? TEXT("FULL AUTO") : TEXT("SEMI AUTO")))),
							10,
							FixedColor(DeadfallOverlayStyle::TextMuted()))
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(0.f, 6.f, 0.f, 6.f))
					[
						SNew(STextBlock)
						.Text(Config.Description)
						.Font(MakeFont(10))
						.AutoWrapText(true)
						.ColorAndOpacity(FSlateColor(DeadfallOverlayStyle::TextMuted()))
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBorder)
						.BorderImage(&InsetBrush)
						.Padding(FMargin(8.f, 6.f))
						[
							SNew(SVerticalBox)

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("DAMAGE"), DamageText)
							]

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("FIRE RATE"), Str(FString::Printf(TEXT("%d RPM"), FMath::RoundToInt(Config.RPM))))
							]

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("MAG / RESERVE"), Str(FString::Printf(TEXT("%d / %d"), Config.MagSize, Config.ReserveStart)))
							]

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("RANGE"), Str(FString::Printf(TEXT("%d m"), FMath::RoundToInt(Config.RangeCm / 100.f))))
							]

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("HEADSHOT"), Str(FString::Printf(TEXT("x%.1f"), Config.HeadshotMult)))
							]

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("RELOAD"), Str(FString::Printf(TEXT("%.1f s"), Config.ReloadTime)))
							]
						]
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Right)
					.Padding(FMargin(0.f, 8.f, 0.f, 0.f))
					[
						MakeLabel(
							TAttribute<FText>::CreateLambda([this, Index]() { return WeaponViews[Index].Action; }),
							12,
							TAttribute<FSlateColor>::CreateLambda([this, Index]() { return FSlateColor(GetAccentColor(WeaponViews[Index].Accent)); }),
							true)
					]
				]
			]
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildSupplyRow()
{
	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);

	for (int32 Index = 0; Index < NumSupplies; ++Index)
	{
		Row->AddSlot()
		.FillWidth(1.f)
		.Padding(FMargin(6.f))
		[
			BuildSupplyCard(static_cast<ESupply>(Index))
		];
	}

	return Row;
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildSupplyCard(ESupply Supply)
{
	using namespace DeadfallOverlayLocal;

	const int32 Index = FMath::Clamp(static_cast<int32>(Supply), 0, NumSupplies - 1);

	return SNew(SButton)
		.ButtonStyle(&CardButtonStyle)
		.IsFocusable(false)
		.ContentPadding(FMargin(0.f))
		.IsEnabled_Lambda([this, Index]() { return SupplyViews[Index].bEnabled; })
		.OnClicked(this, &SDeadfallCommandOverlay::OnSupplyClicked, Supply)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				VerticalStrip(
					TAttribute<const FSlateBrush*>::CreateLambda([this, Index]() -> const FSlateBrush* { return GetAccentBrush(SupplyViews[Index].Accent); }),
					4.f)
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.Padding(FMargin(12.f, 10.f))
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						MakeLabel(FixedText(GetSupplyName(Supply)), 14, FixedColor(DeadfallOverlayStyle::TextPrimary()), true)
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SNew(SSpacer)
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						MakeLabel(
							TAttribute<FText>::CreateLambda([this, Index]() { return SupplyViews[Index].Status; }),
							12,
							TAttribute<FSlateColor>::CreateLambda([this, Index]() { return FSlateColor(GetAccentColor(SupplyViews[Index].Accent)); }),
							true)
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 5.f, 0.f, 5.f))
				[
					SNew(STextBlock)
					.Text(GetSupplyDescription(Supply))
					.Font(MakeFont(10))
					.AutoWrapText(true)
					.ColorAndOpacity(FSlateColor(DeadfallOverlayStyle::TextMuted()))
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						MakeLabel(
							TAttribute<FText>::CreateLambda([this, Index]() { return SupplyViews[Index].Detail; }),
							10,
							FixedColor(DeadfallOverlayStyle::TextPrimary()))
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SNew(SSpacer)
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						MakeLabel(
							TAttribute<FText>::CreateLambda([this, Index]() { return SupplyViews[Index].Action; }),
							12,
							TAttribute<FSlateColor>::CreateLambda([this, Index]() { return FSlateColor(GetAccentColor(SupplyViews[Index].Accent)); }),
							true)
					]
				]
			]
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildDefensesTab()
{
	return SNew(SScrollBox)

		+ SScrollBox::Slot()
		.Padding(FMargin(20.f, 14.f, 20.f, 6.f))
		[
			MakeSectionTitle(INVTEXT("EVACUATION POWER CORE"), EAccent::Cyan)
		]

		+ SScrollBox::Slot()
		.Padding(FMargin(20.f, 0.f))
		[
			BuildCoreControlStrip()
		]

		+ SScrollBox::Slot()
		.Padding(FMargin(20.f, 14.f, 20.f, 6.f))
		[
			MakeSectionTitle(INVTEXT("BLUEPRINTS"), EAccent::Amber)
		]

		+ SScrollBox::Slot()
		.Padding(FMargin(14.f, 0.f))
		[
			BuildBlueprintRow()
		]

		+ SScrollBox::Slot()
		.Padding(FMargin(20.f, 14.f, 20.f, 6.f))
		[
			MakeSectionTitle(INVTEXT("BUILD PADS"), EAccent::Emerald)
		]

		+ SScrollBox::Slot()
		.Padding(FMargin(14.f, 0.f, 14.f, 14.f))
		[
			BuildPadGrid()
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildCoreControlStrip()
{
	using namespace DeadfallOverlayLocal;

	return SNew(SBorder)
		.BorderImage(&CardBrush)
		.Padding(FMargin(0.f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				VerticalStrip(
					TAttribute<const FSlateBrush*>::CreateLambda([this]() -> const FSlateBrush* { return GetAccentBrush(CoreView.Accent); }),
					4.f)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(14.f, 10.f, 18.f, 10.f))
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					MakeLabel(
						TAttribute<FText>::CreateLambda([this]() { return CoreView.Level; }),
						14,
						FixedColor(DeadfallOverlayStyle::TextPrimary()),
						true)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 3.f, 0.f, 0.f))
				[
					MakeLabel(
						TAttribute<FText>::CreateLambda([this]() { return CoreView.Status; }),
						11,
						TAttribute<FSlateColor>::CreateLambda([this]() { return FSlateColor(GetAccentColor(CoreView.Accent)); }),
						true)
				]
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 10.f, 18.f, 10.f))
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						MakeLabel(FixedText(INVTEXT("CORE INTEGRITY")), 10, FixedColor(DeadfallOverlayStyle::TextMuted()))
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SNew(SSpacer)
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						MakeLabel(
							TAttribute<FText>::CreateLambda([this]() { return CoreView.Hp; }),
							11,
							FixedColor(DeadfallOverlayStyle::TextPrimary()),
							true)
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 5.f, 0.f, 0.f))
				[
					SNew(SBox)
					.HeightOverride(10.f)
					[
						SNew(SProgressBar)
						.Style(&HpBarStyle)
						.BorderPadding(FVector2D::ZeroVector)
						.Percent_Lambda([this]() { return TOptional<float>(CoreView.HpFraction); })
						.FillColorAndOpacity_Lambda([this]() { return FSlateColor(GetAccentColor(CoreView.Accent)); })
					]
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 10.f, 8.f, 10.f))
			[
				MakeActionButton(
					GetAccentButtonStyle(EAccent::Cyan),
					MakeFont(11, true),
					TAttribute<FText>::CreateLambda([this]() { return CoreView.RepairLabel; }),
					TAttribute<bool>::CreateLambda([this]() { return CoreView.bRepairEnabled; }),
					FOnClicked::CreateSP(this, &SDeadfallCommandOverlay::OnCoreRepairClicked))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 10.f, 8.f, 10.f))
			[
				MakeActionButton(
					GetAccentButtonStyle(EAccent::Amber),
					MakeFont(11, true),
					TAttribute<FText>::CreateLambda([this]() { return CoreView.UpgradeLabel; }),
					TAttribute<bool>::CreateLambda([this]() { return CoreView.bUpgradeEnabled; }),
					FOnClicked::CreateSP(this, &SDeadfallCommandOverlay::OnCoreUpgradeClicked))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 10.f, 14.f, 10.f))
			[
				MakeActionButton(
					GetAccentButtonStyle(EAccent::Emerald),
					MakeFont(11, true),
					TAttribute<FText>::CreateLambda([this]() { return HeaderView.SkipPrepLabel; }),
					TAttribute<bool>::CreateLambda([this]() { return HeaderView.bSkipPrepEnabled; }),
					FOnClicked::CreateSP(this, &SDeadfallCommandOverlay::OnSkipPrepClicked))
			]
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildBlueprintRow()
{
	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);

	const TArray<FDeadfallDefenseConfig>& Defenses = DeadfallConfig::GetDefenseConfigs();
	const int32 Count = FMath::Min(Defenses.Num(), NumBlueprints);

	for (int32 Index = 0; Index < Count; ++Index)
	{
		Row->AddSlot()
		.FillWidth(1.f)
		.Padding(FMargin(6.f))
		[
			BuildBlueprintCard(Defenses[Index])
		];
	}

	return Row;
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildBlueprintCard(const FDeadfallDefenseConfig& Config)
{
	using namespace DeadfallOverlayLocal;

	const int32 Index = FMath::Clamp(static_cast<int32>(Config.Type), 0, NumBlueprints - 1);
	const EDeadfallDefenseType Type = Config.Type;

	return SNew(SButton)
		.ButtonStyle(&CardButtonStyle)
		.IsFocusable(false)
		.ContentPadding(FMargin(0.f))
		.IsEnabled_Lambda([this, Index]() { return BlueprintViews[Index].bEnabled; })
		.OnClicked(this, &SDeadfallCommandOverlay::OnBlueprintClicked, Type)
		[
			SNew(SOverlay)

			+ SOverlay::Slot()
			[
				SNew(SBorder)
				.Padding(FMargin(0.f))
				.BorderImage_Lambda([this, Index]() -> const FSlateBrush* { return GetAccentTintBrush(BlueprintViews[Index].Accent); })
				.Visibility_Lambda([this, Index]()
				{
					return BlueprintViews[Index].bHighlighted ? EVisibility::HitTestInvisible : EVisibility::Hidden;
				})
			]

			+ SOverlay::Slot()
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					HorizontalStrip(
						TAttribute<const FSlateBrush*>::CreateLambda([this, Index]() -> const FSlateBrush* { return GetAccentBrush(BlueprintViews[Index].Accent); }),
						3.f)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(12.f, 9.f, 12.f, 10.f))
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)

						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							MakeLabel(FixedText(Config.Name), 13, FixedColor(DeadfallOverlayStyle::TextPrimary()), true)
						]

						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						[
							SNew(SSpacer)
						]

						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							MakeLabel(
								TAttribute<FText>::CreateLambda([this, Index]() { return BlueprintViews[Index].Status; }),
								12,
								TAttribute<FSlateColor>::CreateLambda([this, Index]() { return FSlateColor(GetAccentColor(BlueprintViews[Index].Accent)); }),
								true)
						]
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(0.f, 5.f, 0.f, 6.f))
					[
						SNew(STextBlock)
						.Text(Config.Description)
						.Font(MakeFont(10))
						.AutoWrapText(true)
						.ColorAndOpacity(FSlateColor(DeadfallOverlayStyle::TextMuted()))
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBorder)
						.BorderImage(&InsetBrush)
						.Padding(FMargin(8.f, 6.f))
						[
							SNew(SVerticalBox)

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("HP"), Str(FString::Printf(TEXT("%d"), FMath::RoundToInt(Config.MaxHp))))
							]

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("DAMAGE"), Str(FString::Printf(TEXT("%d"), FMath::RoundToInt(Config.Damage))))
							]

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("RATE"), Str(FString::Printf(TEXT("%.1f /s"), Config.FireRate)))
							]

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("RANGE"), Str(FString::Printf(TEXT("%.1f m"), Config.RangeCm / 100.f)))
							]

							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								MakeStatLine(INVTEXT("UPGRADES"), Str(FString::Printf(TEXT("%d / %d CR"), Config.UpgradeCostLv2, Config.UpgradeCostLv3)))
							]
						]
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Right)
					.Padding(FMargin(0.f, 8.f, 0.f, 0.f))
					[
						MakeLabel(
							TAttribute<FText>::CreateLambda([this, Index]() { return BlueprintViews[Index].Action; }),
							12,
							TAttribute<FSlateColor>::CreateLambda([this, Index]() { return FSlateColor(GetAccentColor(BlueprintViews[Index].Accent)); }),
							true)
					]
				]
			]
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildPadGrid()
{
	TSharedRef<SUniformGridPanel> Grid = SNew(SUniformGridPanel)
		.SlotPadding(FMargin(6.f));

	for (int32 PadIndex = 0; PadIndex < NumPadCards; ++PadIndex)
	{
		Grid->AddSlot(PadIndex % PadGridColumns, PadIndex / PadGridColumns)
		[
			BuildPadCard(PadIndex)
		];
	}

	return Grid;
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildPadCard(int32 PadIndex)
{
	using namespace DeadfallOverlayLocal;

	const int32 Index = FMath::Clamp(PadIndex, 0, NumPadCards - 1);

	return SNew(SBorder)
		.BorderImage(&CardBrush)
		.Padding(FMargin(0.f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				HorizontalStrip(
					TAttribute<const FSlateBrush*>::CreateLambda([this, Index]() -> const FSlateBrush* { return GetAccentBrush(PadViews[Index].Accent); }),
					3.f)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FMargin(10.f, 8.f, 10.f, 10.f))
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					MakeLabel(
						TAttribute<FText>::CreateLambda([this, Index]() { return PadViews[Index].Title; }),
						11,
						FixedColor(DeadfallOverlayStyle::TextMuted()),
						true)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 3.f, 0.f, 0.f))
				[
					MakeLabel(
						TAttribute<FText>::CreateLambda([this, Index]() { return PadViews[Index].State; }),
						13,
						TAttribute<FSlateColor>::CreateLambda([this, Index]() { return FSlateColor(GetAccentColor(PadViews[Index].Accent)); }),
						true)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 6.f, 0.f, 8.f))
				[
					SNew(SBox)
					.HeightOverride(6.f)
					[
						SNew(SProgressBar)
						.Style(&HpBarStyle)
						.BorderPadding(FVector2D::ZeroVector)
						.Visibility_Lambda([this, Index]()
						{
							return PadViews[Index].bOccupied ? EVisibility::HitTestInvisible : EVisibility::Hidden;
						})
						.Percent_Lambda([this, Index]() { return TOptional<float>(PadViews[Index].HpFraction); })
						.FillColorAndOpacity_Lambda([this, Index]() { return FSlateColor(GetAccentColor(PadViews[Index].Accent)); })
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					MakeActionButton(
						GetAccentButtonStyle(EAccent::Amber),
						MakeFont(10, true),
						TAttribute<FText>::CreateLambda([this, Index]() { return PadViews[Index].PrimaryLabel; }),
						TAttribute<bool>::CreateLambda([this, Index]() { return PadViews[Index].bPrimaryEnabled; }),
						FOnClicked::CreateSP(this, &SDeadfallCommandOverlay::OnPadPrimaryClicked, Index))
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 6.f, 0.f, 0.f))
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.Padding(FMargin(0.f, 0.f, 3.f, 0.f))
					[
						MakeActionButton(
							GetAccentButtonStyle(EAccent::Cyan),
							MakeFont(10, true),
							TAttribute<FText>::CreateLambda([this, Index]() { return PadViews[Index].RepairLabel; }),
							TAttribute<bool>::CreateLambda([this, Index]() { return PadViews[Index].bRepairEnabled; }),
							FOnClicked::CreateSP(this, &SDeadfallCommandOverlay::OnPadRepairClicked, Index))
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.Padding(FMargin(3.f, 0.f, 0.f, 0.f))
					[
						MakeActionButton(
							GetAccentButtonStyle(EAccent::Crimson),
							MakeFont(10, true),
							TAttribute<FText>::CreateLambda([this, Index]() { return PadViews[Index].SellLabel; }),
							TAttribute<bool>::CreateLambda([this, Index]() { return PadViews[Index].bSellEnabled; }),
							FOnClicked::CreateSP(this, &SDeadfallCommandOverlay::OnPadSellClicked, Index))
					]
				]
			]
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::BuildFooter()
{
	using namespace DeadfallOverlayLocal;

	return SNew(SBorder)
		.BorderImage(&HeaderBrush)
		.Padding(FMargin(20.f, 9.f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Visibility_Lambda([this]()
				{
					return HeaderView.bMessageVisible ? EVisibility::HitTestInvisible : EVisibility::Hidden;
				})
				[
					MakeLabel(
						TAttribute<FText>::CreateLambda([this]() { return HeaderView.Message; }),
						12,
						TAttribute<FSlateColor>::CreateLambda([this]() { return FSlateColor(GetAccentColor(HeaderView.MessageAccent)); }),
						true)
				]
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SSpacer)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				MakeLabel(
					FixedText(INVTEXT("LMB  SELECT / BUY      TAB / ESC  CLOSE")),
					10,
					FixedColor(DeadfallOverlayStyle::TextMuted()))
			]
		];
}

// ---------------------------------------------------------------------------------------------
// Small widget factories
// ---------------------------------------------------------------------------------------------

TSharedRef<SWidget> SDeadfallCommandOverlay::MakeLabel(const TAttribute<FText>& Text, int32 FontSize, const TAttribute<FSlateColor>& Color, bool bBold) const
{
	return SNew(STextBlock)
		.Text(Text)
		.Font(MakeFont(FontSize, bBold))
		.ColorAndOpacity(Color);
}

TSharedRef<SWidget> SDeadfallCommandOverlay::MakeSectionTitle(const FText& Title, EAccent Accent) const
{
	using namespace DeadfallOverlayLocal;

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
		[
			SNew(SBox)
			.WidthOverride(4.f)
			.HeightOverride(14.f)
			[
				SNew(SImage)
				.Image(GetAccentBrush(Accent))
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			MakeLabel(FixedText(Title), 12, FixedColor(DeadfallOverlayStyle::TextPrimary()), true)
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		.Padding(FMargin(12.f, 0.f, 0.f, 0.f))
		[
			SNew(SBox)
			.HeightOverride(1.f)
			[
				SNew(SImage)
				.Image(&LineBrush)
			]
		];
}

TSharedRef<SWidget> SDeadfallCommandOverlay::MakeStatLine(const FText& Label, const FText& Value) const
{
	using namespace DeadfallOverlayLocal;

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			MakeLabel(FixedText(Label), 9, FixedColor(DeadfallOverlayStyle::TextMuted()))
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		[
			SNew(SSpacer)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			MakeLabel(FixedText(Value), 9, FixedColor(DeadfallOverlayStyle::TextPrimary()), true)
		];
}

FSlateFontInfo SDeadfallCommandOverlay::MakeFont(int32 Size, bool bBold)
{
	return FCoreStyle::GetDefaultFontStyle(bBold ? TEXT("Bold") : TEXT("Regular"), Size);
}

// ---------------------------------------------------------------------------------------------
// Style lookup
// ---------------------------------------------------------------------------------------------

FLinearColor SDeadfallCommandOverlay::GetAccentColor(EAccent Accent)
{
	switch (Accent)
	{
	case EAccent::Amber:
		return DeadfallOverlayStyle::Amber();
	case EAccent::Cyan:
		return DeadfallOverlayStyle::Cyan();
	case EAccent::Emerald:
		return DeadfallOverlayStyle::Emerald();
	case EAccent::Crimson:
		return DeadfallOverlayStyle::Crimson();
	case EAccent::Neutral:
	default:
		return DeadfallOverlayStyle::TextMuted();
	}
}

const FSlateBrush* SDeadfallCommandOverlay::GetAccentBrush(EAccent Accent) const
{
	switch (Accent)
	{
	case EAccent::Amber:
		return &AmberBrush;
	case EAccent::Cyan:
		return &CyanBrush;
	case EAccent::Emerald:
		return &EmeraldBrush;
	case EAccent::Crimson:
		return &CrimsonBrush;
	case EAccent::Neutral:
	default:
		return &LineBrush;
	}
}

const FSlateBrush* SDeadfallCommandOverlay::GetAccentTintBrush(EAccent Accent) const
{
	switch (Accent)
	{
	case EAccent::Amber:
		return &AmberTintBrush;
	case EAccent::Cyan:
		return &CyanTintBrush;
	case EAccent::Emerald:
		return &EmeraldTintBrush;
	case EAccent::Crimson:
		return &CrimsonTintBrush;
	case EAccent::Neutral:
	default:
		return &InsetBrush;
	}
}

const FButtonStyle* SDeadfallCommandOverlay::GetAccentButtonStyle(EAccent Accent) const
{
	switch (Accent)
	{
	case EAccent::Amber:
		return &AmberButtonStyle;
	case EAccent::Cyan:
		return &CyanButtonStyle;
	case EAccent::Emerald:
		return &EmeraldButtonStyle;
	case EAccent::Crimson:
		return &CrimsonButtonStyle;
	case EAccent::Neutral:
	default:
		return &CardButtonStyle;
	}
}

// ---------------------------------------------------------------------------------------------
// Supply metadata
// ---------------------------------------------------------------------------------------------

const TCHAR* SDeadfallCommandOverlay::GetSupplyKey(ESupply Supply)
{
	switch (Supply)
	{
	case ESupply::Armor:
		return TEXT("armor");
	case ESupply::Medkit:
		return TEXT("medkit");
	case ESupply::Frags:
		return TEXT("frags");
	case ESupply::Ammo:
	default:
		return TEXT("ammo");
	}
}

int32 SDeadfallCommandOverlay::GetSupplyCost(ESupply Supply)
{
	switch (Supply)
	{
	case ESupply::Armor:
		return DeadfallConfig::SupplyArmorCost;
	case ESupply::Medkit:
		return DeadfallConfig::SupplyMedkitCost;
	case ESupply::Frags:
		return DeadfallConfig::SupplyFragsCost;
	case ESupply::Ammo:
	default:
		return DeadfallConfig::SupplyAmmoCost;
	}
}

FText SDeadfallCommandOverlay::GetSupplyName(ESupply Supply)
{
	switch (Supply)
	{
	case ESupply::Armor:
		return INVTEXT("KEVLAR ARMOR");
	case ESupply::Medkit:
		return INVTEXT("FIELD MEDKIT");
	case ESupply::Frags:
		return INVTEXT("FRAG RESTOCK");
	case ESupply::Ammo:
	default:
		return INVTEXT("AMMO RESUPPLY");
	}
}

FText SDeadfallCommandOverlay::GetSupplyDescription(ESupply Supply)
{
	switch (Supply)
	{
	case ESupply::Armor:
		return INVTEXT("Full Kevlar plates. Armor absorbs most incoming damage until it breaks.");
	case ESupply::Medkit:
		return INVTEXT("Restores the operator to full health.");
	case ESupply::Frags:
		return INVTEXT("Restocks frag grenades to full capacity.");
	case ESupply::Ammo:
	default:
		return INVTEXT("Full magazines and reserves for every owned weapon.");
	}
}

// ---------------------------------------------------------------------------------------------
// State capture
// ---------------------------------------------------------------------------------------------

bool SDeadfallCommandOverlay::CaptureState()
{
	bool bChanged = !bSnapshotValid;
	bSnapshotValid = true;

	ADeadfallGameMode* GM = GetGameMode();
	ADeadfallCharacter* Player = GetOperator();
	ADeadfallPowerCore* Core = GetCore();

	const bool bGameModeValid = GM != nullptr;
	const bool bOperatorValid = Player != nullptr;
	const bool bCoreValid = Core != nullptr;

	bChanged |= UpdateCached(bLastGameModeValid, bGameModeValid);
	bChanged |= UpdateCached(bLastOperatorValid, bOperatorValid);
	bChanged |= UpdateCached(bLastCoreValid, bCoreValid);

	// --- Game mode ---------------------------------------------------------------------------

	int32 Credits = 0;
	int32 Tab = LastTab;
	int32 Wave = 0;
	EDeadfallGamePhase Phase = EDeadfallGamePhase::Prep;
	int32 PrepSeconds = 0;
	int32 RemainingZombies = 0;
	EDeadfallDefenseType Blueprint = EDeadfallDefenseType::Sentry;
	FString Message;
	bool bMessageOk = true;
	bool bMessageVisible = false;
	int32 PadCount = 0;

	if (GM)
	{
		Credits = GM->GetCredits();
		Tab = FMath::Clamp(GM->GetActiveCommandTab(), TabWeapons, TabDefenses);
		Wave = GM->GetCurrentWave();
		Phase = GM->GetGamePhase();
		PrepSeconds = FMath::CeilToInt(FMath::Max(0.f, GM->GetPrepTimer()));
		RemainingZombies = GM->GetRemainingZombies();
		Blueprint = GM->GetSelectedBlueprint();
		Message = GM->GetCommandMessage();
		bMessageOk = GM->WasCommandMessageOk();
		bMessageVisible = GM->GetCommandMessageTimer() > 0.f && !Message.IsEmpty();
		PadCount = GM->GetBuildPads().Num();
	}

	bChanged |= UpdateCached(LastCredits, Credits);
	bChanged |= UpdateCached(LastTab, Tab);
	bChanged |= UpdateCached(LastWave, Wave);
	bChanged |= UpdateCached(LastPhase, Phase);
	bChanged |= UpdateCached(LastPrepSeconds, PrepSeconds);
	bChanged |= UpdateCached(LastRemainingZombies, RemainingZombies);
	bChanged |= UpdateCached(LastBlueprint, Blueprint);
	bChanged |= UpdateCached(LastMessage, Message);
	bChanged |= UpdateCached(bLastMessageOk, bMessageOk);
	bChanged |= UpdateCached(bLastMessageVisible, bMessageVisible);
	bChanged |= UpdateCached(LastPadCount, PadCount);

	// --- Operator ----------------------------------------------------------------------------

	uint32 OwnedMask = 0;
	EDeadfallWeaponId Equipped = EDeadfallWeaponId::MK18;
	int32 Health = 0;
	int32 MaxHealth = 0;
	int32 Armor = 0;
	int32 MaxArmor = 0;
	int32 FragCount = 0;
	int32 MaxFrags = 0;

	if (Player)
	{
		for (int32 Index = 0; Index < NumWeapons; ++Index)
		{
			if (Player->IsWeaponOwned(static_cast<EDeadfallWeaponId>(Index)))
			{
				OwnedMask |= (1u << Index);
			}
		}

		Equipped = Player->CurrentWeaponId;
		Health = FMath::RoundToInt(Player->Health);
		MaxHealth = FMath::RoundToInt(Player->MaxHealth);
		Armor = FMath::RoundToInt(Player->Armor);
		MaxArmor = FMath::RoundToInt(Player->MaxArmor);
		FragCount = Player->FragCount;
		MaxFrags = Player->MaxFrags;
	}

	bChanged |= UpdateCached(LastOwnedWeaponMask, OwnedMask);
	bChanged |= UpdateCached(LastEquippedWeapon, Equipped);
	bChanged |= UpdateCached(LastHealth, Health);
	bChanged |= UpdateCached(LastMaxHealth, MaxHealth);
	bChanged |= UpdateCached(LastArmor, Armor);
	bChanged |= UpdateCached(LastMaxArmor, MaxArmor);
	bChanged |= UpdateCached(LastFragCount, FragCount);
	bChanged |= UpdateCached(LastMaxFrags, MaxFrags);

	// --- Power core --------------------------------------------------------------------------

	int32 CoreHp = 0;
	int32 CoreMaxHp = 0;
	int32 CoreLevel = 0;
	bool bCoreUnderAttack = false;

	if (Core)
	{
		CoreHp = FMath::Max(0, FMath::RoundToInt(Core->CoreHp));
		CoreMaxHp = FMath::Max(0, FMath::RoundToInt(Core->CoreMaxHp));
		CoreLevel = Core->CoreLevel;
		bCoreUnderAttack = Core->IsUnderAttack();
	}

	bChanged |= UpdateCached(LastCoreHp, CoreHp);
	bChanged |= UpdateCached(LastCoreMaxHp, CoreMaxHp);
	bChanged |= UpdateCached(LastCoreLevel, CoreLevel);
	bChanged |= UpdateCached(bLastCoreUnderAttack, bCoreUnderAttack);

	// --- Build pads --------------------------------------------------------------------------

	for (int32 PadIndex = 0; PadIndex < NumPadCards; ++PadIndex)
	{
		FPadState State;

		if (const ADeadfallBuildPad* Pad = GetPad(PadIndex))
		{
			State.bExists = true;
			State.Label = Pad->PadLabel;

			if (const ADeadfallDefense* Defense = GetPadDefense(PadIndex))
			{
				State.bOccupied = true;
				State.bNeedsRepair = Defense->NeedsRepair();
				State.Type = Defense->DefenseType;
				State.Level = Defense->Level;
				State.HpPermille = FMath::Clamp(FMath::RoundToInt(Defense->GetHpRatio() * 1000.f), 0, 1000);
				State.UpgradeCost = Defense->GetUpgradeCost();
				State.SellRefund = Defense->GetSellRefund();
			}
		}

		bChanged |= UpdateCached(LastPads[PadIndex], State);
	}

	return bChanged;
}

// ---------------------------------------------------------------------------------------------
// Display cache
// ---------------------------------------------------------------------------------------------

void SDeadfallCommandOverlay::RebuildViewCache()
{
	RebuildHeaderView();
	RebuildWeaponViews();
	RebuildSupplyViews();
	RebuildCoreView();
	RebuildBlueprintViews();
	RebuildPadViews();
}

void SDeadfallCommandOverlay::RebuildHeaderView()
{
	using namespace DeadfallOverlayLocal;

	FHeaderView View;

	View.Credits = CreditsText(LastCredits);
	View.Wave = bLastGameModeValid
		? Str(FString::Printf(TEXT("WAVE %d"), LastWave))
		: INVTEXT("NO SIGNAL");

	const bool bCanSkip = bLastGameModeValid
		&& (LastPhase == EDeadfallGamePhase::Prep || LastPhase == EDeadfallGamePhase::BetweenWaves);

	if (!bLastGameModeValid)
	{
		View.Phase = INVTEXT("COMMAND LINK OFFLINE");
		View.PhaseAccent = EAccent::Neutral;
	}
	else
	{
		switch (LastPhase)
		{
		case EDeadfallGamePhase::Prep:
			View.Phase = Str(FString::Printf(TEXT("PREP %s"), *ClockString(LastPrepSeconds)));
			View.PhaseAccent = EAccent::Cyan;
			break;
		case EDeadfallGamePhase::BetweenWaves:
			View.Phase = Str(FString::Printf(TEXT("NEXT WAVE IN %s"), *ClockString(LastPrepSeconds)));
			View.PhaseAccent = EAccent::Cyan;
			break;
		case EDeadfallGamePhase::WaveActive:
			View.Phase = Str(FString::Printf(TEXT("WAVE ACTIVE - %d HOSTILES"), FMath::Max(0, LastRemainingZombies)));
			View.PhaseAccent = EAccent::Crimson;
			break;
		case EDeadfallGamePhase::GameOver:
		default:
			View.Phase = INVTEXT("RUN TERMINATED");
			View.PhaseAccent = EAccent::Crimson;
			break;
		}
	}

	View.bMessageVisible = bLastMessageVisible;
	View.Message = bLastMessageVisible ? Str(LastMessage) : FText::GetEmpty();
	View.MessageAccent = bLastMessageOk ? EAccent::Emerald : EAccent::Crimson;

	View.bSkipPrepEnabled = bCanSkip;
	if (bCanSkip)
	{
		View.SkipPrepLabel = INVTEXT("START WAVE NOW");
	}
	else if (bLastGameModeValid && LastPhase == EDeadfallGamePhase::WaveActive)
	{
		View.SkipPrepLabel = INVTEXT("WAVE IN PROGRESS");
	}
	else
	{
		View.SkipPrepLabel = INVTEXT("START WAVE");
	}

	HeaderView = View;
}

void SDeadfallCommandOverlay::RebuildWeaponViews()
{
	using namespace DeadfallOverlayLocal;

	const bool bCanAct = bLastGameModeValid && bLastOperatorValid && LastPhase != EDeadfallGamePhase::GameOver;

	for (int32 Index = 0; Index < NumWeapons; ++Index)
	{
		const EDeadfallWeaponId Id = static_cast<EDeadfallWeaponId>(Index);
		const FDeadfallWeaponConfig& Config = DeadfallConfig::GetWeaponConfig(Id);

		const bool bOwned = bLastOperatorValid && (LastOwnedWeaponMask & (1u << Index)) != 0;
		const bool bEquipped = bOwned && LastEquippedWeapon == Id;

		FCardView View;

		if (!bLastOperatorValid)
		{
			View.Status = Config.Price > 0 ? CreditsText(Config.Price) : INVTEXT("STANDARD ISSUE");
			View.Action = INVTEXT("NO OPERATOR");
			View.Accent = EAccent::Neutral;
			View.bEnabled = false;
		}
		else if (bEquipped)
		{
			View.Status = INVTEXT("EQUIPPED");
			View.Action = INVTEXT("IN HAND");
			View.Accent = EAccent::Cyan;
			View.bEnabled = bCanAct;
			View.bHighlighted = true;
		}
		else if (bOwned)
		{
			View.Status = INVTEXT("OWNED");
			View.Action = INVTEXT("EQUIP");
			View.Accent = EAccent::Emerald;
			View.bEnabled = bCanAct;
		}
		else if (LastCredits >= Config.Price)
		{
			View.Status = Config.Price > 0 ? CreditsText(Config.Price) : INVTEXT("FREE");
			View.Action = INVTEXT("BUY");
			View.Accent = EAccent::Amber;
			View.bEnabled = bCanAct;
		}
		else
		{
			View.Status = NeedText(Config.Price - LastCredits);
			View.Action = Str(FString::Printf(TEXT("LOCKED - %d CR"), Config.Price));
			View.Accent = EAccent::Crimson;
			View.bEnabled = false;
		}

		WeaponViews[Index] = View;
	}
}

void SDeadfallCommandOverlay::RebuildSupplyViews()
{
	using namespace DeadfallOverlayLocal;

	const bool bCanAct = bLastGameModeValid && bLastOperatorValid && LastPhase != EDeadfallGamePhase::GameOver;

	for (int32 Index = 0; Index < NumSupplies; ++Index)
	{
		const ESupply Supply = static_cast<ESupply>(Index);
		const int32 Cost = GetSupplyCost(Supply);

		FCardView View;
		bool bFull = false;

		switch (Supply)
		{
		case ESupply::Armor:
			View.Detail = Str(FString::Printf(TEXT("ARMOR %d / %d"), LastArmor, LastMaxArmor));
			bFull = bLastOperatorValid && LastArmor >= LastMaxArmor;
			break;
		case ESupply::Medkit:
			View.Detail = Str(FString::Printf(TEXT("HEALTH %d / %d"), LastHealth, LastMaxHealth));
			bFull = bLastOperatorValid && LastHealth >= LastMaxHealth;
			break;
		case ESupply::Frags:
			View.Detail = Str(FString::Printf(TEXT("FRAGS %d / %d"), LastFragCount, LastMaxFrags));
			bFull = bLastOperatorValid && LastFragCount >= LastMaxFrags;
			break;
		case ESupply::Ammo:
		default:
			View.Detail = INVTEXT("ALL OWNED WEAPONS");
			break;
		}

		if (!bLastOperatorValid)
		{
			View.Status = CreditsText(Cost);
			View.Action = INVTEXT("NO OPERATOR");
			View.Detail = FText::GetEmpty();
			View.Accent = EAccent::Neutral;
			View.bEnabled = false;
		}
		else if (bFull)
		{
			View.Status = INVTEXT("FULL");
			View.Action = INVTEXT("STOCKED");
			View.Accent = EAccent::Emerald;
			View.bEnabled = false;
		}
		else if (LastCredits >= Cost)
		{
			View.Status = CreditsText(Cost);
			View.Action = INVTEXT("BUY");
			View.Accent = EAccent::Amber;
			View.bEnabled = bCanAct;
		}
		else
		{
			View.Status = NeedText(Cost - LastCredits);
			View.Action = Str(FString::Printf(TEXT("%d CR"), Cost));
			View.Accent = EAccent::Crimson;
			View.bEnabled = false;
		}

		SupplyViews[Index] = View;
	}
}

void SDeadfallCommandOverlay::RebuildCoreView()
{
	using namespace DeadfallOverlayLocal;

	FCoreView View;

	if (!bLastCoreValid)
	{
		View.Hp = INVTEXT("-- / --");
		View.Level = INVTEXT("POWER CORE");
		View.Status = INVTEXT("CORE OFFLINE");
		View.RepairLabel = INVTEXT("REPAIR");
		View.UpgradeLabel = INVTEXT("UPGRADE SHIELD");
		View.Accent = EAccent::Neutral;
		CoreView = View;
		return;
	}

	const bool bCanAct = bLastGameModeValid && LastPhase != EDeadfallGamePhase::GameOver;
	const float Fraction = LastCoreMaxHp > 0
		? FMath::Clamp(static_cast<float>(LastCoreHp) / static_cast<float>(LastCoreMaxHp), 0.f, 1.f)
		: 0.f;
	const bool bDestroyed = LastCoreHp <= 0;
	const bool bFull = LastCoreHp >= LastCoreMaxHp;
	const bool bMaxLevel = LastCoreLevel >= DeadfallConfig::CoreMaxLevel;

	View.HpFraction = Fraction;
	View.Hp = Str(FString::Printf(TEXT("%d / %d HP"), LastCoreHp, LastCoreMaxHp));
	View.Level = Str(FString::Printf(TEXT("SHIELD LV.%d"), LastCoreLevel));

	if (bDestroyed)
	{
		View.Status = INVTEXT("CORE BREACHED");
		View.Accent = EAccent::Crimson;
	}
	else if (bLastCoreUnderAttack)
	{
		View.Status = INVTEXT("UNDER ATTACK");
		View.Accent = EAccent::Crimson;
	}
	else if (Fraction < 0.30f)
	{
		View.Status = INVTEXT("CRITICAL");
		View.Accent = EAccent::Crimson;
	}
	else if (Fraction < 0.55f)
	{
		View.Status = INVTEXT("DAMAGED");
		View.Accent = EAccent::Amber;
	}
	else
	{
		View.Status = INVTEXT("STABLE");
		View.Accent = EAccent::Cyan;
	}

	if (bFull)
	{
		View.RepairLabel = INVTEXT("REPAIR - FULL HP");
		View.bRepairEnabled = false;
	}
	else
	{
		View.RepairLabel = Str(FString::Printf(
			TEXT("REPAIR +%d HP - %d CR"),
			FMath::RoundToInt(DeadfallConfig::CoreRepairAmount),
			DeadfallConfig::CoreRepairCost));
		View.bRepairEnabled = bCanAct && !bDestroyed && LastCredits >= DeadfallConfig::CoreRepairCost;
	}

	if (bMaxLevel)
	{
		View.UpgradeLabel = INVTEXT("SHIELD MAXED");
		View.bUpgradeEnabled = false;
	}
	else
	{
		View.UpgradeLabel = Str(FString::Printf(
			TEXT("UPGRADE SHIELD LV.%d - %d CR"),
			LastCoreLevel + 1,
			DeadfallConfig::CoreUpgradeCost));
		View.bUpgradeEnabled = bCanAct && !bDestroyed && LastCredits >= DeadfallConfig::CoreUpgradeCost;
	}

	CoreView = View;
}

void SDeadfallCommandOverlay::RebuildBlueprintViews()
{
	using namespace DeadfallOverlayLocal;

	const bool bCanAct = bLastGameModeValid && LastPhase != EDeadfallGamePhase::GameOver;

	for (int32 Index = 0; Index < NumBlueprints; ++Index)
	{
		const EDeadfallDefenseType Type = static_cast<EDeadfallDefenseType>(Index);
		const FDeadfallDefenseConfig& Config = DeadfallConfig::GetDefenseConfig(Type);

		const bool bSelected = bLastGameModeValid && LastBlueprint == Type;
		const bool bAffordable = LastCredits >= Config.Price;

		FCardView View;
		View.bEnabled = bCanAct;
		View.bHighlighted = bSelected;
		View.Status = bAffordable ? CreditsText(Config.Price) : NeedText(Config.Price - LastCredits);

		if (bSelected)
		{
			View.Action = INVTEXT("SELECTED");
			View.Accent = bAffordable ? EAccent::Amber : EAccent::Crimson;
		}
		else
		{
			View.Action = INVTEXT("SELECT");
			View.Accent = bAffordable ? EAccent::Neutral : EAccent::Crimson;
		}

		BlueprintViews[Index] = View;
	}
}

void SDeadfallCommandOverlay::RebuildPadViews()
{
	using namespace DeadfallOverlayLocal;

	const bool bCanAct = bLastGameModeValid && LastPhase != EDeadfallGamePhase::GameOver;
	const FDeadfallDefenseConfig& Selected = DeadfallConfig::GetDefenseConfig(LastBlueprint);

	for (int32 PadIndex = 0; PadIndex < NumPadCards; ++PadIndex)
	{
		const FPadState& State = LastPads[PadIndex];

		FPadView View;
		View.RepairLabel = INVTEXT("REPAIR");
		View.SellLabel = INVTEXT("SELL");

		if (!State.bExists)
		{
			View.Title = Str(FString::Printf(TEXT("PAD %d"), PadIndex + 1));
			View.State = INVTEXT("OFFLINE");
			View.PrimaryLabel = INVTEXT("UNAVAILABLE");
			View.Accent = EAccent::Neutral;
			PadViews[PadIndex] = View;
			continue;
		}

		View.Title = Str(FString::Printf(TEXT("PAD %d  -  %s"), PadIndex + 1, *State.Label));

		if (!State.bOccupied)
		{
			const bool bAffordable = LastCredits >= Selected.Price;

			View.State = INVTEXT("EMPTY");
			View.Accent = EAccent::Neutral;
			View.PrimaryLabel = Str(FString::Printf(TEXT("DEPLOY %s - %d CR"), *Selected.ShortName.ToString(), Selected.Price));
			View.bPrimaryEnabled = bCanAct && bAffordable;
			PadViews[PadIndex] = View;
			continue;
		}

		const FDeadfallDefenseConfig& Config = DeadfallConfig::GetDefenseConfig(State.Type);
		const float Fraction = FMath::Clamp(static_cast<float>(State.HpPermille) / 1000.f, 0.f, 1.f);

		View.bOccupied = true;
		View.HpFraction = Fraction;
		View.State = Str(FString::Printf(
			TEXT("%s LV.%d  -  %d%%"),
			*Config.ShortName.ToString(),
			State.Level,
			FMath::RoundToInt(Fraction * 100.f)));

		if (Fraction < 0.30f)
		{
			View.Accent = EAccent::Crimson;
		}
		else if (State.bNeedsRepair)
		{
			View.Accent = EAccent::Amber;
		}
		else
		{
			View.Accent = EAccent::Emerald;
		}

		if (State.UpgradeCost > 0)
		{
			View.PrimaryLabel = Str(FString::Printf(TEXT("UPGRADE LV.%d - %d CR"), State.Level + 1, State.UpgradeCost));
			View.bPrimaryEnabled = bCanAct && LastCredits >= State.UpgradeCost;
		}
		else
		{
			View.PrimaryLabel = INVTEXT("MAX LEVEL");
			View.bPrimaryEnabled = false;
		}

		if (State.bNeedsRepair)
		{
			View.RepairLabel = Str(FString::Printf(TEXT("REPAIR %d CR"), DeadfallConfig::DefenseRepairCost));
			View.bRepairEnabled = bCanAct && LastCredits >= DeadfallConfig::DefenseRepairCost;
		}

		View.SellLabel = Str(FString::Printf(TEXT("SELL +%d CR"), State.SellRefund));
		View.bSellEnabled = bCanAct;

		PadViews[PadIndex] = View;
	}
}

// ---------------------------------------------------------------------------------------------
// Game access
// ---------------------------------------------------------------------------------------------

ADeadfallGameMode* SDeadfallCommandOverlay::GetGameMode() const
{
	return GameMode.Get();
}

ADeadfallCharacter* SDeadfallCommandOverlay::GetOperator() const
{
	const ADeadfallGameMode* GM = GetGameMode();
	if (!GM)
	{
		return nullptr;
	}

	const UWorld* World = GM->GetWorld();
	if (!World)
	{
		return nullptr;
	}

	const APlayerController* PC = World->GetFirstPlayerController();
	if (!PC)
	{
		return nullptr;
	}

	ADeadfallCharacter* Player = Cast<ADeadfallCharacter>(PC->GetPawn());
	return IsValid(Player) ? Player : nullptr;
}

ADeadfallPowerCore* SDeadfallCommandOverlay::GetCore() const
{
	const ADeadfallGameMode* GM = GetGameMode();
	if (!GM)
	{
		return nullptr;
	}

	ADeadfallPowerCore* Core = GM->GetPowerCore();
	return IsValid(Core) ? Core : nullptr;
}

ADeadfallBuildPad* SDeadfallCommandOverlay::GetPad(int32 PadIndex) const
{
	const ADeadfallGameMode* GM = GetGameMode();
	if (!GM)
	{
		return nullptr;
	}

	for (const TObjectPtr<ADeadfallBuildPad>& PadPtr : GM->GetBuildPads())
	{
		ADeadfallBuildPad* Pad = PadPtr.Get();
		if (IsValid(Pad) && Pad->PadIndex == PadIndex)
		{
			return Pad;
		}
	}

	return nullptr;
}

ADeadfallDefense* SDeadfallCommandOverlay::GetPadDefense(int32 PadIndex) const
{
	const ADeadfallBuildPad* Pad = GetPad(PadIndex);
	if (!Pad || !Pad->IsOccupied())
	{
		return nullptr;
	}

	ADeadfallDefense* Defense = Pad->DeployedDefense.Get();
	return IsValid(Defense) ? Defense : nullptr;
}

void SDeadfallCommandOverlay::CloseMenu()
{
	if (ADeadfallGameMode* GM = GetGameMode())
	{
		GM->ToggleCommandMenu(-1);
	}
}

// ---------------------------------------------------------------------------------------------
// Input handlers
// ---------------------------------------------------------------------------------------------

FReply SDeadfallCommandOverlay::OnCloseClicked()
{
	CloseMenu();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::OnTabClicked(int32 TabIndex)
{
	if (ADeadfallGameMode* GM = GetGameMode())
	{
		GM->SetCommandTab(TabIndex);
	}

	RefreshView();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::OnWeaponClicked(EDeadfallWeaponId WeaponId)
{
	ADeadfallCharacter* Player = GetOperator();

	if (Player && Player->IsWeaponOwned(WeaponId))
	{
		Player->SwitchWeapon(WeaponId);
	}
	else if (ADeadfallGameMode* GM = GetGameMode())
	{
		GM->BuyWeapon(WeaponId);
	}

	RefreshView();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::OnSupplyClicked(ESupply Supply)
{
	if (ADeadfallGameMode* GM = GetGameMode())
	{
		GM->BuySupply(FString(GetSupplyKey(Supply)));
	}

	RefreshView();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::OnCoreRepairClicked()
{
	if (ADeadfallGameMode* GM = GetGameMode())
	{
		GM->RepairCore();
	}

	RefreshView();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::OnCoreUpgradeClicked()
{
	if (ADeadfallGameMode* GM = GetGameMode())
	{
		GM->UpgradeCoreShield();
	}

	RefreshView();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::OnSkipPrepClicked()
{
	if (ADeadfallGameMode* GM = GetGameMode())
	{
		GM->SkipPrepPhase();
	}

	RefreshView();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::OnBlueprintClicked(EDeadfallDefenseType Type)
{
	if (ADeadfallGameMode* GM = GetGameMode())
	{
		GM->SelectBlueprint(Type);
	}

	RefreshView();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::OnPadPrimaryClicked(int32 PadIndex)
{
	if (ADeadfallGameMode* GM = GetGameMode())
	{
		if (GetPadDefense(PadIndex))
		{
			GM->UpgradeDefenseOnPad(PadIndex);
		}
		else
		{
			GM->PlaceDefenseOnPad(PadIndex, GM->GetSelectedBlueprint());
		}
	}

	RefreshView();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::OnPadRepairClicked(int32 PadIndex)
{
	if (ADeadfallGameMode* GM = GetGameMode())
	{
		GM->RepairDefenseOnPad(PadIndex);
	}

	RefreshView();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::OnPadSellClicked(int32 PadIndex)
{
	if (ADeadfallGameMode* GM = GetGameMode())
	{
		GM->SellDefenseOnPad(PadIndex);
	}

	RefreshView();
	return FReply::Handled();
}

FReply SDeadfallCommandOverlay::HandleBackdropMouseDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return FReply::Handled().SetUserFocus(AsShared(), EFocusCause::Mouse);
}
