// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/Widget.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "Interfaces/IAudioDataRangeProvider.h"
#include "Interfaces/IAudioToolkitUMGWidgetDataReceiver.h"
#include "Settings/AudioToolkitLoudnessMeterPanelWidgetSettings.h"
#include "Templates/SharedPointer.h"

#include "AudioToolkitLoudnessMeterPanelWidgetUMG.generated.h"

#define UE_API AUDIOWIDGETTOOLKIT_API

namespace UE::Audio::WidgetToolkit
{
	class FAudioToolkitLoudnessProvider;
	class SAudioToolkitLoudnessMeterPanelWidget;
}

class UMaterialInstanceDynamic;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnAudioToolkitLoudnessMeterPanelSettingsChangedEvent, const FAudioToolkitLoudnessMeterPanelWidgetSettings&, NewSettings);

// Loudness numbers and bars against a target, as the Audio Insights loudness meter shows them. Attached to a bus or
// submix samples provider, it measures the loudness of that audio itself.
UCLASS(MinimalAPI)
class UAudioToolkitLoudnessMeterPanelWidget : public UWidget, public IAudioToolkitUMGWidgetDataReceiver
{
	GENERATED_BODY()

public:
	// Settings; edits made from the panel itself (its options menu, drag and drop) are written back here once done.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = "SetSettings", Category = "Settings", meta = (ShowOnlyInnerProperties))
	FAudioToolkitLoudnessMeterPanelWidgetSettings Settings;

	// Fired once an edit from the panel is done and written back to Settings, so the owner can save them.
	UPROPERTY(BlueprintAssignable, Category = "Audio Toolkit Loudness Meter Panel Widget")
	FOnAudioToolkitLoudnessMeterPanelSettingsChangedEvent OnSettingsChanged;

	// Applies new settings and pushes them to the Slate widget immediately.
	UFUNCTION(BlueprintSetter, Category = "Audio Toolkit Loudness Meter Panel Widget")
	UE_API void SetSettings(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings);

	// Starts the loudness analysis over, as the panel's timer reset button does.
	UFUNCTION(BlueprintCallable, Category = "Audio Toolkit Loudness Meter Panel Widget")
	UE_API void ResetAnalysis();

	// IAudioToolkitUMGWidgetDataReceiver interface overrides
	UE_API virtual void AttachToProvider(const TSharedRef<UE::Audio::WidgetToolkit::IAudioDataProviderHandle>& InProvider) override;
	UE_API virtual void DetachProvider() override;

	// UWidget interface overrides
	UE_API virtual void SynchronizeProperties() override;

	// UVisual interface overrides
	UE_API virtual void ReleaseSlateResources(bool bInReleaseChildren) override;

	// UObject interface overrides
	UE_API virtual void BeginDestroy() override;

#if WITH_EDITOR
	UE_API virtual const FText GetPaletteCategory() override;
#endif

protected:
	// UWidget interface overrides
	UE_API virtual TSharedRef<SWidget> RebuildWidget() override;

	// Applies the current appearance to the slate widget, wrapping a material background brush in a per-widget dynamic instance.
	UE_API void UpdateWidgetAppearance();

	UE_API void HandlePanelSettingsChanged(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings);

	// Dynamic instance wrapping the assigned background material brush, so its scalar parameters can be driven per widget.
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Material")
	TObjectPtr<UMaterialInstanceDynamic> BackgroundDynamicMaterialInstance;

	TSharedPtr<UE::Audio::WidgetToolkit::SAudioToolkitLoudnessMeterPanelWidget> AudioToolkitLoudnessMeterPanelWidget;

	// Samples provider (an audio bus or submix tap) the loudness is measured from. Shared-owned to keep it alive; never stopped here.
	TSharedPtr<UE::Audio::WidgetToolkit::IAudioDataRangeProvider<UE::Audio::WidgetToolkit::FAudioToolkitFixedSampledSequenceView>> DataProvider;

	// Measures the samples provider's audio, read once each as a stream receiver; owned here so it outlives Slate rebuilds.
	TSharedPtr<UE::Audio::WidgetToolkit::FAudioToolkitLoudnessProvider> LoudnessProvider;
};

#undef UE_API
