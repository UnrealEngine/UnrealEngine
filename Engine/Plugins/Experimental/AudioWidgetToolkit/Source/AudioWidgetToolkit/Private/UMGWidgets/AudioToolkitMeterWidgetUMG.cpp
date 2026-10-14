// Copyright Epic Games, Inc. All Rights Reserved.

#include "UMGWidgets/AudioToolkitMeterWidgetUMG.h"

#include "Curves/CurveFloat.h"
#include "DataProviders/AudioToolkitMeterEnvelopeProvider.h"
#include "Interfaces/IAudioDataReceiver.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/WeakObjectPtr.h"
#include "Utils/AudioToolkitUMGBehaviorHelpers.h"
#include "Utils/AudioToolkitUMGMaterialHelpers.h"
#include "WidgetDataProviders/AudioToolkitValueControlProvider.h"
#include "Widgets/SAudioToolkitMeterWidget.h"

using namespace UE::Audio::WidgetToolkit;

#define LOCTEXT_NAMESPACE "AudioToolkitMeterWidget"

namespace UE::Audio::WidgetToolkit
{
	// Receives the slate meter's normalized bar position from its value provider and pushes it into the fill
	// material's "Value" scalar parameter. Lives in the UMG module because Core is Engine-free and cannot touch materials.
	class FAudioToolkitMeterFillMaterialReceiver : public IAudioDataReceiver<float>
	{
	public:
		void SetMaterial(UMaterialInstanceDynamic* const InMaterial)
		{
			MaterialWeak = InMaterial;
		}

		// IAudioDataReceiver interface overrides
		virtual void SetData(const float& InData) override
		{
			if (UMaterialInstanceDynamic* const Material = MaterialWeak.Get())
			{
				static const FName ValueParamName(TEXT("Value"));
				Material->SetScalarParameterValue(ValueParamName, InData);
			}
		}

	private:
		// Held weakly; the owning widget keeps the instance alive and swaps it when the fill brush changes.
		TWeakObjectPtr<UMaterialInstanceDynamic> MaterialWeak;
	};

	// Receives the envelope's held peak and pushes it into the slate meter's peak line. Registered once with the
	// envelope's peak provider, so only the target meter is swapped when Slate rebuilds.
	class FAudioToolkitMeterPeakReceiver : public IAudioDataReceiver<float>
	{
	public:
		void SetMeter(const TSharedPtr<SAudioToolkitMeterWidget>& InMeter)
		{
			MeterWeak = InMeter;
		}

		// IAudioDataReceiver interface overrides
		virtual void SetData(const float& InData) override
		{
			if (const TSharedPtr<SAudioToolkitMeterWidget> Meter = MeterWeak.Pin())
			{
				Meter->SetPeakValue(InData);
			}
		}

	private:
		// Held weakly; a released slate meter simply stops receiving until the next rebuild sets a new one.
		TWeakPtr<SAudioToolkitMeterWidget> MeterWeak;
	};
}

#if WITH_EDITOR
const FText UAudioToolkitMeterWidget::GetPaletteCategory()
{
	return LOCTEXT("PaletteCategory", "AudioWidgetToolkit");
}
#endif

void UAudioToolkitMeterWidget::AttachToProvider(const TSharedRef<IAudioDataProviderHandle>& InProvider)
{
	if (!ensureMsgf(InProvider->GetDataTypeId() == TAudioDataTypeId<FAudioToolkitFixedSampledSequenceView>::Get() && InProvider->GetProviderKind() == EAudioDataProviderKind::Range, TEXT("Cannot attach provider '%s' to a meter widget expecting a range provider of '%s'."), *InProvider->GetDataTypeId().ToString(), *TAudioDataTypeId<FAudioToolkitFixedSampledSequenceView>::Get().ToString()))
	{
		return;
	}

	// Detach from any previous provider without stopping it; it may be shared with other widgets.
	DetachProvider();

	// The data type id and provider kind checks guarantee the dynamic type, so this downcast is safe without RTTI.
	DataProvider = StaticCastSharedRef<IAudioDataRangeProvider<FAudioToolkitFixedSampledSequenceView>>(InProvider);

	// The envelope provider persists across attaches, so the slate widget registers once here; later Slate rebuilds
	// re-register it in RebuildWidget.
	if (!EnvelopeProvider.IsValid())
	{
		EnvelopeProvider = MakeShared<FAudioToolkitMeterEnvelopeProvider>();
		PeakReceiver = MakeShared<FAudioToolkitMeterPeakReceiver>();

		PeakReceiver->SetMeter(AudioToolkitMeterWidget);
		EnvelopeProvider->GetPeakProvider()->AddReceiver(PeakReceiver.ToSharedRef());

		if (AudioToolkitMeterWidget.IsValid())
		{
			EnvelopeProvider->AddReceiver(AudioToolkitMeterWidget.ToSharedRef());
		}
	}

	EnvelopeProvider->SetEnvelopeSettings(EnvelopeSettings);

	// The envelope provider receives the recent sample windows and drives the meter widget with the reduced level.
	DataProvider->AddRangeReceiver(EnvelopeProvider.ToSharedRef(), EnvelopeProvider->GetViewRequest());
	DataProvider->Start();
}

