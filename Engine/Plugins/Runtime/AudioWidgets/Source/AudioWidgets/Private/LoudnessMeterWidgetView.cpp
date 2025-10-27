// Copyright Epic Games, Inc. All Rights Reserved.

#include "LoudnessMeterWidgetView.h"

#include "AudioDefines.h"
#include "AudioWidgetsStyle.h"
#include "AudioMeterWidgetStyle.h"
#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "SAudioMeterWidget.h"
#include "Styling/StyleColors.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Views/STileView.h"

#include <limits>

#define LOCTEXT_NAMESPACE "FLoudnessMeterWidgetView"

namespace AudioWidgets
{
	namespace LoudnessMeterWidgetView_Private
	{
		/**
		 * Derived meter widget type adds bindable attributes for scale Range and Offset.
		 */
		class SVariableRangeMeterWidget : public SAudioMeterWidget
		{
		public:
			SLATE_BEGIN_ARGS(SVariableRangeMeterWidget)
				: _MeterValueColor(FLinearColor::Green)
				, _Range(60)
				, _Offset(0)
				{
				}

				SLATE_ATTRIBUTE(FSlateColor, MeterValueColor)
				SLATE_ATTRIBUTE(TArray<FAudioMeterChannelInfo>, MeterChannelInfo)
				SLATE_ATTRIBUTE(int, Range)
				SLATE_ATTRIBUTE(int, Offset)

			SLATE_END_ARGS()

			void Construct(const SVariableRangeMeterWidget::FArguments& InArgs)
			{
				AudioMeterWidgetStyle->SetMeterSize({ 700.0, 25.0 }); // MaxLength, Width.
				AudioMeterWidgetStyle->SetScaleHashHeight(4.0f); // This is the tick mark length.

				Range = InArgs._Range;
				Offset = InArgs._Offset;

				SAudioMeterWidget::Construct(
					SAudioMeterWidget::FArguments()
						.Orientation(EOrientation::Orient_Vertical)
						.BackgroundColor(FLinearColor::Transparent)
						.MeterBackgroundColor(FAudioMeterDefaultColorWidgetStyle::GetDefault().MeterBackgroundColor)
						.MeterPeakColor(FLinearColor::Transparent)
						.MeterClippingColor(FLinearColor::Transparent)
						.MeterScaleColor(FLinearColor::White.CopyWithNewOpacity(0.25f))
						.MeterScaleLabelColor(FLinearColor::White.CopyWithNewOpacity(0.25f))
						.MeterValueColor(InArgs._MeterValueColor)
						.MeterChannelInfo(InArgs._MeterChannelInfo)
						.Style(AudioMeterWidgetStyle.Get())
					);
			}

			virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
			{
				// Update the style from our attribute bindings:
				const float RangeValue = Range.Get();
				const float OffsetValue = Offset.Get();
				AudioMeterWidgetStyle->SetValueRangeDb({ OffsetValue - RangeValue, OffsetValue });

				// Paint the widget using the updated style:
				return SAudioMeterWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
			}

		private:
			const TUniquePtr<FAudioMeterWidgetStyle> AudioMeterWidgetStyle = MakeUnique<FAudioMeterWidgetStyle>(FAudioMeterWidgetStyle::GetDefault());
			TAttribute<int> Offset;
			TAttribute<int> Range;
		};

		/**
		 * If the Relative Scale attribute is true this will convert values given in LUFS into values in LU, relative to the Target attribute.
		 * Otherwise it will leave the LUFS values as-is.
		 */
		class FLoudnessValueConverter
		{
		public:
			FLoudnessValueConverter(const FLoudnessMeterWidgetView::FLoudnessScaleParams& LoudnessScaleParams)
				: bRelativeScale(LoudnessScaleParams.bRelativeScale)
				, Target(LoudnessScaleParams.Target)
			{
			}

			float ConvertValue(float Value) const
			{
				return (bRelativeScale.Get()) ? (Value - Target.Get()) : Value;
			}

			TOptional<float> ConvertValue(TOptional<float> Value) const
			{
				if (Value.IsSet())
				{
					return ConvertValue(*Value);
				}
				return NullOpt;
			}

			FText FormatNumericValueText(TOptional<float> Value) const
			{
				if (!Value.IsSet())
				{
					return FText::GetEmpty();
				}
				else if (*Value == -std::numeric_limits<float>::infinity())
				{
					return LOCTEXT("NegativeInfinity", "-∞");
				}

				static const FNumberFormattingOptions NumberFormattingOptions = FNumberFormattingOptions()
					.SetMinimumFractionalDigits(1)
					.SetMaximumFractionalDigits(1);

				const float ConvertedValue = ConvertValue(*Value);
				return FText::AsNumber(ConvertedValue, &NumberFormattingOptions);
			}

