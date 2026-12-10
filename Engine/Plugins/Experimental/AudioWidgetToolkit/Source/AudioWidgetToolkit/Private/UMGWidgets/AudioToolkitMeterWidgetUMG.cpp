// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGWidgets/AudioToolkitMeterWidgetUMG.h"

#include "Curves/CurveFloat.h"
#include "DataProviders/AudioToolkitSamplesToEnvelopeProvider.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Templates/Function.h"
#include "Utils/AudioToolkitUMGBehaviorHelpers.h"
#include "Utils/AudioToolkitUMGMaterialHelpers.h"
#include "Widgets/SAudioToolkitMeterWidget.h"

using namespace UE::Audio::WidgetToolkit;

#define LOCTEXT_NAMESPACE "AudioToolkitMeterWidget"

namespace AudioToolkitMeterWidgetUMGPrivate
{
	// The normalized level the Slate meter displays for InValue: clamped to 0..1, and 0 when not finite.
	float ClampToDisplayedValue(float InValue)
	{
		return FMath::IsFinite(InValue) ? FMath::Clamp(InValue, 0.0f, 1.0f) : 0.0f;
	}

	// Writes the values, as the meter displays them, into the field InGetField picks of the first channels, as many as both hold.
	void CopyClampedValues(TConstArrayView<float> InValues, TArray<FAudioToolkitMeterChannel>& OutChannels, TFunctionRef<float&(FAudioToolkitMeterChannel&)> InGetField)
	{
		const int32 NumValues = FMath::Min(InValues.Num(), OutChannels.Num());

		for (int32 Index = 0; Index < NumValues; ++Index)
		{
			InGetField(OutChannels[Index]) = ClampToDisplayedValue(InValues[Index]);
		}
	}

	// Pushes a bar's normalized position into its fill material's "Value" scalar parameter.
	void SetFillValueParameter(UMaterialInstanceDynamic& InInstance, float InBarPosition)
	{
		static const FName ValueParamName(TEXT("Value"));
		InInstance.SetScalarParameterValue(ValueParamName, InBarPosition);
	}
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

	AttachEnvelope();

	DataProvider->Start();
}

void UAudioToolkitMeterWidget::DetachProvider()
{
	if (DataProvider.IsValid())
	{
		DetachEnvelope();

		DataProvider.Reset();

		// Back on the manual path, so the meter shows the channels' levels and peaks rather than the last delivered ones.
		ApplyChannels();
	}
}

bool UAudioToolkitMeterWidget::UsesCombinedEnvelope() const
{
	return Channels.Num() <= 1;
}

void UAudioToolkitMeterWidget::AttachEnvelope()
{
	// Each attached provider gets its own envelope provider, so the slate widget registers with it here; later Slate
	// rebuilds re-register it in RebuildWidget.
	if (!EnvelopeProvider.IsValid())
	{
		EnvelopeProvider = MakeShared<FAudioToolkitSamplesToEnvelopeProvider>();

		if (AudioToolkitMeterWidget.IsValid())
		{
			EnvelopeProvider->AddReceiver(AudioToolkitMeterWidget.ToSharedRef());
		}
	}

	MatchEnvelopeToChannels();
	EnvelopeProvider->SetEnvelopeSettings(EnvelopeSettings);

	// The envelope provider receives the recent sample windows and drives the meter widget with the reduced levels.
	DataProvider->AddRangeReceiver(EnvelopeProvider.ToSharedRef(), EnvelopeProvider->GetViewRequest());
}

void UAudioToolkitMeterWidget::DetachEnvelope()
{
	// Released rather than reset: the next provider starts from silence, and the empty window the old provider sends
	// when it applies the queued removal finds no envelope, so it cannot silence the manual levels shown after detach.
	DataProvider->RemoveReceiver(EnvelopeProvider.ToSharedRef());
	EnvelopeProvider.Reset();
}

void UAudioToolkitMeterWidget::MatchEnvelopeToChannels()
{
	if (EnvelopeProvider.IsValid())
	{
		EnvelopeProvider->SetChannelMode(UsesCombinedEnvelope() ? EAudioToolkitEnvelopeChannelMode::Combined : EAudioToolkitEnvelopeChannelMode::PerChannel);
	}
}

void UAudioToolkitMeterWidget::ApplyChannels()
{
	if (AudioToolkitMeterWidget.IsValid())
	{
		AudioToolkitMeterWidget->SetChannels(Channels);

		// A data provider owns the displayed levels, so the bars keep showing its latest ones rather than the manual ones.
		if (DataProvider.IsValid() && EnvelopeProvider.IsValid())
		{
			AudioToolkitMeterWidget->SetData(EnvelopeProvider->GetLatestData());
		}
	}
}