void UAudioToolkitMeterWidget::DetachProvider()
{
	if (DataProvider.IsValid())
	{
		if (EnvelopeProvider.IsValid())
		{
			DataProvider->RemoveReceiver(EnvelopeProvider.ToSharedRef());

			// The next provider starts from silence, not from this one's level and peak.
			EnvelopeProvider->Reset();
		}

		DataProvider.Reset();

		// Back on the manual path, so the meter shows Value and PeakValue rather than the last delivered level.
		if (AudioToolkitMeterWidget.IsValid())
		{
			AudioToolkitMeterWidget->SetValue(Value);
			AudioToolkitMeterWidget->SetPeakValue(PeakValue);
		}
	}
}

void UAudioToolkitMeterWidget::SynchronizeProperties()
{
	Super::SynchronizeProperties();

	if (AudioToolkitMeterWidget.IsValid())
	{
		UpdateWidgetAppearance();

		// When a data provider is driving the meter, it owns the level and the peak; only the manual path uses Value
		// and PeakValue.
		if (!DataProvider.IsValid())
		{
			AudioToolkitMeterWidget->SetValue(Value);
			AudioToolkitMeterWidget->SetPeakValue(PeakValue);
		}

		AudioToolkitMeterWidget->SetClippingValue(ClippingValue);
	}

	if (EnvelopeProvider.IsValid())
	{
		EnvelopeProvider->SetEnvelopeSettings(EnvelopeSettings);
	}
}

void UAudioToolkitMeterWidget::UpdateWidgetAppearance()
{
	// A material brush is dynamic (repaints to animate, and can be parameter-driven); a plain texture is static.
	// Core is Engine-free and cannot tell them apart, so detect it here and wrap the materials in dynamic
	// instances, feeding those (not the source materials) to the widget so parameter changes stay isolated per widget.
	FAudioToolkitMeterWidgetSettings EffectiveSettings = Settings;

	// Layers that do not paint their brush (hidden, or a mode other than Brush) get no dynamic instance
	// and stay out of the animated-fill check, so a stale brush left behind a mode switch never forces
	// per-frame repaints.
	FillDynamicMaterialInstance          = Settings.Bar.bShowFill && Settings.Bar.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.Bar.Brush, FillDynamicMaterialInstance, this) : nullptr;
	BarBackgroundDynamicMaterialInstance = Settings.BarBackground.bShowFill && Settings.BarBackground.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.BarBackground.Brush, BarBackgroundDynamicMaterialInstance, this) : nullptr;
	BackgroundDynamicMaterialInstance    = Settings.Background.bShowFill && Settings.Background.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.Background.Brush, BackgroundDynamicMaterialInstance, this) : nullptr;

	// A replaced instance starts from the latest bar position rather than waiting for the next change.
	if (FillMaterialReceiver.IsValid() && ValueProvider.IsValid())
	{
		FillMaterialReceiver->SetMaterial(FillDynamicMaterialInstance);
		FillMaterialReceiver->SetData(ValueProvider->GetLatestData());
	}

	UMGMaterialHelpers::SetHorizontalMaterialParameter({ FillDynamicMaterialInstance, BarBackgroundDynamicMaterialInstance, BackgroundDynamicMaterialInstance }, Settings.Orientation);

	AudioToolkitMeterWidget->SetSettings(EffectiveSettings);
	AudioToolkitMeterWidget->SetBackgroundAnimated(BackgroundDynamicMaterialInstance != nullptr);
	AudioToolkitMeterWidget->SetAnimatedFill(FillDynamicMaterialInstance || BarBackgroundDynamicMaterialInstance);

	// Re-adapted every sync so live edits to the curve asset take effect immediately.
	LoadedMappingCurve = UMGBehaviorHelpers::ResolveMappingCurve(Settings.Behavior, LoadedMappingCurve, AttemptedMappingCurvePath);
	AudioToolkitMeterWidget->SetCustomMapping(UMGBehaviorHelpers::MakeMappingFunction(LoadedMappingCurve));
}