		private:
			TAttribute<bool> bRelativeScale;
			TAttribute<int> Target;
		};

		TSharedRef<SWidget> MakeValueReadoutWidget(TSharedRef<const FLoudnessMeterWidgetView::FLoudnessMetric> InItem, const FLoudnessMeterWidgetView::FLoudnessScaleParams& LoudnessScaleParams)
		{
			const FLoudnessValueConverter LoudnessValueConverter(LoudnessScaleParams);

			const auto GetValueColorAndOpacity = [InItem]() { return InItem->Color.Get().CopyWithNewOpacity(1.0f); };

			return SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SNew(SSpacer)
						.Size(FVector2D(46.0f, 28.0f))
				]
				+ SOverlay::Slot()
				[
					SNew(STextBlock)
						.Text_Lambda([InItem, LoudnessValueConverter]() { return LoudnessValueConverter.FormatNumericValueText(InItem->Value.Get()); })
						.Font(FStyleDefaults::GetFontInfo(14))
						.ColorAndOpacity_Lambda(GetValueColorAndOpacity)
						.Justification(ETextJustify::Right)
				]
				+ SOverlay::Slot()
				.VAlign(EVerticalAlignment::VAlign_Bottom)
				[
					SNew(STextBlock)
						.Text_Lambda([bRelativeScale = LoudnessScaleParams.bRelativeScale]() { return (bRelativeScale.Get()) ? INVTEXT("LU") : INVTEXT("LUFS"); })
						.Font(FStyleDefaults::GetFontInfo(6))
						.ColorAndOpacity_Lambda(GetValueColorAndOpacity)
						.Justification(ETextJustify::Right)
				];
		}

		TSharedRef<ITableRow> MakeNumericValueTileWidget(TSharedRef<const FLoudnessMeterWidgetView::FLoudnessMetric> InItem, const TSharedRef<STableViewBase>& OwnerTable, FLoudnessMeterWidgetView::FLoudnessScaleParams LoudnessScaleParams)
		{
			using FLoudnessMetricRef = TSharedRef<const FLoudnessMeterWidgetView::FLoudnessMetric>;

			return SNew(STableRow<FLoudnessMetricRef>, OwnerTable)
				[
					SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.MinHeight(8)
						.MaxHeight(8)
						[
							SNew(SSpacer)
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						.HAlign(EHorizontalAlignment::HAlign_Center)
						[
							MakeValueReadoutWidget(InItem, LoudnessScaleParams)
						]
						+ SVerticalBox::Slot()
						.MinHeight(24)
						.MaxHeight(24)
						.HAlign(EHorizontalAlignment::HAlign_Center)
						.VAlign(EVerticalAlignment::VAlign_Center)
						[
							SNew(STextBlock)
								.Text_Lambda([InItem]() { return InItem->DisplayName; })
								.Font(FStyleDefaults::GetFontInfo(8))
								.AutoWrapText(true)
								.Justification(ETextJustify::Center)
						]
				];
		}

		TSharedRef<ITableRow> MakeMeterValueTileWidget(TSharedRef<const FLoudnessMeterWidgetView::FLoudnessMetric> InItem, const TSharedRef<STableViewBase>& OwnerTable, FLoudnessMeterWidgetView::FLoudnessScaleParams LoudnessScaleParams)
		{
			using FLoudnessMetricRef = TSharedRef<const FLoudnessMeterWidgetView::FLoudnessMetric>;

			static const FSlateRoundedBoxBrush RoundedPanelBrush(FStyleColors::Panel, 4.0f);

			const FLoudnessValueConverter LoudnessValueConverter(LoudnessScaleParams);

			return SNew(STableRow<FLoudnessMetricRef>, OwnerTable)
				[
					SNew(SBox)
						.VAlign(EVerticalAlignment::VAlign_Center)
						.Padding(4.0f)
						[
							SNew(SBorder)
								.BorderImage(&RoundedPanelBrush)
								.Padding(0.0f, 8.0f)
								[
									SNew(SVerticalBox)
										+ SVerticalBox::Slot()
										.AutoHeight()
										.HAlign(EHorizontalAlignment::HAlign_Center)
										[
											MakeValueReadoutWidget(InItem, LoudnessScaleParams)
										]
										+ SVerticalBox::Slot()
										.HAlign(EHorizontalAlignment::HAlign_Center)
										[
											SNew(SVariableRangeMeterWidget)
												.MeterValueColor_Lambda([InItem]() { return InItem->Color.Get(); })
												.MeterChannelInfo_Lambda([InItem, LoudnessValueConverter]() -> TArray<FAudioMeterChannelInfo>
													{
														constexpr float DefaultInvalidValue = MIN_VOLUME_DECIBELS;
														const TOptional<float> ConvertedValue = LoudnessValueConverter.ConvertValue(InItem->Value.Get());
														return { { ConvertedValue.Get(DefaultInvalidValue), DefaultInvalidValue, DefaultInvalidValue } };
													})
												.Range(LoudnessScaleParams.Range)
												.Offset_Lambda([Offset = LoudnessScaleParams.Offset, LoudnessValueConverter] { return LoudnessValueConverter.ConvertValue(Offset.Get()); })
										]
										+ SVerticalBox::Slot()
										.AutoHeight()
										.MinHeight(28)
										.HAlign(EHorizontalAlignment::HAlign_Center)
										.VAlign(EVerticalAlignment::VAlign_Center)
										[
											SNew(STextBlock)
												.Text_Lambda([InItem]() { return InItem->DisplayName; })
												.Font(FStyleDefaults::GetFontInfo(8))
												.AutoWrapText(true)
												.Justification(ETextJustify::Center)
										]
								]
						]
				];
		}
	} // namespace LoudnessMeterWidgetView_Private