void UAudioToolkitMeterWidget::SynchronizeProperties()
{
	Super::SynchronizeProperties();

	// Before ApplyChannels, which shows the envelope's latest levels.
	MatchEnvelopeToChannels();

	if (AudioToolkitMeterWidget.IsValid())
	{
		UpdateWidgetAppearance();

		// The bars and names apply even while a data provider drives the meter; the levels stay the provider's.
		ApplyChannels();

		AudioToolkitMeterWidget->SetClippingValue(ClippingValue);
	}

	if (EnvelopeProvider.IsValid())
	{
		EnvelopeProvider->SetEnvelopeSettings(EnvelopeSettings);
	}
}

void UAudioToolkitMeterWidget::UpdateWidgetAppearance()
{
	using namespace AudioToolkitMeterWidgetUMGPrivate;

	// A material brush is dynamic (repaints to animate, and can be parameter-driven); a plain texture is static.
	// Core is Engine-free and cannot tell them apart, so detect it here and wrap the materials in dynamic
	// instances, feeding those (not the source materials) to the widget so parameter changes stay isolated per widget.
	FAudioToolkitMeterWidgetSettings EffectiveSettings = Settings;

	// Layers that do not paint their brush (hidden, or a mode other than Brush) get no dynamic instance
	// and stay out of the animated-fill check, so a stale brush left behind a mode switch never forces
	// per-frame repaints.
	BarBackgroundDynamicMaterialInstance = Settings.BarBackground.bShowFill && Settings.BarBackground.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.BarBackground.Brush, BarBackgroundDynamicMaterialInstance, this) : nullptr;
	BackgroundDynamicMaterialInstance    = Settings.Background.bShowFill && Settings.Background.FillMode == EAudioWidgetToolkitFillMode::Brush ? UMGMaterialHelpers::WrapBrushMaterial(EffectiveSettings.Background.Brush, BackgroundDynamicMaterialInstance, this) : nullptr;

	UMGMaterialHelpers::SetHorizontalMaterialParameter({ BarBackgroundDynamicMaterialInstance, BackgroundDynamicMaterialInstance }, Settings.Orientation);

	// The bar fill gets one instance per bar, each wrapping its own copy of the brush, so each bar's "Value" parameter can
	// follow its own channel. A replaced instance starts from the latest bar position rather than waiting for the next change.
	const bool bBarPaintsBrush = Settings.Bar.bShowFill && Settings.Bar.FillMode == EAudioWidgetToolkitFillMode::Brush;
	TArray<FSlateBrush> ChannelBarBrushes;
	bool bFillHasMaterial = false;

	FillDynamicMaterialInstances.SetNum(bBarPaintsBrush ? Channels.Num() : 0);

	for (int32 ChannelIndex = 0; ChannelIndex < FillDynamicMaterialInstances.Num(); ++ChannelIndex)
	{
		FSlateBrush& ChannelBarBrush = ChannelBarBrushes.Add_GetRef(Settings.Bar.Brush);
		TObjectPtr<UMaterialInstanceDynamic>& Instance = FillDynamicMaterialInstances[ChannelIndex];
		Instance = UMGMaterialHelpers::WrapBrushMaterial(ChannelBarBrush, Instance, this);

		if (Instance)
		{
			bFillHasMaterial = true;
			UMGMaterialHelpers::SetHorizontalMaterialParameter({ Instance.Get() }, Settings.Orientation);
			SetFillValueParameter(*Instance, LatestBarPositions.IsValidIndex(ChannelIndex) ? LatestBarPositions[ChannelIndex] : 0.0f);
		}
	}

	AudioToolkitMeterWidget->SetChannelBarBrushes(ChannelBarBrushes);
	AudioToolkitMeterWidget->SetSettings(EffectiveSettings);
	AudioToolkitMeterWidget->SetBackgroundAnimated(BackgroundDynamicMaterialInstance != nullptr);
	AudioToolkitMeterWidget->SetAnimatedFill(bFillHasMaterial || BarBackgroundDynamicMaterialInstance);

	// Re-adapted every sync so live edits to the curve asset take effect immediately.
	LoadedMappingCurve = UMGBehaviorHelpers::ResolveMappingCurve(Settings.Behavior, LoadedMappingCurve, AttemptedMappingCurvePath);
	AudioToolkitMeterWidget->SetCustomMapping(UMGBehaviorHelpers::MakeMappingFunction(LoadedMappingCurve));
}

