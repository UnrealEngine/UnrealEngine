// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SAudioToolkitMeterWidget.h"

#include "DSP/Dsp.h"
#include "Layout/ArrangedChildren.h"
#include "WidgetDataProviders/AudioToolkitValueControlProvider.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/SAudioToolkitFillWidget.h"
#include "Widgets/SAudioToolkitMeterBarWidget.h"
#include "Widgets/SAudioToolkitRulerWidget.h"
#include "Widgets/SAudioToolkitValueTextWidget.h"
#include "Widgets/SOverlay.h"

namespace UE::Audio::WidgetToolkit
{
	namespace SAudioToolkitMeterWidgetPrivate
	{
		// Centers its content on its own geometry, letting it overflow by up to OverflowRoom on each side when it does
		// not fit, so a readout wider than a thin bar spills over the ruler instead of being squeezed to the bar width.
		class SMeterReadoutPanel : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SMeterReadoutPanel) {}
				SLATE_ATTRIBUTE(FMargin, OverflowRoom)
				SLATE_DEFAULT_SLOT(FArguments, Content)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				OverflowRoom = InArgs._OverflowRoom;

				ChildSlot
				[
					InArgs._Content.Widget
				];
			}

			// SWidget interface overrides
			// Reports only the extent the overflow room cannot absorb, so a readout wider than a thin bar does not widen the bar's cell.
			virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override
			{
				const FMargin Room = OverflowRoom.Get(FMargin(0.0f));
				const FVector2D ContentSize = SCompoundWidget::ComputeDesiredSize(InLayoutScaleMultiplier);

				return FVector2D(FMath::Max(ContentSize.X - Room.Left - Room.Right, 0.0), FMath::Max(ContentSize.Y - Room.Top - Room.Bottom, 0.0));
			}

			virtual void OnArrangeChildren(const FGeometry& InAllottedGeometry, FArrangedChildren& OutArrangedChildren) const override
			{
				const TSharedRef<SWidget>& Content = ChildSlot.GetWidget();

				if (!OutArrangedChildren.Accepts(Content->GetVisibility()))
				{
					return;
				}

				const FMargin Room = OverflowRoom.Get(FMargin(0.0f));
				const FVector2D LocalSize = InAllottedGeometry.GetLocalSize();
				const FVector2D ContentDesiredSize = Content->GetDesiredSize();
				const FSpan Horizontal = CenterWithOverflow(static_cast<float>(ContentDesiredSize.X), static_cast<float>(LocalSize.X), Room.Left, Room.Right);
				const FSpan Vertical = CenterWithOverflow(static_cast<float>(ContentDesiredSize.Y), static_cast<float>(LocalSize.Y), Room.Top, Room.Bottom);

				OutArrangedChildren.AddWidget(InAllottedGeometry.MakeChild(Content, FVector2D(Horizontal.Size, Vertical.Size), FSlateLayoutTransform(FVector2D(Horizontal.Offset, Vertical.Offset))));
			}

		private:
			struct FSpan
			{
				float Offset = 0.0f;
				float Size   = 0.0f;
			};

			// Shrinks the extent only past the available length plus both rooms, then shifts it off center only as far
			// as needed to stay within them.
			static FSpan CenterWithOverflow(float InDesiredSize, float InAvailableSize, float InLeadingRoom, float InTrailingRoom)
			{
				const float Size = FMath::Min(InDesiredSize, InAvailableSize + InLeadingRoom + InTrailingRoom);
				const float CenteredOffset = 0.5f * (InAvailableSize - Size);

				return FSpan{
					.Offset = FMath::Clamp(CenteredOffset, -InLeadingRoom, InAvailableSize + InTrailingRoom - Size),
					.Size   = Size };
			}

			TAttribute<FMargin> OverflowRoom;
		};

		float SanitizeNormalizedValue(float InNormalizedValue)
		{
			return FMath::IsFinite(InNormalizedValue) ? FMath::Clamp(InNormalizedValue, 0.0f, 1.0f) : 0.0f;
		}

		// The level is linear amplitude: Decibels reads it in dB, so -60 dBFS shows -60; other mappings take it as the bar's travel.
		float LevelToNormalized(const FAudioToolkitValueMapper& InMapper, float InLevel)
		{
			return InMapper.GetMapping() == EAudioToolkitValueMapping::Decibels ? InMapper.ToNormalized(::Audio::ConvertToDecibels(InLevel)) : InLevel;
		}

		// Inverse of LevelToNormalized for a value typed into the readout, clamped and snapped to the range first.
		float ValueToLevel(const FAudioToolkitValueMapper& InMapper, float InValue)
		{
			const float Normalized = InMapper.ToNormalized(InValue);

			return InMapper.GetMapping() == EAudioToolkitValueMapping::Decibels ? ::Audio::ConvertToLinear(InMapper.ToValue(Normalized)) : Normalized;
		}
	}

	void SAudioToolkitMeterWidget::Construct(const FArguments& InArgs)
	{
		using namespace SAudioToolkitMeterWidgetPrivate;

		OnValueCommitted = InArgs._OnValueCommitted;

		// An injected provider outlives this widget, so registrations on it survive Slate rebuilds.
		ValueProvider = InArgs._ValueProvider.IsValid() ? InArgs._ValueProvider : MakeShared<FAudioToolkitValueControlProvider>();

		BackgroundFill = SNew(SAudioToolkitFillWidget)
			.Visibility(EVisibility::HitTestInvisible);

		Bar = SNew(SAudioToolkitMeterBarWidget);

		Ruler = SNew(SAudioToolkitRulerWidget);

		ValueLabel = SNew(SAudioToolkitValueTextWidget)
			.OnValueCommitted(this, &SAudioToolkitMeterWidget::HandleTextCommitted);

		// The label cannot decide hover-only visibility itself: a Hidden widget is not hit-testable, so it could never
		// become hovered again. This always-visible owner evaluates it instead.
		ReadoutPanel = SNew(SMeterReadoutPanel)
			.OverflowRoom(this, &SAudioToolkitMeterWidget::GetReadoutOverflowRoom)
			.Visibility(this, &SAudioToolkitMeterWidget::GetLabelVisibility)
			[
				ValueLabel.ToSharedRef()
			];

		// Assigned before the settings push, so its first publish carries the initial level.
		CurrentNormalizedValue = SanitizeNormalizedValue(InArgs._Value);

		SetSettings(InArgs._Settings);
	}

	void SAudioToolkitMeterWidget::SetSettings(const FAudioToolkitMeterWidgetSettings& InSettings)
	{
		BehaviorSettings = FAudioToolkitValueControlBehaviorSettingsSlate::MakeFrom(InSettings.Behavior);
		bLabelDisplaysPeak = InSettings.bLabelDisplaysPeak;

		BackgroundFill->SetFillPainterSettings(InSettings.Background);
		BackgroundFill->SetCornerRadius(InSettings.BackgroundCornerRadius);
		BackgroundPadding = InSettings.BackgroundPadding;

		Bar->SetSettings(InSettings);

		Ruler->SetSettings(InSettings.Ruler);
		Ruler->SetOrientation(InSettings.Orientation);
		Ruler->SetUnitsText(BehaviorSettings.UnitsText);

		// A typed value commits a level, never a peak, so a readout showing the peak takes no input.
		ValueLabel->SetUnitsText(BehaviorSettings.UnitsText);
		ValueLabel->SetValueTextReadOnly(BehaviorSettings.bLabelReadOnly || bLabelDisplaysPeak);
		ValueLabel->SetBackgroundColor(BehaviorSettings.LabelBackgroundColor);
		ValueLabel->SetPadding(BehaviorSettings.LabelPadding);
		ValueLabel->SetTextColor(BehaviorSettings.LabelTextColor);
		ValueLabel->SetTextFont(ValueControlSettingsUtils::ResolveTextFont(BehaviorSettings.LabelFont));

		RebuildLayout(InSettings);

		Mapper.Configure(BehaviorSettings.Mapping, BehaviorSettings.Range, BehaviorSettings.ValueStepSize, BehaviorSettings.CurveExponent);

		HandleMappingChanged();
	}

	void SAudioToolkitMeterWidget::SetValue(float InNormalizedValue)
	{
		using namespace SAudioToolkitMeterWidgetPrivate;

		const float NormalizedValue = SanitizeNormalizedValue(InNormalizedValue);

		if (NormalizedValue == CurrentNormalizedValue)
		{
			return;
		}

		CurrentNormalizedValue = NormalizedValue;

		RefreshDisplayedValue();
	}

	void SAudioToolkitMeterWidget::SetPeakValue(float InNormalizedPeak)
	{
		using namespace SAudioToolkitMeterWidgetPrivate;

		// The envelope publishes the peak every delivery, and it stays constant through the hold.
		const float NormalizedPeak = SanitizeNormalizedValue(InNormalizedPeak);

		if (NormalizedPeak == CurrentNormalizedPeak)
		{
			return;
		}

		CurrentNormalizedPeak = NormalizedPeak;

		RefreshDisplayedValue();
	}

	void SAudioToolkitMeterWidget::SetClippingValue(float InNormalizedClipping)
	{
		using namespace SAudioToolkitMeterWidgetPrivate;

		const float NormalizedClipping = SanitizeNormalizedValue(InNormalizedClipping);

		if (NormalizedClipping == CurrentNormalizedClipping)
		{
			return;
		}

		CurrentNormalizedClipping = NormalizedClipping;

		RefreshDisplayedValue();
	}

	void SAudioToolkitMeterWidget::SetCustomMapping(TFunction<float(float)> InMappingFunction)
	{
		Mapper.SetCustomMapping(MoveTemp(InMappingFunction));

		HandleMappingChanged();
	}

	void SAudioToolkitMeterWidget::SetAnimatedFill(bool bInAnimatedFill)
	{
		Bar->SetAnimatedFill(bInAnimatedFill);
	}

	void SAudioToolkitMeterWidget::SetBackgroundAnimated(bool bInAnimated)
	{
		BackgroundFill->SetAnimatedFill(bInAnimated);
	}

	void SAudioToolkitMeterWidget::SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill)
	{
		Bar->SetProceduralFill(InProceduralFill);
	}

	TSharedRef<IAudioDataValueProvider<float>> SAudioToolkitMeterWidget::GetValueProvider() const
	{
		return ValueProvider.ToSharedRef();
	}

	void SAudioToolkitMeterWidget::RebuildLayout(const FAudioToolkitMeterWidgetSettings& InSettings)
	{
		// Gap between the bar and the readout, in slate units.
		constexpr float LabelPadding = 6.0f;

		const EOrientation Orientation = InSettings.Orientation;
		const EAudioToolkitRulerSide RulerSide = InSettings.Ruler.Side;
		const EAudioToolkitValueControlLabelPosition LabelPosition = BehaviorSettings.LabelPosition;

		if (BuiltOrientation == Orientation && BuiltRulerSide == RulerSide && BuiltLabelPosition == LabelPosition)
		{
			return;
		}

		BuiltOrientation   = Orientation;
		BuiltRulerSide     = RulerSide;
		BuiltLabelPosition = LabelPosition;

		// A 3x3 grid with the bar in the center cell. The ruler takes the cell beside the bar, so it shares the bar's
		// travel length and needs no insets; the readout takes the cell along the travel axis, so it centers on the bar
		// alone rather than on bar plus ruler.
		const int32 RulerCell = RulerSide == EAudioToolkitRulerSide::LeftOrTop ? 0 : 2;
		const bool bLabelFirst = LabelPosition == EAudioToolkitValueControlLabelPosition::Head;
		const int32 LabelCell = bLabelFirst ? 0 : 2;
		const float LeadingPadding = bLabelFirst ? 0.0f : LabelPadding;
		const float TrailingPadding = bLabelFirst ? LabelPadding : 0.0f;

		const TSharedRef<SGridPanel> Grid = SNew(SGridPanel)
			.FillColumn(1, 1.0f)
			.FillRow(1, 1.0f);

		// Bar
		Grid->AddSlot(1, 1)
		[
			Bar.ToSharedRef()
		];

		if (Orientation == Orient_Vertical)
		{
			// Ruler (left or right of the bar)
			Grid->AddSlot(RulerCell, 1)
			[
				Ruler.ToSharedRef()
			];

			// Readout (above or below the bar)
			Grid->AddSlot(1, LabelCell)
			.Padding(0.0f, LeadingPadding, 0.0f, TrailingPadding)
			[
				ReadoutPanel.ToSharedRef()
			];
		}
		else
		{
			// Ruler (above or below the bar)
			Grid->AddSlot(1, RulerCell)
			[
				Ruler.ToSharedRef()
			];

			// Readout (left or right of the bar)
			Grid->AddSlot(LabelCell, 1)
			.Padding(LeadingPadding, 0.0f, TrailingPadding, 0.0f)
			[
				ReadoutPanel.ToSharedRef()
			];
		}

		ChildSlot
		[
			SNew(SOverlay)

			// Background, behind the bar, the ruler, and the readout
			+ SOverlay::Slot()
			[
				BackgroundFill.ToSharedRef()
			]

			// Bar, ruler, and readout
			+ SOverlay::Slot()
			.Padding(MakeAttributeSP(this, &SAudioToolkitMeterWidget::GetContentPadding))
			[
				Grid
			]
		];
	}

	void SAudioToolkitMeterWidget::HandleMappingChanged()
	{
		const FAudioToolkitValueRange EffectiveRange = Mapper.GetEffectiveRange();

		Ruler->SetMapper(Mapper);

		ValueLabel->SetStepSize(BehaviorSettings.ValueStepSize, EffectiveRange.Start);
		ValueLabel->UpdateWidthForRange(EffectiveRange);

		RefreshDisplayedValue();
	}

	void SAudioToolkitMeterWidget::RefreshDisplayedValue()
	{
		using namespace SAudioToolkitMeterWidgetPrivate;

		// Snapped through the mapping like the value controls, so a discrete grid shows the grid value it lands on.
		const float OutputValue = Mapper.ToValue(LevelToNormalized(Mapper, CurrentNormalizedValue));
		const float SnappedNormalizedValue = Mapper.ToNormalized(OutputValue);
		const float PeakOutputValue = Mapper.ToValue(LevelToNormalized(Mapper, CurrentNormalizedPeak));
		const float ClippingOutputValue = Mapper.ToValue(LevelToNormalized(Mapper, CurrentNormalizedClipping));

		Bar->SetValue(SnappedNormalizedValue);
		Bar->SetPeakValue(Mapper.ToNormalized(PeakOutputValue));
		Bar->SetClippingValue(Mapper.ToNormalized(ClippingOutputValue));
		ValueLabel->SetValue(bLabelDisplaysPeak ? PeakOutputValue : OutputValue);

		const bool bPositionChanged = !PublishedNormalizedValue.IsSet() || !FMath::IsNearlyEqual(PublishedNormalizedValue.GetValue(), SnappedNormalizedValue);

		if (bPositionChanged)
		{
			PublishedNormalizedValue = SnappedNormalizedValue;
			ValueProvider->Publish(SnappedNormalizedValue);
		}
	}

	void SAudioToolkitMeterWidget::HandleTextCommitted(float InTypedValue)
	{
		using namespace SAudioToolkitMeterWidgetPrivate;

		SetValue(ValueToLevel(Mapper, InTypedValue));

		OnValueCommitted.ExecuteIfBound(CurrentNormalizedValue);
	}

	EVisibility SAudioToolkitMeterWidget::GetLabelVisibility() const
	{
		if (!BehaviorSettings.ShowLabel.Get(true))
		{
			return EVisibility::Collapsed;
		}
		else if (BehaviorSettings.ShowLabelOnlyOnHover.Get(false) && !IsHovered())
		{
			// Hidden, not collapsed, so the layout stays stable while hovering toggles.
			return EVisibility::Hidden;
		}

		return EVisibility::Visible;
	}

	FMargin SAudioToolkitMeterWidget::GetContentPadding() const
	{
		// The readout's row (or column) already leaves room beside the bar end it sits at, unless it is collapsed.
		const float Overhang = Ruler->GetLabelOverhang();
		const bool bLabelTakesRoom = GetLabelVisibility() != EVisibility::Collapsed;
		const bool bLabelAtHead = BuiltLabelPosition == EAudioToolkitValueControlLabelPosition::Head;
		const float HeadPadding = bLabelTakesRoom && bLabelAtHead ? 0.0f : Overhang;
		const float TailPadding = bLabelTakesRoom && !bLabelAtHead ? 0.0f : Overhang;

		// Head is the top of a vertical meter and the left of a horizontal one.
		const FMargin OverhangPadding = BuiltOrientation.Get(Orient_Vertical) == Orient_Vertical ? FMargin(0.0f, HeadPadding, 0.0f, TailPadding) : FMargin(HeadPadding, 0.0f, TailPadding, 0.0f);

		return BackgroundPadding + OverhangPadding;
	}

	FMargin SAudioToolkitMeterWidget::GetReadoutOverflowRoom() const
	{
		// The ruler's cell is the only room beside the bar; the opposite cell is empty and zero-sized.
		const bool bVertical = BuiltOrientation.Get(Orient_Vertical) == Orient_Vertical;
		const FVector2D RulerSize = Ruler->GetDesiredSize();
		const float RulerCrossSize = static_cast<float>(bVertical ? RulerSize.X : RulerSize.Y);
		const bool bRulerLeading = BuiltRulerSide == EAudioToolkitRulerSide::LeftOrTop;
		const float LeadingRoom = bRulerLeading ? RulerCrossSize : 0.0f;
		const float TrailingRoom = bRulerLeading ? 0.0f : RulerCrossSize;

		return bVertical ? FMargin(LeadingRoom, 0.0f, TrailingRoom, 0.0f) : FMargin(0.0f, LeadingRoom, 0.0f, TrailingRoom);
	}
}