	FLinearColor FLoudnessMeterWidgetView::GetDefaultMeterColor()
	{
		return FStyleColors::AccentGreen.GetSpecifiedColor().CopyWithNewOpacity(0.5f);
	}

	FLoudnessMeterWidgetView::FLoudnessMeterWidgetView()
		: LoudnessMetrics(MakeShared<FLoudnessMetricRefArray>())
		, NumericValues(MakeShared<FLoudnessMetricRefArray>())
		, MeterValues(MakeShared<FLoudnessMetricRefArray>())
	{
	}

	FLoudnessMeterWidgetView::~FLoudnessMeterWidgetView()
	{
		LoudnessMetrics->Reset();
		NumericValues->Reset();
		MeterValues->Reset();
	}

	void FLoudnessMeterWidgetView::InitTimerPanel(const FTimerPanelParams& InTimerPanelParams)
	{
		TimerPanelParams = InTimerPanelParams;
	}

	void FLoudnessMeterWidgetView::InitLoudnessScale(const FLoudnessScaleParams& InLoudnessScaleParams)
	{
		LoudnessScaleParams = InLoudnessScaleParams;
	}

	TSharedRef<SWidget> FLoudnessMeterWidgetView::MakeWidget() const
	{
		using SLoudnessMetricTileView = STileView<FLoudnessMetricRef>;

		static FSlateColorBrush BackgroundBrush(FStyleColors::Recessed);

		constexpr bool bForceSmallIcons = true;
		const TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();
		FSlimHorizontalToolBarBuilder ToolBarBuilder(CommandList, FMultiBoxCustomization::None, nullptr, bForceSmallIcons);

		const auto MakeOptionsMenu = [
			CommandList,
			TimerPanelParams = this->TimerPanelParams,
			LoudnessScaleParams = this->LoudnessScaleParams,
			LoudnessMetrics = this->LoudnessMetrics]() -> TSharedRef<SWidget>
			{
				constexpr bool bShouldCloseWindowAfterMenuSelection = true;
				FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, CommandList);

				{
					MenuBuilder.BeginSection(NAME_None, LOCTEXT("LoudnessScale", "Loudness Scale"));

					if (LoudnessScaleParams.OnRangeValueCommitted.IsBound())
					{
						TSharedRef RangeWidget = SNew(SNumericEntryBox<int>)
							.MinDesiredValueWidth(100.0f)
							.MinSliderValue(10)
							.MaxSliderValue(70)
							.AllowSpin(true)
							.Value_Lambda([Range = LoudnessScaleParams.Range]() { return Range.Get(); })
							.OnValueChanged(LoudnessScaleParams.OnRangeValueChanged)
							.OnValueCommitted(LoudnessScaleParams.OnRangeValueCommitted);

						MenuBuilder.AddWidget(RangeWidget, LOCTEXT("LoudnessScale_Range", "Range"));
					}

					if (LoudnessScaleParams.OnOffsetValueCommitted.IsBound())
					{
						TSharedRef OffsetWidget = SNew(SNumericEntryBox<int>)
							.MinDesiredValueWidth(100.0f)
							.MinSliderValue(-10)
							.MaxSliderValue(30)
							.AllowSpin(true)
							.Value_Lambda([Offset = LoudnessScaleParams.Offset]() { return Offset.Get(); })
							.OnValueChanged(LoudnessScaleParams.OnOffsetValueChanged)
							.OnValueCommitted(LoudnessScaleParams.OnOffsetValueCommitted);

						MenuBuilder.AddWidget(OffsetWidget, LOCTEXT("LoudnessScale_Offset", "Offset"));
					}

					if (LoudnessScaleParams.OnTargetValueCommitted.IsBound())
					{
						TSharedRef TargetWidget = SNew(SNumericEntryBox<int>)
							.MinDesiredValueWidth(100.0f)
							.MinSliderValue(-60)
							.MaxSliderValue(30)
							.AllowSpin(true)
							.Value_Lambda([Target = LoudnessScaleParams.Target]() { return Target.Get(); })
							.OnValueChanged(LoudnessScaleParams.OnTargetValueChanged)
							.OnValueCommitted(LoudnessScaleParams.OnTargetValueCommitted);

						MenuBuilder.AddWidget(TargetWidget, LOCTEXT("LoudnessScale_Target", "Target"));
					}

					if (LoudnessScaleParams.OnRelativeScaleToggleRequested.IsBound())
					{
						MenuBuilder.AddMenuEntry(
							LOCTEXT("LoudnessScale_RelativeScale_Label", "Relative Scale"),
							LOCTEXT("LoudnessScale_RelativeScale_ToolTip", "Loudness values should be displayed relative to the Target loudness"),
							FSlateIcon(),
							FUIAction(
								LoudnessScaleParams.OnRelativeScaleToggleRequested,
								FCanExecuteAction(),
								FIsActionChecked::CreateLambda([bRelativeScale = LoudnessScaleParams.bRelativeScale]() { return bRelativeScale.Get(); })
							),
							NAME_None,
							EUserInterfaceActionType::ToggleButton);
					}

					MenuBuilder.EndSection();
				}

				{
					MenuBuilder.BeginSection(NAME_None, LOCTEXT("LayoutOptions", "Layout Options"));

					if (TimerPanelParams.OnVisibilityToggleRequested.IsBound())
					{
						MenuBuilder.AddMenuEntry(
							LOCTEXT("LayoutOptions_Time_Label", "Time"),
							LOCTEXT("LayoutOptions_Time_ToolTip", "Display analysis timer"),
							FSlateIcon(),
							FUIAction(
								TimerPanelParams.OnVisibilityToggleRequested,
								FCanExecuteAction(),
								FIsActionChecked::CreateLambda([bIsVisible = TimerPanelParams.bIsVisible]() { return bIsVisible.Get(); })
							),
							NAME_None,
							EUserInterfaceActionType::ToggleButton);
					}

					for (const FLoudnessMetricRef& LoudnessMetricRef : LoudnessMetrics.Get())
					{
						MenuBuilder.AddSubMenu(
							LoudnessMetricRef->DisplayName,
							FText(),
							FNewMenuDelegate::CreateSPLambda(LoudnessMetricRef, [&LoudnessMetric = LoudnessMetricRef.Get()](FMenuBuilder& SubMenu)
								{
									SubMenu.BeginSection(NAME_None, LoudnessMetric.DisplayName);

									SubMenu.AddMenuEntry(
										LOCTEXT("LayoutOptions_LoudnessMetric_ShowValue", "Show Value"),
										FText(),
										FSlateIcon(),
										FUIAction(
											LoudnessMetric.OnShowValueToggleRequested,
											FCanExecuteAction::CreateLambda([bCanExecute = LoudnessMetric.OnShowValueToggleRequested.IsBound()]() { return bCanExecute; }),
											FIsActionChecked::CreateLambda([bShowValue = LoudnessMetric.bShowValue]() { return bShowValue.Get(); })),
										NAME_None,
										EUserInterfaceActionType::ToggleButton);

									SubMenu.AddMenuEntry(
										LOCTEXT("LayoutOptions_LoudnessMetric_ShowMeter", "Show Meter"),
										FText(),
										FSlateIcon(),
										FUIAction(
											LoudnessMetric.OnShowMeterToggleRequested,
											FCanExecuteAction::CreateLambda([bCanExecute = LoudnessMetric.OnShowMeterToggleRequested.IsBound()]() { return bCanExecute; }),
											FIsActionChecked::CreateLambda([bShowMeter = LoudnessMetric.bShowMeter]() { return bShowMeter.Get(); })),
										NAME_None,
										EUserInterfaceActionType::ToggleButton);

									if (LoudnessMetric.OnColorChanged.IsBound())
									{
										SubMenu.AddMenuEntry(
											LOCTEXT("LayoutOptions_LoudnessMetric_ValueColor", "Value Color"),
											FText(),
											FSlateIcon(FAudioWidgetsStyle::StyleName, "AudioWidgetsStyle.ColorMixing"),
											FExecuteAction::CreateLambda([
												ParentWidget = FSlateApplication::Get().GetMenuHostWidget().ToWeakPtr(),
												Color = LoudnessMetric.Color,
												OnColorChanged = LoudnessMetric.OnColorChanged,
												OnColorPickerWindowClosed = LoudnessMetric.OnColorPickerWindowClosed]()
												{
													FColorPickerArgs PickerArgs(Color.Get(), OnColorChanged);
													PickerArgs.ParentWidget = ParentWidget.Pin();
													PickerArgs.bUseAlpha = true;
													PickerArgs.OnColorPickerWindowClosed = OnColorPickerWindowClosed;
													OpenColorPicker(PickerArgs);
												}),
											NAME_None,
											EUserInterfaceActionType::Button);
									}

									if (LoudnessMetric.OnResetColorRequested.IsBound())
									{
										SubMenu.AddMenuEntry(
											LOCTEXT("LayoutOptions_LoudnessMetric_ResetColor", "Reset Color"),
											FText(),
											FSlateIcon(FAudioWidgetsStyle::StyleName, "AudioWidgetsStyle.Reset"),
											LoudnessMetric.OnResetColorRequested,
											NAME_None,
											EUserInterfaceActionType::Button);
									}

									SubMenu.EndSection();
								}));
					}

					MenuBuilder.EndSection();
				}

				return MenuBuilder.MakeWidget();
			};