void UAudioToolkitMeterWidget::HandleValueCommitted(int32 InChannelIndex, float InNormalizedValue)
{
	if (Channels.IsValidIndex(InChannelIndex))
	{
		Channels[InChannelIndex].Value = InNormalizedValue;
	}
}

void UAudioToolkitMeterWidget::HandleBarPositionsChanged(TConstArrayView<float> InBarPositions)
{
	using namespace AudioToolkitMeterWidgetUMGPrivate;

	LatestBarPositions = InBarPositions;

	const int32 NumInstances = FMath::Min(FillDynamicMaterialInstances.Num(), InBarPositions.Num());

	for (int32 ChannelIndex = 0; ChannelIndex < NumInstances; ++ChannelIndex)
	{
		if (UMaterialInstanceDynamic* const Instance = FillDynamicMaterialInstances[ChannelIndex])
		{
			SetFillValueParameter(*Instance, InBarPositions[ChannelIndex]);
		}
	}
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

	Super::BeginDestroy();
}

TSharedRef<SWidget> UAudioToolkitMeterWidget::RebuildWidget()
{
	// Manual and provider-driven levels both reach the fill materials through the bar positions.
	AudioToolkitMeterWidget = SNew(SAudioToolkitMeterWidget)
		.Settings(Settings)
		.Channels(Channels)
		.OnValueCommitted_UObject(this, &UAudioToolkitMeterWidget::HandleValueCommitted)
		.OnBarPositionsChanged_UObject(this, &UAudioToolkitMeterWidget::HandleBarPositionsChanged);

	if (EnvelopeProvider.IsValid())
	{
		EnvelopeProvider->AddReceiver(AudioToolkitMeterWidget.ToSharedRef());
	}

	return AudioToolkitMeterWidget.ToSharedRef();
}

void UAudioToolkitMeterWidget::SetChannels(const TArray<FAudioToolkitMeterChannel>& InChannels)
{
	using namespace AudioToolkitMeterWidgetUMGPrivate;

	const bool bNumChannelsChanged = InChannels.Num() != Channels.Num();

	Channels = InChannels;

	// Clamped so the property always reflects the levels and peaks the widget can display.
	for (FAudioToolkitMeterChannel& Channel : Channels)
	{
		Channel.Value = ClampToDisplayedValue(Channel.Value);
		Channel.PeakValue = ClampToDisplayedValue(Channel.PeakValue);
	}

	// Each bar has its own fill material instance, so a new number of bars needs them in place before the bars are made.
	if (bNumChannelsChanged && AudioToolkitMeterWidget.IsValid())
	{
		UpdateWidgetAppearance();
	}

	// The envelope switches mode first, so the bars show its levels in the new mode, not one frame of the old mode's.
	MatchEnvelopeToChannels();

	ApplyChannels();
}

TArray<FAudioToolkitMeterChannel> UAudioToolkitMeterWidget::GetChannels() const
{
	return Channels;
}

void UAudioToolkitMeterWidget::SetValues(const TArray<float>& InValues)
{
	using namespace AudioToolkitMeterWidgetUMGPrivate;

	CopyClampedValues(InValues, Channels, [](FAudioToolkitMeterChannel& InChannel) -> float& { return InChannel.Value; });

	// A data provider owns the displayed levels; the stored ones return when it detaches.
	if (!DataProvider.IsValid() && AudioToolkitMeterWidget.IsValid())
	{
		AudioToolkitMeterWidget->SetValues(InValues);
	}
}

void UAudioToolkitMeterWidget::SetPeakValues(const TArray<float>& InPeakValues)
{
	using namespace AudioToolkitMeterWidgetUMGPrivate;

	CopyClampedValues(InPeakValues, Channels, [](FAudioToolkitMeterChannel& InChannel) -> float& { return InChannel.PeakValue; });

	// A data provider owns the displayed peaks; the stored ones return when it detaches.
	if (!DataProvider.IsValid() && AudioToolkitMeterWidget.IsValid())
	{
		AudioToolkitMeterWidget->SetPeakValues(InPeakValues);
	}
}

void UAudioToolkitMeterWidget::SetClippingValue(float InClippingValue)
{
	using namespace AudioToolkitMeterWidgetUMGPrivate;

	// Clamped so the property always reflects the clipping level the widget can display.
	ClippingValue = ClampToDisplayedValue(InClippingValue);

	if (AudioToolkitMeterWidget.IsValid())
	{
		AudioToolkitMeterWidget->SetClippingValue(ClippingValue);
	}
}

#undef LOCTEXT_NAMESPACE
