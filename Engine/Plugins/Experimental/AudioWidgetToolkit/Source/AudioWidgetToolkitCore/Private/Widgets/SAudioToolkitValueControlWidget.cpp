// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SAudioToolkitValueControlWidget.h"

#include "WidgetDataProviders/AudioToolkitValueControlProvider.h"
#include "Widgets/SAudioToolkitFillWidget.h"
#include "Widgets/SAudioToolkitValueTextWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

namespace UE::Audio::WidgetToolkit
{
	namespace SAudioToolkitValueControlWidgetPrivate
	{
		// Gap between the interactive element and the label, in slate units.
		constexpr float LabelPadding = 3.0f;

		// Wheel travel per notch on a continuous control, in normalized units, before the modifier multiplier; discrete controls move grid steps instead.
		constexpr float ContinuousWheelStep = 0.01f;
	}

	void SAudioToolkitValueControlWidget::ConstructValueControl(const FValueControlArgs& InArgs, const TSharedRef<SWidget>& InInteractiveWidget)
	{
		OnValueChanged      = InArgs.OnValueChanged;
		OnValueCommitted    = InArgs.OnValueCommitted;
		OnMouseCaptureBegin = InArgs.OnMouseCaptureBegin;
		OnMouseCaptureEnd   = InArgs.OnMouseCaptureEnd;

		// Created before the derived SetSettings. An injected provider outlives this widget, so
		// registrations on it survive Slate rebuilds.
		ValueProvider = InArgs.ValueProvider.IsValid() ? InArgs.ValueProvider : MakeShared<FAudioToolkitValueControlProvider>();

		InteractiveWidget = InInteractiveWidget;

		BackgroundFill = SNew(SAudioToolkitFillWidget)
			.Color(InArgs.BackgroundColor)
			.Visibility(EVisibility::HitTestInvisible);

		ValueLabel = SNew(SAudioToolkitValueTextWidget)
			.OnValueCommitted(this, &SAudioToolkitValueControlWidget::HandleTextCommitted);

		// The label cannot decide hover-only visibility itself: a Hidden widget is not hit-testable, so it
		// could never become hovered again. This always-visible owner evaluates it instead.
		ValueLabel->SetVisibility(MakeAttributeSP(this, &SAudioToolkitValueControlWidget::GetLabelVisibility));
	}

	void SAudioToolkitValueControlWidget::SetBehaviorSettings(const FAudioToolkitValueControlBehaviorSettingsSlate& InBehaviorSettings)
	{
		BehaviorSettings = InBehaviorSettings;

		Mapper.Configure(BehaviorSettings.Mapping, BehaviorSettings.Range, BehaviorSettings.ValueStepSize, BehaviorSettings.CurveExponent);
		OnMappingChanged(Mapper);

		RebuildLayout();

		ValueLabel->SetUnitsText(BehaviorSettings.UnitsText);
		ValueLabel->SetValueTextReadOnly(BehaviorSettings.bLabelReadOnly);
		ValueLabel->SetBackgroundColor(BehaviorSettings.LabelBackgroundColor);

		RefreshLabelGridAndValue();
	}

	void SAudioToolkitValueControlWidget::SetBackground(const FAudioToolkitFillPainterSettings& InFill, float InCornerRadius, const FMargin& InPadding)
	{
		BackgroundFill->SetFillPainterSettings(InFill);
		BackgroundFill->SetCornerRadius(InCornerRadius);

		BackgroundPadding = InPadding;

		RebuildLayout();
	}

	void SAudioToolkitValueControlWidget::SetBackgroundAnimated(bool bInAnimated)
	{
		BackgroundFill->SetAnimatedFill(bInAnimated);
	}

	void SAudioToolkitValueControlWidget::SetInitialValue(float InNormalizedValue)
	{
		ApplyNormalizedValue(InNormalizedValue, EValueSetSource::Programmatic);

		// The one unconditional publish: publishes were held until now, and an injected provider must
		// reflect this widget's value even when it matches the default.
		bValueInitialized = true;
		ValueProvider->Publish(CurrentNormalizedValue);
	}

	void SAudioToolkitValueControlWidget::SetValue(float InNormalizedValue)
	{
		ApplyNormalizedValue(InNormalizedValue, EValueSetSource::Programmatic);
	}

	float SAudioToolkitValueControlWidget::GetValue() const
	{
		return CurrentNormalizedValue;
	}

	void SAudioToolkitValueControlWidget::SetOutputValue(float InOutputValue)
	{
		ApplyNormalizedValue(Mapper.ToNormalized(InOutputValue), EValueSetSource::Programmatic);
	}

