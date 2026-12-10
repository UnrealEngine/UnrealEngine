// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGWidgets/AudioToolkitLoudnessMeterPanelWidgetUMG.h"

#include "DataProviders/AudioToolkitLoudnessProvider.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Utils/AudioToolkitUMGMaterialHelpers.h"
#include "Widgets/SAudioToolkitLoudnessMeterPanelWidget.h"

using namespace UE::Audio::WidgetToolkit;

#define LOCTEXT_NAMESPACE "AudioToolkitLoudnessMeterPanelWidget"

#if WITH_EDITOR
const FText UAudioToolkitLoudnessMeterPanelWidget::GetPaletteCategory()
{
	return LOCTEXT("PaletteCategory", "AudioWidgetToolkit");
}
#endif

void UAudioToolkitLoudnessMeterPanelWidget::SetSettings(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings)
{
	Settings = InSettings;

	if (AudioToolkitLoudnessMeterPanelWidget.IsValid())
	{
		UpdateWidgetAppearance();
	}
}

void UAudioToolkitLoudnessMeterPanelWidget::ResetAnalysis()
{
	if (LoudnessProvider.IsValid())
	{
		LoudnessProvider->Reset();
	}
}

void UAudioToolkitLoudnessMeterPanelWidget::UpdateWidgetAppearance()
{
	using namespace UE::Audio::WidgetToolkit::UMGMaterialHelpers;

	// A brush that is not painted (hidden, or a mode other than Brush) gets no dynamic instance, so it never forces per-frame repaints.
	if (Settings.BackgroundSettings.FillPainterSettings.bShowFill && Settings.BackgroundSettings.FillPainterSettings.FillMode == EAudioWidgetToolkitFillMode::Brush)
	{
		// Core is Engine-free and cannot tell a material from a texture, so the material is wrapped in a per-widget dynamic instance here.
		FAudioToolkitLoudnessMeterPanelWidgetSettings EffectiveSettings = Settings;
		BackgroundDynamicMaterialInstance = WrapBrushMaterial(EffectiveSettings.BackgroundSettings.FillPainterSettings.Brush, BackgroundDynamicMaterialInstance, this);
		SetHorizontalMaterialParameter({ BackgroundDynamicMaterialInstance }, Orient_Vertical);

		AudioToolkitLoudnessMeterPanelWidget->SetSettings(EffectiveSettings);
	}
	else
	{
		BackgroundDynamicMaterialInstance = nullptr;
		AudioToolkitLoudnessMeterPanelWidget->SetSettings(Settings);
	}

	AudioToolkitLoudnessMeterPanelWidget->SetBackgroundAnimated(BackgroundDynamicMaterialInstance != nullptr);
}

void UAudioToolkitLoudnessMeterPanelWidget::HandlePanelSettingsChanged(const FAudioToolkitLoudnessMeterPanelWidgetSettings& InSettings)
{
	// The panel's background may hold the per-widget dynamic material instance, so the asset's own brush is kept; the
	// panel never edits its background.
	const FAudioToolkitFillWidgetSettings BackgroundSettings = Settings.BackgroundSettings;

	Settings = InSettings;
	Settings.BackgroundSettings = BackgroundSettings;

	OnSettingsChanged.Broadcast(Settings);
}

void UAudioToolkitLoudnessMeterPanelWidget::AttachToProvider(const TSharedRef<IAudioDataProviderHandle>& InProvider)
{
	if (!ensureMsgf(InProvider->GetDataTypeId() == TAudioDataTypeId<FAudioToolkitFixedSampledSequenceView>::Get() && InProvider->GetProviderKind() == EAudioDataProviderKind::Range, TEXT("Cannot attach provider '%s' to a loudness meter widget expecting a range provider of '%s'."), *InProvider->GetDataTypeId().ToString(), *TAudioDataTypeId<FAudioToolkitFixedSampledSequenceView>::Get().ToString()))
	{
		return;
	}

	// Detach from any previous provider without stopping it; it may be shared with other widgets.
	DetachProvider();

	// The data type id and provider kind match guarantee the dynamic type.
	DataProvider = StaticCastSharedRef<IAudioDataRangeProvider<FAudioToolkitFixedSampledSequenceView>>(InProvider);

	// A fresh analysis per provider, so nothing measured from the previous one carries over.
	LoudnessProvider = MakeShared<FAudioToolkitLoudnessProvider>();

	if (AudioToolkitLoudnessMeterPanelWidget.IsValid())
	{
		LoudnessProvider->AddReceiver(AudioToolkitLoudnessMeterPanelWidget.ToSharedRef());
	}

	DataProvider->AddStreamReceiver(LoudnessProvider.ToSharedRef());
	DataProvider->Start();
}

void UAudioToolkitLoudnessMeterPanelWidget::DetachProvider()
{
	if (!DataProvider.IsValid())
	{
		return;
	}

	DataProvider->RemoveReceiver(LoudnessProvider.ToSharedRef());
	DataProvider.Reset();

	// The samples provider holds the loudness provider weakly, so dropping it here ends its deliveries; the panel clears.
	LoudnessProvider.Reset();

	if (AudioToolkitLoudnessMeterPanelWidget.IsValid())
	{
		AudioToolkitLoudnessMeterPanelWidget->SetData(FAudioToolkitLoudnessValues());
	}
}

void UAudioToolkitLoudnessMeterPanelWidget::SynchronizeProperties()
{
	Super::SynchronizeProperties();

	if (AudioToolkitLoudnessMeterPanelWidget.IsValid())
	{
		SetSettings(Settings);
	}
}

void UAudioToolkitLoudnessMeterPanelWidget::ReleaseSlateResources(bool bInReleaseChildren)
{
	Super::ReleaseSlateResources(bInReleaseChildren);

	if (AudioToolkitLoudnessMeterPanelWidget.IsValid() && LoudnessProvider.IsValid())
	{
		LoudnessProvider->RemoveReceiver(AudioToolkitLoudnessMeterPanelWidget.ToSharedRef());
	}

	AudioToolkitLoudnessMeterPanelWidget.Reset();
}

void UAudioToolkitLoudnessMeterPanelWidget::BeginDestroy()
{
	DetachProvider();

	Super::BeginDestroy();
}

TSharedRef<SWidget> UAudioToolkitLoudnessMeterPanelWidget::RebuildWidget()
{
	AudioToolkitLoudnessMeterPanelWidget = SNew(SAudioToolkitLoudnessMeterPanelWidget)
		.Settings(Settings)
		.OnResetAnalysis_UObject(this, &UAudioToolkitLoudnessMeterPanelWidget::ResetAnalysis)
		.OnSettingsChanged_UObject(this, &UAudioToolkitLoudnessMeterPanelWidget::HandlePanelSettingsChanged);

	if (LoudnessProvider.IsValid())
	{
		LoudnessProvider->AddReceiver(AudioToolkitLoudnessMeterPanelWidget.ToSharedRef());

		// A rebuilt panel starts from the provider's latest result, as no delivery follows while the source is silent or paused.
		AudioToolkitLoudnessMeterPanelWidget->SetData(LoudnessProvider->GetLatestData());
	}

	return AudioToolkitLoudnessMeterPanelWidget.ToSharedRef();
}

#undef LOCTEXT_NAMESPACE
