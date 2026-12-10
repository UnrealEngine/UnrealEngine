// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SAudioToolkitSliderWidget.h"

#include "Widgets/SAudioToolkitSliderBarWidget.h"

namespace UE::Audio::WidgetToolkit
{
	void SAudioToolkitSliderWidget::Construct(const FArguments& InArgs)
	{
		SliderBar = SNew(SAudioToolkitSliderBarWidget)
			.BackplateColor(InArgs._BackplateColor)
			.TrackBackgroundColor(InArgs._TrackBackgroundColor)
			.FillColor(InArgs._FillColor)
			.OnDragStarted(this, &SAudioToolkitSliderWidget::HandleDragStarted)
			.OnDragged(this, &SAudioToolkitSliderWidget::HandleDragged)
			.OnDragFinished(this, &SAudioToolkitSliderWidget::HandleDragFinished)
			.OnWheel(this, &SAudioToolkitSliderWidget::HandleWheel)
			.OnResetRequested(this, &SAudioToolkitSliderWidget::HandleResetRequested);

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
			SliderBar.ToSharedRef());

		// A bound color assigned here survives the SetSettings push below; constants belong in the Settings argument.
		Settings.HandleColor = InArgs._HandleColor;

		SetSettings(InArgs._Settings);

		SetInitialValue(InArgs._NormalizedValue);
	}

	void SAudioToolkitSliderWidget::SetSettings(const FAudioToolkitSliderWidgetSettings& InSettings)
	{
		// Sizes clamp to zero: Blueprint sets bypass the properties' ClampMin, and the layout math assumes non-negative sizes.
		Settings.BackplateSize         = InSettings.BackplateSize.ComponentMax(FVector2D::ZeroVector);
		Settings.BackplateCornerRadius = InSettings.BackplateCornerRadius;
		Settings.TrackSize             = InSettings.TrackSize.ComponentMax(FVector2D::ZeroVector);
		Settings.TrackCornerRadius     = InSettings.TrackCornerRadius;
		Settings.HandleShape           = InSettings.HandleShape;
		Settings.HandleSize            = InSettings.HandleSize.ComponentMax(FVector2D::ZeroVector);
		Settings.HandleCornerRadius    = InSettings.HandleCornerRadius;
		Settings.HandleBrush           = InSettings.HandleBrush;
		Settings.DesiredSize           = InSettings.DesiredSize.ComponentMax(FVector2D::ZeroVector);

		if (!Settings.HandleColor.IsBound())
		{
			Settings.HandleColor = InSettings.HandleColor;
		}

		if (!Settings.Orientation.IsBound())
		{
			Settings.Orientation = InSettings.Orientation;
		}

		SliderBar->SetVisualSettings(Settings);
		SliderBar->SetFillSettings(InSettings.Backplate, InSettings.TrackBackground, InSettings.Fill);
		SliderBar->SetRulerSettings(InSettings.Ruler, InSettings.Behavior.UnitsText);

		// The base's layout follows the slider's travel orientation; assigned before the background and behavior pushes,
		// which re-slot the layout.
		LayoutOrientation = Settings.Orientation;

		SetBackground(InSettings.Background, InSettings.BackgroundCornerRadius, InSettings.BackgroundPadding);

		SetBehaviorSettings(FAudioToolkitValueControlBehaviorSettingsSlate::MakeFrom(InSettings.Behavior, InSettings.Title, InSettings.Interaction));
	}

	void SAudioToolkitSliderWidget::SetAnimatedFill(bool bInAnimatedFill)
	{
		SliderBar->SetAnimatedFill(bInAnimatedFill);
	}

	void SAudioToolkitSliderWidget::SetAnimatedHandle(bool bInAnimatedHandle)
	{
		SliderBar->SetAnimatedHandle(bInAnimatedHandle);
	}

	void SAudioToolkitSliderWidget::SetProceduralFill(const TSharedPtr<IAudioToolkitProceduralFill>& InProceduralFill)
	{
		SliderBar->SetProceduralFill(InProceduralFill);
	}

	void SAudioToolkitSliderWidget::SetElementNormalizedValue(float InNormalizedValue)
	{
		SliderBar->SetNormalizedValue(InNormalizedValue);
	}

	void SAudioToolkitSliderWidget::OnMappingChanged(const FAudioToolkitValueMapper& InMapper)
	{
		SliderBar->SetRulerMapper(InMapper);
	}
}