		ToolBarBuilder.AddComboButton(
			FUIAction(),
			FOnGetContent::CreateLambda(MakeOptionsMenu),
			LOCTEXT("OptionsButtonDisplayName", "Options"),
			FText(),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.GameSettings"));

		const auto GetTimerPanelVisibility = [bIsVisible = TimerPanelParams.bIsVisible]() { return (bIsVisible.Get()) ? EVisibility::Visible : EVisibility::Collapsed; };
		const TAttribute<EVisibility> GetNumericValuesPanelVisibility = TAttribute<EVisibility>::CreateSPLambda(NumericValues, [&InNumericValues = NumericValues.Get()]()
			{
				return (!InNumericValues.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
			});

		constexpr float MeterWidth = 79.0f;
		constexpr float MeterMinHeight = 160.0f;

		TSharedRef<SLoudnessMetricTileView> MeterTileView = SNew(SLoudnessMetricTileView)
			.OnGenerateTile_Static(&LoudnessMeterWidgetView_Private::MakeMeterValueTileWidget, LoudnessScaleParams)
			.ListItemsSource(MeterValues)
			.ItemWidth(MeterWidth)
			.ItemAlignment(EListItemAlignment::CenterAligned)
			.SelectionMode(ESelectionMode::None)
			.ScrollbarVisibility(EVisibility::Collapsed);

		MeterTileView->SetItemHeight(TAttribute<float>::CreateLambda([&TileView = *MeterTileView]()
			{
				const int32 NumItems = TileView.GetItems().Num();
				const FVector2f PanelSize = TileView.GetTickSpaceGeometry().GetLocalSize();
				const int32 NumItemsPerLine = FMath::Max(1, FMath::FloorToInt(PanelSize.X / MeterWidth));
				const int32 NumLines = (NumItems + NumItemsPerLine - 1) / NumItemsPerLine;
				const int32 HeightDivisor = FMath::Max(1, NumLines);
				return FMath::Max(PanelSize.Y / HeightDivisor, MeterMinHeight);
			}));

		return SNew(SBorder)
			.Padding(0.0f)
			.BorderImage(&BackgroundBrush)
			[
				SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SOverlay)
							+ SOverlay::Slot()
							[
								SNew(SColorBlock)
									.Color(FStyleColors::Panel.GetSpecifiedColor())
							]
							+ SOverlay::Slot()
							.HAlign(EHorizontalAlignment::HAlign_Right)
							[
								ToolBarBuilder.MakeWidget()
							]
					]
					+ SVerticalBox::Slot()
					.HAlign(EHorizontalAlignment::HAlign_Center)
					.AutoHeight()
					[
						SNew(SBox)
							.Padding(0.0f, 10.0f)
							.Visibility_Lambda(GetTimerPanelVisibility)
							[
								SNew(SHorizontalBox)
									+ SHorizontalBox::Slot()
									.AutoWidth()
									[
										SNew(SBorder)
											.Padding(8.0f, 4.0f)
											[
												SNew(STextBlock)
													.Font(FStyleDefaults::GetFontInfo(10))
													.Text_Lambda([AnalysisTime = TimerPanelParams.AnalysisTime]() { return FText::AsTimespan(AnalysisTime.Get()); })
											]
									]
									+ SHorizontalBox::Slot()
									.AutoWidth()
									[
										SNew(SButton)
											.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
											.OnClicked(TimerPanelParams.OnResetButtonClicked)
											[
												SNew(SImage)
													.Image(FAudioWidgetsStyle::Get().GetBrush("AudioWidgetsStyle.Reset"))
													.ColorAndOpacity(FSlateColor::UseForeground())
													.ToolTipText(LOCTEXT("ResetButtonToolTip", "Reset Long Term loudness analysis"))
											]
									]
							]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(8.0f, 2.0f)
					[
						SNew(SSeparator)
							.Visibility_Lambda(GetTimerPanelVisibility)
							.SeparatorImage(FAppStyle::Get().GetBrush("WhiteBrush"))
							.Orientation(Orient_Horizontal)
							.Thickness(1.0f)
							.ColorAndOpacity(FLinearColor::White.CopyWithNewOpacity(0.25f))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SLoudnessMetricTileView)
							.Visibility(GetNumericValuesPanelVisibility)
							.OnGenerateTile_Static(&LoudnessMeterWidgetView_Private::MakeNumericValueTileWidget, LoudnessScaleParams)
							.ListItemsSource(NumericValues)
							.ItemHeight(60.0f)
							.ItemWidth(60.0f)
							.ItemAlignment(EListItemAlignment::CenterAligned)
							.SelectionMode(ESelectionMode::None)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(8.0f, 2.0f)
					[
						SNew(SSeparator)
							.Visibility(GetNumericValuesPanelVisibility)
							.SeparatorImage(FAppStyle::Get().GetBrush("WhiteBrush"))
							.Orientation(Orient_Horizontal)
							.Thickness(1.0f)
							.ColorAndOpacity(FLinearColor::White.CopyWithNewOpacity(0.25f))
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					[
						MeterTileView
					]
			];
	}

	void FLoudnessMeterWidgetView::AddLoudnessMetric(const FLoudnessMetric& LoudnessMetric)
	{
		FLoudnessMetricRef LoudnessMetricRef = MakeShared<FLoudnessMetric>(LoudnessMetric);
		LoudnessMetrics->Add(LoudnessMetricRef);

		if (LoudnessMetric.bShowValue.Get())
		{
			NumericValues->Add(LoudnessMetricRef);
		}

		if (LoudnessMetric.bShowMeter.Get())
		{
			MeterValues->Add(LoudnessMetricRef);
		}
	}

	void FLoudnessMeterWidgetView::RefreshVisibleLoudnessMetrics()
	{
		for (const FLoudnessMetricRef& LoudnessMetricRef : LoudnessMetrics.Get())
		{
			const bool bShouldShowValue = LoudnessMetricRef->bShowValue.Get();
			const bool bIsShowingValue = NumericValues->Contains(LoudnessMetricRef);
			if (bIsShowingValue != bShouldShowValue)
			{
				if (bShouldShowValue)
				{
					NumericValues->Add(LoudnessMetricRef);
				}
				else
				{
					NumericValues->RemoveSingle(LoudnessMetricRef);
				}
			}

			const bool bShouldShowMeter = LoudnessMetricRef->bShowMeter.Get();
			const bool bIsShowingMeter = MeterValues->Contains(LoudnessMetricRef);
			if (bIsShowingMeter != bShouldShowMeter)
			{
				if (bShouldShowMeter)
				{
					MeterValues->Add(LoudnessMetricRef);
				}
				else
				{
					MeterValues->RemoveSingle(LoudnessMetricRef);
				}
			}
		}
	}
} // namespace AudioWidgets

#undef LOCTEXT_NAMESPACE
