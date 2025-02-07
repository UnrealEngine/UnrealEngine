// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/Delegate.h"
#include "Messages/AudioBusMessages.h"
#include "UObject/NameTypes.h"

namespace UE::Audio::Insights
{
	class FAudioBusProvider : public TDeviceDataMapTraceProvider<uint32, TSharedPtr<FAudioBusAssetDashboardEntry>>, public TSharedFromThis<FAudioBusProvider>
	{
	public:
		FAudioBusProvider();
		virtual ~FAudioBusProvider() = default;

		static FName GetName_Static();

		virtual UE::Trace::IAnalyzer* ConstructAnalyzer(TraceServices::IAnalysisSession& InSession) override;

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnAudioBusDeactivated, const TWeakObjectPtr<UObject> /*AudioBus*/);
		inline static FOnAudioBusDeactivated OnAudioBusDeactivated;

	private:
		virtual bool ProcessMessages() override;

		FAudioBusMessages TraceMessages;
	};
} // namespace UE::Audio::Insights