	float SAudioToolkitValueControlWidget::GetOutputValue() const
	{
		return CurrentOutputValue;
	}

	void SAudioToolkitValueControlWidget::SetCustomMapping(TFunction<float(float)> InMappingFunction)
	{
		Mapper.SetCustomMapping(MoveTemp(InMappingFunction));
		OnMappingChanged(Mapper);

		// In Custom mapping the mapping function defines the value range, so the label grid, width, and
		// displayed value follow it.
		RefreshLabelGridAndValue();
	}

	int32 SAudioToolkitValueControlWidget::GetStepIndex() const
	{
		return Mapper.GetStepIndex(CurrentOutputValue);
	}

	void SAudioToolkitValueControlWidget::SetStepIndex(int32 InStepIndex)
	{
		ApplyNormalizedValue(Mapper.ToNormalized(Mapper.GetValueForStepIndex(InStepIndex)), EValueSetSource::Programmatic);
	}

	int32 SAudioToolkitValueControlWidget::GetNumSteps() const
	{
		return Mapper.GetNumSteps();
	}

	TSharedRef<IAudioDataValueProvider<float>> SAudioToolkitValueControlWidget::GetValueProvider() const
	{
		return ValueProvider.ToSharedRef();
	}

	bool SAudioToolkitValueControlWidget::ApplyNormalizedValue(float InRawNormalizedValue, EValueSetSource InSource)
	{
		// Absorbs the few-ULP drift of a dB/Hz round trip, so two controls wired to each other settle instead of
		// re-publishing forever, while staying far below a pixel of travel.
		constexpr float ChangeTolerance = 1.0e-6f;

		const float NewOutputValue    = Mapper.ToValue(InRawNormalizedValue);
		const float SnappedNormalized = Mapper.ToNormalized(NewOutputValue);

		// The output value is a function of the normalized one, so the normalized comparison alone detects a change.
		const bool bChanged = !FMath::IsNearlyEqual(SnappedNormalized, CurrentNormalizedValue, ChangeTolerance);

		CurrentOutputValue     = NewOutputValue;
		CurrentNormalizedValue = SnappedNormalized;

		SetElementNormalizedValue(SnappedNormalized);
		ValueLabel->SetValue(NewOutputValue);

		if (bChanged)
		{
			// Published for every source once initialized (held before SetInitialValue); an unchanged value
			// publishes nothing, so bidirectional control-to-control wiring converges after one snap instead of ping-ponging.
			if (bValueInitialized)
			{
				ValueProvider->Publish(SnappedNormalized);
			}

			// Read back rather than the local: a receiver wired back to this widget may have changed it during Publish.
			if (InSource == EValueSetSource::Interaction)
			{
				OnValueChanged.ExecuteIfBound(CurrentNormalizedValue);
			}
		}

		return bChanged;
	}

	void SAudioToolkitValueControlWidget::RebuildLayout()
	{
		using namespace SAudioToolkitValueControlWidgetPrivate;

		// The layout depends only on these three inputs, so matching values keep the built slots as they are.
		const EOrientation Orientation = LayoutOrientation.Get();
		const EAudioToolkitValueControlLabelPosition LabelPosition = BehaviorSettings.LabelPosition;

		if (BuiltLayoutOrientation == Orientation && BuiltLabelPosition == LabelPosition && BuiltBackgroundPadding == BackgroundPadding)
		{
			return;
		}

		BuiltLayoutOrientation = Orientation;
		BuiltLabelPosition     = LabelPosition;
		BuiltBackgroundPadding = BackgroundPadding;

		const bool bVertical   = Orientation == Orient_Vertical;
		const bool bLabelFirst = LabelPosition == EAudioToolkitValueControlLabelPosition::Head;

		TSharedPtr<SWidget> Content;

		if (bVertical)
		{
			const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);

			if (bLabelFirst)
			{
				// Label (above)
				Box->AddSlot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.0f, 0.0f, 0.0f, LabelPadding)
				[
					ValueLabel.ToSharedRef()
				];
			}

			// Interactive element
			Box->AddSlot()
			.FillHeight(1.0f)
			.HAlign(HAlign_Fill)
			[
				InteractiveWidget.ToSharedRef()
			];

