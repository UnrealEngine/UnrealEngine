// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGWidgets/AudioToolkitKnobWidgetUMG.h"

#include "Utils/AudioToolkitUMGBehaviorHelpers.h"
#include "Utils/AudioToolkitUMGMaterialHelpers.h"
#include "Widgets/SAudioToolkitKnobWidget.h"

using namespace UE::Audio::WidgetToolkit;

void UAudioToolkitKnobWidget::ReleaseSlateResources(bool bInReleaseChildren)
{
	Super::ReleaseSlateResources(bInReleaseChildren);

	AudioToolkitKnobWidget.Reset();
}

TSharedRef<SWidget> UAudioToolkitKnobWidget::RebuildWidget()
{
	// The persistent provider is injected into every rebuilt slate widget, so receivers registered
	// through the handle keep working across rebuilds.
	AudioToolkitKnobWidget = SNew(SAudioToolkitKnobWidget)
		.Settings(Settings)
		.NormalizedValue(Value)
		.ValueProvider(GetOrCreateValueProvider())
		.OnValueChanged(FOnAudioToolkitValueControlWidgetValueChanged::CreateUObject(this, &UAudioToolkitKnobWidget::HandleValueChanged))
		.OnValueCommitted(FOnAudioToolkitValueControlWidgetValueChanged::CreateUObject(this, &UAudioToolkitKnobWidget::HandleValueCommitted))
		.OnMouseCaptureBegin(FSimpleDelegate::CreateUObject(this, &UAudioToolkitKnobWidget::HandleMouseCaptureBegin))
		.OnMouseCaptureEnd(FSimpleDelegate::CreateUObject(this, &UAudioToolkitKnobWidget::HandleMouseCaptureEnd));

	ValueControlWidget = AudioToolkitKnobWidget;

	return AudioToolkitKnobWidget.ToSharedRef();
}

const FAudioToolkitValueControlBehaviorSettings& UAudioToolkitKnobWidget::GetBehaviorSettings() const
{
	return Settings.Behavior;
}

#if WITH_EDITOR
void UAudioToolkitKnobWidget::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	// Switching the shape applies its default size, so the indicator reads correctly right away.
	if (InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FAudioToolkitKnobWidgetSettings, IndicatorShape))
	{
		Settings.IndicatorSize = Settings.IndicatorShape == EAudioWidgetToolkitHandleShape::Brush
			? KnobWidgetSettingsDefaults::IndicatorSizeBrush
			: KnobWidgetSettingsDefaults::IndicatorSizeSolid;
	}

	UMGBehaviorHelpers::ApplyMappingUnitsOnEdit(InPropertyChangedEvent, Settings.Behavior);

	Super::PostEditChangeProperty(InPropertyChangedEvent);
}
#endif

void UAudioToolkitKnobWidget::UpdateWidgetAppearance()
{
	// A material brush is dynamic (repaints to animate, and can be parameter-driven); a plain texture is static.
	// Core is Engine-free and cannot tell them apart, so detect it here and wrap materials in dynamic instances.
	FAudioToolkitKnobWidgetSettings EffectiveSettings = Settings;

	// Layers that do not paint their brush (hidden, or a mode/shape other than Brush) get no dynamic
	// instance and stay out of the animated-fill check, so a stale brush left behind a mode switch never
	// forces per-frame repaints.
	const bool bTrackVisible = KnobWidgetSettingsUtils::IsTrackVisible(Settings);

	BackgroundDynamicMaterialInstance      = Settings.Background.bShowFill && Settings.Background.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.Background.Brush, BackgroundDynamicMaterialInstance, this) : nullptr;
	TrackBackgroundDynamicMaterialInstance = bTrackVisible && Settings.TrackBackground.bShowFill && Settings.TrackBackground.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.TrackBackground.Brush, TrackBackgroundDynamicMaterialInstance, this) : nullptr;
	FillDynamicMaterialInstance            = bTrackVisible && Settings.Fill.bShowFill && Settings.Fill.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.Fill.Brush, FillDynamicMaterialInstance, this) : nullptr;
	BodyDynamicMaterialInstance            = Settings.Body.bShowFill && Settings.Body.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.Body.Brush, BodyDynamicMaterialInstance, this) : nullptr;
	IndicatorDynamicMaterialInstance       = Settings.IndicatorShape == EAudioWidgetToolkitHandleShape::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.IndicatorBrush, IndicatorDynamicMaterialInstance, this) : nullptr;

	UMGMaterialHelpers::SetHorizontalMaterialParameter({ BackgroundDynamicMaterialInstance, TrackBackgroundDynamicMaterialInstance, FillDynamicMaterialInstance, BodyDynamicMaterialInstance, IndicatorDynamicMaterialInstance }, Orient_Vertical);

	AudioToolkitKnobWidget->SetSettings(EffectiveSettings);
	AudioToolkitKnobWidget->SetBackgroundAnimated(BackgroundDynamicMaterialInstance != nullptr);
	AudioToolkitKnobWidget->SetAnimatedFill(TrackBackgroundDynamicMaterialInstance || FillDynamicMaterialInstance || BodyDynamicMaterialInstance || IndicatorDynamicMaterialInstance);

	Super::UpdateWidgetAppearance();
}