void UAudioToolkitMeterWidget::HandleValueCommitted(float InNormalizedValue)
{
	Value = InNormalizedValue;
}

#if WITH_EDITOR
void UAudioToolkitMeterWidget::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	UMGBehaviorHelpers::ApplyMappingUnitsOnEdit(InPropertyChangedEvent, Settings.Behavior);

	Super::PostEditChangeProperty(InPropertyChangedEvent);
}
#endif

void UAudioToolkitMeterWidget::ReleaseSlateResources(bool bInReleaseChildren)
{
	Super::ReleaseSlateResources(bInReleaseChildren);

	// Unregister the released widget; the envelope provider stays registered and re-adds the widget on the next rebuild.
	if (EnvelopeProvider.IsValid() && AudioToolkitMeterWidget.IsValid())
	{
		EnvelopeProvider->RemoveReceiver(AudioToolkitMeterWidget.ToSharedRef());
	}

	AudioToolkitMeterWidget.Reset();

	// Nothing consumes the pinned curve without a slate widget; a rebuilt widget re-resolves it.
	LoadedMappingCurve = nullptr;
	AttemptedMappingCurvePath.Reset();
}

void UAudioToolkitMeterWidget::BeginDestroy()
{
	DetachProvider();

	EnvelopeProvider.Reset();
	PeakReceiver.Reset();
	FillMaterialReceiver.Reset();
	ValueProvider.Reset();

	Super::BeginDestroy();
}

TSharedRef<SWidget> UAudioToolkitMeterWidget::RebuildWidget()
{
	// Created once and kept across Slate rebuilds; the material receiver registers exactly once, so manual SetValue
	// and provider-driven levels both reach the material.
	if (!ValueProvider.IsValid())
	{
		ValueProvider = MakeShared<FAudioToolkitValueControlProvider>();
		FillMaterialReceiver = MakeShared<FAudioToolkitMeterFillMaterialReceiver>();

		ValueProvider->AddReceiver(FillMaterialReceiver.ToSharedRef());
	}

	AudioToolkitMeterWidget = SNew(SAudioToolkitMeterWidget)
		.Settings(Settings)
		.Value(Value)
		.ValueProvider(ValueProvider)
		.OnValueCommitted_UObject(this, &UAudioToolkitMeterWidget::HandleValueCommitted);

	if (EnvelopeProvider.IsValid())
	{
		EnvelopeProvider->AddReceiver(AudioToolkitMeterWidget.ToSharedRef());
	}

	if (PeakReceiver.IsValid())
	{
		PeakReceiver->SetMeter(AudioToolkitMeterWidget);
	}

	return AudioToolkitMeterWidget.ToSharedRef();
}

void UAudioToolkitMeterWidget::SetValue(float InValue)
{
	// Clamped so the property always reflects the level the widget can display.
	Value = FMath::Clamp(InValue, 0.0f, 1.0f);

	// A data provider owns the displayed level; the stored Value returns when it detaches.
	if (AudioToolkitMeterWidget.IsValid() && !DataProvider.IsValid())
	{
		AudioToolkitMeterWidget->SetValue(Value);
	}
}

void UAudioToolkitMeterWidget::SetPeakValue(float InPeakValue)
{
	// Clamped so the property always reflects the peak the widget can display.
	PeakValue = FMath::Clamp(InPeakValue, 0.0f, 1.0f);

	// A data provider owns the displayed peak; the stored PeakValue returns when it detaches.
	if (AudioToolkitMeterWidget.IsValid() && !DataProvider.IsValid())
	{
		AudioToolkitMeterWidget->SetPeakValue(PeakValue);
	}
}

void UAudioToolkitMeterWidget::SetClippingValue(float InClippingValue)
{
	// Clamped so the property always reflects the clipping level the widget can display.
	ClippingValue = FMath::Clamp(InClippingValue, 0.0f, 1.0f);

	if (AudioToolkitMeterWidget.IsValid())
	{
		AudioToolkitMeterWidget->SetClippingValue(ClippingValue);
	}
}

#undef LOCTEXT_NAMESPACE