			if (!bLabelFirst)
			{
				// Label (below)
				Box->AddSlot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.0f, LabelPadding, 0.0f, 0.0f)
				[
					ValueLabel.ToSharedRef()
				];
			}

			Content = Box;
		}
		else
		{
			const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);

			if (bLabelFirst)
			{
				// Label (left)
				Box->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, LabelPadding, 0.0f)
				[
					ValueLabel.ToSharedRef()
				];
			}

			// Interactive element
			Box->AddSlot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Fill)
			[
				InteractiveWidget.ToSharedRef()
			];

			if (!bLabelFirst)
			{
				// Label (right)
				Box->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(LabelPadding, 0.0f, 0.0f, 0.0f)
				[
					ValueLabel.ToSharedRef()
				];
			}

			Content = Box;
		}

		ChildSlot
		[
			// Background and content layers
			SNew(SOverlay)

			// Background, behind the element and the label
			+ SOverlay::Slot()
			[
				BackgroundFill.ToSharedRef()
			]

			// Element and label
			+ SOverlay::Slot()
			.Padding(BackgroundPadding)
			[
				Content.ToSharedRef()
			]
		];
	}

	void SAudioToolkitValueControlWidget::RefreshLabelGridAndValue()
	{
		const FAudioToolkitValueRange EffectiveRange = Mapper.GetEffectiveRange();

		ValueLabel->SetStepSize(BehaviorSettings.ValueStepSize, EffectiveRange.Start);
		ValueLabel->UpdateWidthForRange(EffectiveRange);

		// Re-derive the displayed value under the current mapping, range, and grid.
		ApplyNormalizedValue(CurrentNormalizedValue, EValueSetSource::Programmatic);
	}

	void SAudioToolkitValueControlWidget::HandleDragStarted()
	{
		bDragInProgress = true;

		OnMouseCaptureBegin.ExecuteIfBound();
	}

	void SAudioToolkitValueControlWidget::HandleDragged(float InRawNormalizedValue)
	{
		ApplyNormalizedValue(InRawNormalizedValue, EValueSetSource::Interaction);
	}

	void SAudioToolkitValueControlWidget::HandleDragFinished()
	{
		bDragInProgress = false;

		OnValueCommitted.ExecuteIfBound(CurrentNormalizedValue);

		OnMouseCaptureEnd.ExecuteIfBound();
	}

	void SAudioToolkitValueControlWidget::HandleWheel(float InWheelDelta, float InStepMultiplier)
	{
		using namespace SAudioToolkitValueControlWidgetPrivate;

		// Gesture events can arrive with a zero delta; without this, the discrete branch would step down.
		if (InWheelDelta == 0.0f)
		{
			return;
		}

		bool bChanged = false;

		if (Mapper.IsDiscrete())
		{
			// Grid steps per notch: the coarse (Shift) multiplier scales the step count; fine cannot go below one step.
			const int32 StepsPerNotch = FMath::Max(1, FMath::RoundToInt(InStepMultiplier));
			const int32 Direction = InWheelDelta > 0.0f ? 1 : -1;
			const int32 TargetStepIndex = GetStepIndex() + Direction * StepsPerNotch;
			const float TargetValue = Mapper.GetValueForStepIndex(TargetStepIndex);

			bChanged = ApplyNormalizedValue(Mapper.ToNormalized(TargetValue), EValueSetSource::Interaction);
		}
		else
		{
			bChanged = ApplyNormalizedValue(CurrentNormalizedValue + FMath::Sign(InWheelDelta) * ContinuousWheelStep * InStepMultiplier, EValueSetSource::Interaction);
		}

		if (bChanged)
		{
			OnValueCommitted.ExecuteIfBound(CurrentNormalizedValue);
		}
	}

	void SAudioToolkitValueControlWidget::HandleTextCommitted(float InTypedValue)
	{
		if (ApplyNormalizedValue(Mapper.ToNormalized(InTypedValue), EValueSetSource::Interaction))
		{
			OnValueCommitted.ExecuteIfBound(CurrentNormalizedValue);
		}
	}

	EVisibility SAudioToolkitValueControlWidget::GetLabelVisibility() const
	{
		if (!BehaviorSettings.ShowLabel.Get(true))
		{
			return EVisibility::Collapsed;
		}
		else if (BehaviorSettings.ShowLabelOnlyOnHover.Get(false) && !IsHovered() && !bDragInProgress && !ValueLabel->HasFocusedDescendants())
		{
			// Hidden, not collapsed, so the layout stays stable while hovering toggles. The drag flag keeps
			// the label up while a drag wanders outside the widget's bounds; a capture query on the element
			// would miss captures held by a descendant (the knob's dial inside its overlay). The focus check
			// keeps it up while the user types into it.
			return EVisibility::Hidden;
		}

		return EVisibility::Visible;
	}
}
