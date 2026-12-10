// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/Widget.h"
#include "Containers/ArrayView.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "Interfaces/IAudioDataRangeProvider.h"
#include "Interfaces/IAudioToolkitUMGWidgetDataReceiver.h"
#include "Settings/AudioToolkitMeterChannel.h"
#include "Settings/AudioToolkitMeterEnvelopeSettings.h"
#include "Settings/AudioToolkitMeterWidgetSettings.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"

#include "AudioToolkitMeterWidgetUMG.generated.h"

#define UE_API AUDIOWIDGETTOOLKIT_API

namespace UE::Audio::WidgetToolkit
{
	class FAudioToolkitSamplesToEnvelopeProvider;
	class SAudioToolkitMeterWidget;
}

class UCurveFloat;
class UMaterialInstanceDynamic;

UCLASS(AutoExpandCategories = ("Style|Background", "Style|Bar Background", "Style|Bar"), MinimalAPI)
class UAudioToolkitMeterWidget : public UWidget, public IAudioToolkitUMGWidgetDataReceiver
{
	GENERATED_BODY()

public:
	// Settings
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ShowOnlyInnerProperties))
	FAudioToolkitMeterWidgetSettings Settings;

	// Controls how audio from an attached data provider is reduced to the displayed levels. Ignored by the manual path.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Envelope")
	FAudioToolkitMeterEnvelopeSettings EnvelopeSettings;

	// One bar per entry, in channel order. Fed from a data provider, a single entry shows the loudest source channel and
	// several show source channel i in bar i; source channels past the entries are not shown, and entries past the source
	// channels show silence.
	// Blueprints use GetChannels and SetChannels: array nodes edit a property in place without calling its setter.
	UPROPERTY(EditAnywhere, Category = "Value")
	TArray<FAudioToolkitMeterChannel> Channels = { FAudioToolkitMeterChannel() };

	// Normalized clipping level every channel's clipping line marks, 0..1, read like a channel's Value; 1.0 is full scale (0 dBFS
	// under Decibels mapping). Applies whether or not a data provider drives the meter.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = "SetClippingValue", Category = "Value", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ClippingValue = 1.0f;

	// Sets the channels (bars, names, levels, and peaks) at runtime. While a data provider drives the meter, the bars keep
	// showing its levels and peaks; these levels and peaks are stored and show once the provider detaches.
	UFUNCTION(BlueprintCallable, Category = "Audio Toolkit Meter Widget")
	UE_API void SetChannels(const TArray<FAudioToolkitMeterChannel>& InChannels);

	// Returns a copy of the channels; pass the edited copy to SetChannels.
	UFUNCTION(BlueprintPure, Category = "Audio Toolkit Meter Widget")
	UE_API TArray<FAudioToolkitMeterChannel> GetChannels() const;

	// Sets the normalized levels (0..1) of the first channels at runtime, as many as both hold; the number of bars stays.
	// Only stored while a data provider drives the meter, and shown once the provider detaches.
	UFUNCTION(BlueprintCallable, Category = "Audio Toolkit Meter Widget")
	UE_API void SetValues(const TArray<float>& InValues);

	// Sets the normalized peak levels (0..1) of the first channels at runtime, like SetValues.
	UFUNCTION(BlueprintCallable, Category = "Audio Toolkit Meter Widget")
	UE_API void SetPeakValues(const TArray<float>& InPeakValues);

	// Sets the normalized clipping level (0..1) at runtime.
	UFUNCTION(BlueprintCallable, Category = "Audio Toolkit Meter Widget")
	UE_API void SetClippingValue(float InClippingValue);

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
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif

#if WITH_EDITOR
	UE_API virtual const FText GetPaletteCategory() override;
#endif

protected:
	// UWidget interface overrides
	UE_API virtual TSharedRef<SWidget> RebuildWidget() override;

	// Applies the current appearance to the slate widget, wrapping a material fill brush in a per-widget dynamic instance
	// and adapting the Behavior block's custom mapping curve.
	UE_API void UpdateWidgetAppearance();

	// Keeps Channels in step with a level the user typed into an editable readout.
	void HandleValueCommitted(int32 InChannelIndex, float InNormalizedValue);

	// Pushes each bar's position into its own fill material's "Value" parameter.
	void HandleBarPositionsChanged(TConstArrayView<float> InBarPositions);

	// Pushes Channels into the slate meter: their levels and peaks are the manual path, shown while no data provider drives
	// it; while one does, the bars keep its latest levels and peaks.
	void ApplyChannels();

	// Whether a data provider drives the meter through the combined envelope: one bar shows the loudest source channel.
	bool UsesCombinedEnvelope() const;

	// Creates an envelope and registers it with DataProvider.
	void AttachEnvelope();

	// Unregisters the envelope from DataProvider and releases it, so the next provider starts from silence.
	void DetachEnvelope();

	// Sets the envelope's channel mode (combined or per channel) from the number of channels; a change restarts it from silence.
	void MatchEnvelopeToChannels();

	// Dynamic instances wrapping the layers' assigned material brushes, so their scalar parameters can be driven per widget.
	// The bar fill gets one per bar, in channel order, so each bar's "Value" parameter follows its own channel.
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Material")
	TArray<TObjectPtr<UMaterialInstanceDynamic>> FillDynamicMaterialInstances;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Material")
	TObjectPtr<UMaterialInstanceDynamic> BarBackgroundDynamicMaterialInstance;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Material")
	TObjectPtr<UMaterialInstanceDynamic> BackgroundDynamicMaterialInstance;

	// Pins the curve resolved from the Behavior block's CustomMappingCurve so GC cannot collect it while in use.
	UPROPERTY(Transient)
	TObjectPtr<const UCurveFloat> LoadedMappingCurve;

	// Path last handed to TryLoad, so a broken path is not re-load-attempted on every sync.
	FSoftObjectPath AttemptedMappingCurvePath;

	TSharedPtr<UE::Audio::WidgetToolkit::SAudioToolkitMeterWidget> AudioToolkitMeterWidget;

	// Provider (audio bus or submix tap) driving the meter, held as the typed interface. Shared-owned to keep it alive; never stopped here.
	TSharedPtr<UE::Audio::WidgetToolkit::IAudioDataRangeProvider<UE::Audio::WidgetToolkit::FAudioToolkitFixedSampledSequenceView>> DataProvider;

	// Transform node that reduces the provider's sample windows to levels and peaks, one combined or one per channel as
	// the number of channels picks, and fans them to the widget. One per attached provider, kept across Slate rebuilds.
	TSharedPtr<UE::Audio::WidgetToolkit::FAudioToolkitSamplesToEnvelopeProvider> EnvelopeProvider;

	// The slate meter's latest bar positions, so a replaced fill instance starts from them rather than waiting for a change.
	TArray<float> LatestBarPositions;
};

#undef UE_API
