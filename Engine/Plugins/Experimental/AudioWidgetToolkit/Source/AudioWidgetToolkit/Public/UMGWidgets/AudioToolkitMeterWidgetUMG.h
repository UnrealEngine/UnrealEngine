// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/Widget.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "Interfaces/IAudioDataRangeProvider.h"
#include "Interfaces/IAudioToolkitUMGWidgetDataReceiver.h"
#include "Settings/AudioToolkitMeterEnvelopeSettings.h"
#include "Settings/AudioToolkitMeterWidgetSettings.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"

#include "AudioToolkitMeterWidgetUMG.generated.h"

#define UE_API AUDIOWIDGETTOOLKIT_API

namespace UE::Audio::WidgetToolkit
{
	class FAudioToolkitMeterEnvelopeProvider;
	class FAudioToolkitMeterFillMaterialReceiver;
	class FAudioToolkitMeterPeakReceiver;
	class FAudioToolkitValueControlProvider;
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

	// Controls how audio from an attached data provider is reduced to the displayed level. Ignored by the manual SetValue path.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Envelope")
	FAudioToolkitMeterEnvelopeSettings EnvelopeSettings;

	// Normalized level to display, 0..1; read as linear amplitude under Decibels mapping (0.001 shows -60 dB).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = "SetValue", Category = "Value", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Value = 0.0f;

	// Normalized peak level for the peak line (and the readout when it displays the peak), 0..1. While a data provider
	// drives the meter, the envelope's held peak is shown instead.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = "SetPeakValue", Category = "Value", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PeakValue = 0.0f;

	// Normalized clipping level the clipping line marks, 0..1, read like Value; 1.0 is full scale (0 dBFS under Decibels
	// mapping). Applies whether or not a data provider drives the meter.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, BlueprintSetter = "SetClippingValue", Category = "Value", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ClippingValue = 1.0f;

	// Sets the normalized level (0..1) at runtime. While a data provider drives the meter the level is only stored,
	// and shows once the provider detaches.
	UFUNCTION(BlueprintCallable, Category = "Audio Toolkit Meter Widget")
	UE_API void SetValue(float InValue);

	// Sets the normalized peak level (0..1) at runtime; stored only while a data provider drives the meter, like SetValue.
	UFUNCTION(BlueprintCallable, Category = "Audio Toolkit Meter Widget")
	UE_API void SetPeakValue(float InPeakValue);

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

	// Keeps Value in step with a level the user typed into an editable readout.
	void HandleValueCommitted(float InNormalizedValue);

	// Dynamic instances wrapping the layers' assigned material brushes, so their scalar parameters can be driven per widget.
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Material")
	TObjectPtr<UMaterialInstanceDynamic> FillDynamicMaterialInstance;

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

	// Transform node that reduces the provider's sample windows to the meter's scalar level and fans it to the widget. Created when a provider is attached.
	TSharedPtr<UE::Audio::WidgetToolkit::FAudioToolkitMeterEnvelopeProvider> EnvelopeProvider;

	// The slate meter's normalized bar position, held here across Slate rebuilds so its one receiver registration survives them.
	TSharedPtr<UE::Audio::WidgetToolkit::FAudioToolkitValueControlProvider> ValueProvider;

	// Pushes the bar position into FillDynamicMaterialInstance's "Value" parameter. Created and registered with ValueProvider once.
	TSharedPtr<UE::Audio::WidgetToolkit::FAudioToolkitMeterFillMaterialReceiver> FillMaterialReceiver;

	// Forwards the envelope's held peak to the slate meter. Created and registered with the envelope's peak provider
	// once, alongside the envelope provider; only its target meter changes across Slate rebuilds.
	TSharedPtr<UE::Audio::WidgetToolkit::FAudioToolkitMeterPeakReceiver> PeakReceiver;
};

#undef UE_API
