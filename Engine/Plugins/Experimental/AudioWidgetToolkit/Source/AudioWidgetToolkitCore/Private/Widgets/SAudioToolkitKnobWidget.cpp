// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SAudioToolkitKnobWidget.h"

#include "Widgets/SAudioToolkitKnobDialWidget.h"

namespace UE::Audio::WidgetToolkit
{
	void SAudioToolkitKnobWidget::Construct(const FArguments& InArgs)
	{
		KnobDial = SNew(SAudioToolkitKnobDialWidget)
			.OnDragStarted(this, &SAudioToolkitKnobWidget::HandleDragStarted)
			.OnDragged(this, &SAudioToolkitKnobWidget::HandleDragged)
			.OnDragFinished(this, &SAudioToolkitKnobWidget::HandleDragFinished)
			.OnWheel(this, &SAudioToolkitKnobWidget::HandleWheel)
			.OnResetRequested(this, &SAudioToolkitKnobWidget::HandleResetRequested);

		ConstructValueControl(
			FValueControlArgs{
				.ValueProvider        = InArgs._ValueProvider,
				.Value                = InArgs._Value,
				.OnValueChanged       = InArgs._OnValueChanged,
				.OnValueCommitted     = InArgs._OnValueCommitted,
				.OnMouseCaptureBegin  = InArgs._OnMouseCaptureBegin,
				.OnMouseCaptureEnd    = InArgs._OnMouseCaptureEnd,
				.OnResetToDefault     = InArgs._OnResetToDefault,
				.OnContextMenuOpening = InArgs._OnContextMenuOpening,
				.ValueText            = InArgs._ValueText,
				.OnValueTextCommitted = InArgs._OnValueTextCommitted,
				.BackgroundColor      = InArgs._BackgroundColor,
				.TitleColor           = InArgs._TitleColor,
				.LabelTextColor       = InArgs._LabelTextColor },
			KnobDial.ToSharedRef());

		// Bound colors assigned here survive the SetSettings push below; constants belong in the Settings argument.
		Settings.TrackBackground.Color = InArgs._TrackBackgroundColor;
		Settings.Fill.Color            = InArgs._FillColor;
		Settings.Body.Color            = InArgs._BodyColor;
		Settings.IndicatorColor        = InArgs._IndicatorColor;

		SetSettings(InArgs._Settings);

		SetInitialValue(InArgs._NormalizedValue);
	}

	void SAudioToolkitKnobWidget::SetSettings(const FAudioToolkitKnobWidgetSettings& InSettings)
	{
		Settings.bShowTrack            = InSettings.bShowTrack;
		Settings.TrackThickness        = InSettings.TrackThickness;
		Settings.TrackToBodyOffset     = InSettings.TrackToBodyOffset;
		Settings.ArcStartAngle         = InSettings.ArcStartAngle;
		Settings.ArcSweepAngle         = InSettings.ArcSweepAngle;
		Settings.bShowTicks            = InSettings.bShowTicks;
		Settings.NumTickIntervals      = InSettings.NumTickIntervals;
		Settings.MajorTickInterval     = InSettings.MajorTickInterval;
		Settings.TickLength            = InSettings.TickLength;
		Settings.TickToTrackOffset     = InSettings.TickToTrackOffset;
		Settings.MajorTickThickness    = InSettings.MajorTickThickness;
		Settings.MinorTickThickness    = InSettings.MinorTickThickness;
		Settings.MajorTickColor        = InSettings.MajorTickColor;
		Settings.MinorTickColor        = InSettings.MinorTickColor;
		Settings.BodySize              = InSettings.BodySize;
		Settings.BodyOutlineColor      = InSettings.BodyOutlineColor;
		Settings.BodyOutlineThickness  = InSettings.BodyOutlineThickness;
		Settings.IndicatorShape        = InSettings.IndicatorShape;
		Settings.IndicatorSize         = InSettings.IndicatorSize;
		Settings.IndicatorCornerRadius = InSettings.IndicatorCornerRadius;
		Settings.IndicatorRadialOffset = InSettings.IndicatorRadialOffset;
		Settings.IndicatorBrush        = InSettings.IndicatorBrush;
		Settings.DesiredSize           = InSettings.DesiredSize;

		SetBackground(InSettings.Background, InSettings.BackgroundCornerRadius, InSettings.BackgroundPadding);

		Settings.TrackBackground.SetFrom(InSettings.TrackBackground);
		Settings.Fill.SetFrom(InSettings.Fill);
		Settings.Body.SetFrom(InSettings.Body);

		if (!Settings.IndicatorColor.IsBound())
		{
			Settings.IndicatorColor = InSettings.IndicatorColor;
		}

		KnobDial->SetVisualSettings(Settings);

		// The knob has no orientation; the base's layout stays vertical (label above or below the dial).
		SetBehaviorSettings(FAudioToolkitValueControlBehaviorSettingsSlate::MakeFrom(InSettings.Behavior, InSettings.Title, InSettings.Interaction));
	}

	void SAudioToolkitKnobWidget::SetAnimatedFill(bool bInAnimatedFill)
	{
		KnobDial->SetAnimatedFill(bInAnimatedFill);
	}

	void SAudioToolkitKnobWidget::SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill)
	{
		KnobDial->SetProceduralFill(InProceduralFill);
	}

	void SAudioToolkitKnobWidget::SetElementNormalizedValue(float InNormalizedValue)
	{
		KnobDial->SetNormalizedValue(InNormalizedValue);
	}
}
