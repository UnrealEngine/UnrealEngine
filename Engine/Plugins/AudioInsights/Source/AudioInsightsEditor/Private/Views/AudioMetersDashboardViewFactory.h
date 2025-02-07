// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioMeterView.h"
#include "Templates/SharedPointer.h"
#include "Views/DashboardViewFactory.h"
#include "Widgets/Layout/SScrollBox.h"

class SAudioVolumeSlider;
class UAudioBus;
class USoundSubmix;

namespace UE::Audio::Insights
{
	class FAudioMeterAnalyzer;

	class FAudioMetersDashboardViewFactory : public IDashboardViewFactory, public TSharedFromThis<FAudioMetersDashboardViewFactory>
	{
	public:
		virtual ~FAudioMetersDashboardViewFactory() = default;

		virtual FName GetName() const override;
		virtual FText GetDisplayName() const override;
		virtual EDefaultDashboardTabStack GetDefaultTabStack() const override;
		virtual FSlateIcon GetIcon() const override;
		virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;

	private:
		void HandleOnSubmixItemChecked(const bool bInIsChecked, const TWeakObjectPtr<USoundSubmix> InSoundSubmix);
		void HandleOnAudioBusItemChecked(const bool bInIsChecked, const TWeakObjectPtr<UAudioBus> InAudioBus);

		void HandleOnAssetRemoved(const TWeakObjectPtr<UObject> InAsset);

		void HandleOnAudioDeviceDestroyed(::Audio::FDeviceId InAudioDeviceId);

		TSharedPtr<SScrollBox> MeterViewsScrollBox;
		TSharedPtr<SHorizontalBox> AudioMeterViewsContainer;
		TMap<uint32, TSharedRef<FAudioMeterView>> AudioMeterViews;

		FDelegateHandle OnSubmixItemCheckedHandle;
		FDelegateHandle OnAudioBusItemCheckedHandle;
		FDelegateHandle OnSubmixDeactivatedHandle;
		FDelegateHandle OnAudioBusDeactivatedHandle;

		FDelegateHandle OnAudioDeviceDestroyedHandle;
	};
} // namespace UE::Audio::Insights
