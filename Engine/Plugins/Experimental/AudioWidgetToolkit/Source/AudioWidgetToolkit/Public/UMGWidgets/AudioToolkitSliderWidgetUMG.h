// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Settings/AudioToolkitSliderWidgetSettings.h"
#include "UMGWidgets/AudioToolkitValueControlWidgetUMG.h"

#include "AudioToolkitSliderWidgetUMG.generated.h"

#define UE_API AUDIOWIDGETTOOLKIT_API

namespace UE::Audio::WidgetToolkit
{
	class SAudioToolkitSliderWidget;
}

UCLASS(AutoExpandCategories = ("Style|Background", "Style|Backplate", "Style|Track Background", "Style|Track", "Style|Handle", "Style|Title", "Style|Label"), MinimalAPI)
class UAudioToolkitSliderWidget : public UAudioToolkitValueControlWidget
{
	GENERATED_BODY()

public:
	// Settings.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ShowOnlyInnerProperties))
	FAudioToolkitSliderWidgetSettings Settings;

	// UVisual interface overrides
	UE_API virtual void ReleaseSlateResources(bool bInReleaseChildren) override;

#if WITH_EDITOR
	// UObject interface overrides
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif

protected:
	// UWidget interface overrides
	UE_API virtual TSharedRef<SWidget> RebuildWidget() override;

	// UAudioToolkitValueControlWidget interface overrides
	UE_API virtual const FAudioToolkitValueControlBehaviorSettings& GetBehaviorSettings() const override;

	// Applies settings to the slate widget, wrapping material brushes (fill layers + handle) in per-widget
	// dynamic instances; the base then adapts the resolved mapping curve.
	UE_API virtual void UpdateWidgetAppearance() override;

	// Dynamic instances wrapping the layers' assigned material brushes, so parameter changes stay isolated per widget.
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Material")
	TObjectPtr<UMaterialInstanceDynamic> BackgroundDynamicMaterialInstance;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Material")
	TObjectPtr<UMaterialInstanceDynamic> BackplateDynamicMaterialInstance;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Material")
	TObjectPtr<UMaterialInstanceDynamic> TrackBackgroundDynamicMaterialInstance;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Material")
	TObjectPtr<UMaterialInstanceDynamic> HandleDynamicMaterialInstance;

	TSharedPtr<UE::Audio::WidgetToolkit::SAudioToolkitSliderWidget> AudioToolkitSliderWidget;
};

#undef UE_API
