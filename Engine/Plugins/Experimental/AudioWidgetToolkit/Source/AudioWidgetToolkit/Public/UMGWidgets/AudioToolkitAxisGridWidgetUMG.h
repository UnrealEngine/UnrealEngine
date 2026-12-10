// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/Widget.h"
#include "Settings/AudioToolkitAxisGridWidgetSettings.h"

#include "AudioToolkitAxisGridWidgetUMG.generated.h"

#define UE_API AUDIOWIDGETTOOLKIT_API

namespace UE::Audio::WidgetToolkit
{
	class SAudioToolkitAxisGridWidget;
}

UCLASS(MinimalAPI)
class UAudioToolkitAxisGridWidget : public UWidget
{
	GENERATED_BODY()

public:
	// Settings
	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = "SetSettings", Category = "Settings", meta = (ShowOnlyInnerProperties))
	FAudioToolkitAxisGridWidgetSettings Settings;

	// Applies new settings and pushes them to the Slate widget immediately.
	UFUNCTION(BlueprintSetter, Category = "Audio Toolkit Axis Grid Widget")
	UE_API void SetSettings(const FAudioToolkitAxisGridWidgetSettings& InSettings);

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

	TSharedPtr<UE::Audio::WidgetToolkit::SAudioToolkitAxisGridWidget> AudioToolkitAxisGridWidget;
};

#undef UE_API
