// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/Widget.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Settings/AudioToolkitFillWidgetSettings.h"
#include "Templates/SharedPointer.h"

#include "AudioToolkitFillWidgetUMG.generated.h"

#define UE_API AUDIOWIDGETTOOLKIT_API

namespace UE::Audio::WidgetToolkit
{
	class SAudioToolkitFillWidget;
}

class UMaterialInstanceDynamic;

UCLASS(AutoExpandCategories = ("Style"), MinimalAPI)
class UAudioToolkitFillWidget : public UWidget
{
	GENERATED_BODY()

public:
	// Fill style plus the widget-level values (fill amount, orientation, corner radius).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = "SetSettings", Category = "Style", meta = (ShowOnlyInnerProperties))
	FAudioToolkitFillWidgetSettings FillWidgetSettings;

	// Applies new settings and pushes them to the Slate widget immediately.
	UFUNCTION(BlueprintSetter, Category = "Audio Toolkit Fill Widget")
	UE_API void SetSettings(const FAudioToolkitFillWidgetSettings& InFillWidgetSettings);

	// Applies new fill painter settings and pushes them to the Slate widget immediately.
	UFUNCTION(BlueprintSetter, Category = "Audio Toolkit Fill Widget")
	UE_API void SetFillPainterSettings(const FAudioToolkitFillPainterSettings& InFillPainterSettings);

	// UWidget interface overrides
	UE_API virtual void SynchronizeProperties() override;

	// UVisual interface overrides
	UE_API virtual void ReleaseSlateResources(bool bInReleaseChildren) override;

#if WITH_EDITOR
	UE_API virtual const FText GetPaletteCategory() override;
#endif

protected:
	// UWidget interface overrides
	UE_API virtual TSharedRef<SWidget> RebuildWidget() override;

	// Applies the current appearance to the slate widget, wrapping a material fill brush in a per-widget dynamic instance.
	UE_API void UpdateWidgetAppearance();

	// Dynamic instance wrapping the assigned material brush, so its scalar parameters can be driven per widget.
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Material")
	TObjectPtr<UMaterialInstanceDynamic> FillDynamicMaterialInstance;

	TSharedPtr<UE::Audio::WidgetToolkit::SAudioToolkitFillWidget> AudioToolkitFillWidget;
};

#undef UE_API
