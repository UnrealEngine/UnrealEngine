// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGWidgets/AudioToolkitSliderWidgetUMG.h"

#include "Materials/MaterialInstanceDynamic.h"
#include "Utils/AudioToolkitUMGBehaviorHelpers.h"
#include "Utils/AudioToolkitUMGMaterialHelpers.h"
#include "Widgets/SAudioToolkitSliderWidget.h"

using namespace UE::Audio::WidgetToolkit;

void UAudioToolkitSliderWidget::ReleaseSlateResources(bool bInReleaseChildren)
{
	Super::ReleaseSlateResources(bInReleaseChildren);

	AudioToolkitSliderWidget.Reset();
}

TSharedRef<SWidget> UAudioToolkitSliderWidget::RebuildWidget()
{
	// The persistent provider is injected into every rebuilt slate widget, so receivers registered
	// through the handle keep working across rebuilds.
	AudioToolkitSliderWidget = SNew(SAudioToolkitSliderWidget)
		.Settings(Settings)
		.NormalizedValue(Value)
		.ValueProvider(GetOrCreateValueProvider())
		.OnValueChanged(FOnAudioToolkitValueControlWidgetValueChanged::CreateUObject(this, &UAudioToolkitSliderWidget::HandleValueChanged))
		.OnValueCommitted(FOnAudioToolkitValueControlWidgetValueChanged::CreateUObject(this, &UAudioToolkitSliderWidget::HandleValueCommitted))
		.OnMouseCaptureBegin(FSimpleDelegate::CreateUObject(this, &UAudioToolkitSliderWidget::HandleMouseCaptureBegin))
		.OnMouseCaptureEnd(FSimpleDelegate::CreateUObject(this, &UAudioToolkitSliderWidget::HandleMouseCaptureEnd));

	ValueControlWidget = AudioToolkitSliderWidget;

	return AudioToolkitSliderWidget.ToSharedRef();
}

const FAudioToolkitValueControlBehaviorSettings& UAudioToolkitSliderWidget::GetBehaviorSettings() const
{
	return Settings.Behavior;
}

#if WITH_EDITOR
void UAudioToolkitSliderWidget::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	UMGBehaviorHelpers::ApplyMappingUnitsOnEdit(InPropertyChangedEvent, Settings.Behavior);

	Super::PostEditChangeProperty(InPropertyChangedEvent);
}
#endif

void UAudioToolkitSliderWidget::UpdateWidgetAppearance()
{
	// A material brush is dynamic (repaints to animate, and can be parameter-driven); a plain texture is static.
	// Core is Engine-free and cannot tell them apart, so detect it here and wrap materials in dynamic instances.
	FAudioToolkitSliderWidgetSettings EffectiveSettings = Settings;

	// Layers that do not paint their brush (hidden, or a mode/shape other than Brush) get no dynamic
	// instance and stay out of the animated-fill check, so a stale brush left behind a mode switch never
	// forces per-frame repaints.
	BackgroundDynamicMaterialInstance      = Settings.Background.bShowFill && Settings.Background.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.Background.Brush, BackgroundDynamicMaterialInstance, this) : nullptr;
	BackplateDynamicMaterialInstance       = Settings.Backplate.bShowFill && Settings.Backplate.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.Backplate.Brush, BackplateDynamicMaterialInstance, this) : nullptr;
	TrackBackgroundDynamicMaterialInstance = Settings.TrackBackground.bShowFill && Settings.TrackBackground.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.TrackBackground.Brush, TrackBackgroundDynamicMaterialInstance, this) : nullptr;
	FillDynamicMaterialInstance            = Settings.Fill.bShowFill && Settings.Fill.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.Fill.Brush, FillDynamicMaterialInstance, this) : nullptr;
	HandleDynamicMaterialInstance          = Settings.HandleShape == EAudioWidgetToolkitHandleShape::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.HandleBrush, HandleDynamicMaterialInstance, this) : nullptr;

	UMGMaterialHelpers::SetHorizontalMaterialParameter({ BackgroundDynamicMaterialInstance, BackplateDynamicMaterialInstance, TrackBackgroundDynamicMaterialInstance, FillDynamicMaterialInstance, HandleDynamicMaterialInstance }, Settings.Orientation);

	AudioToolkitSliderWidget->SetSettings(EffectiveSettings);
	AudioToolkitSliderWidget->SetBackgroundAnimated(BackgroundDynamicMaterialInstance != nullptr);
	AudioToolkitSliderWidget->SetAnimatedFill(BackplateDynamicMaterialInstance || TrackBackgroundDynamicMaterialInstance || FillDynamicMaterialInstance);
	AudioToolkitSliderWidget->SetAnimatedHandle(HandleDynamicMaterialInstance != nullptr);

	Super::UpdateWidgetAppearance();
}
