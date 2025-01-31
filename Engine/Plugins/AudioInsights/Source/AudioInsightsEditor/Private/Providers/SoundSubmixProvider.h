// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/Delegate.h"
#include "UObject/NameTypes.h"
#include "Messages/SoundSubmixMessages.h"

namespace UE::Audio::Insights
{
	class FSoundSubmixProvider : public TDeviceDataMapTraceProvider<uint32, TSharedPtr<FSoundSubmixAssetDashboardEntry>>, public TSharedFromThis<FSoundSubmixProvider>
	{
	public:
		FSoundSubmixProvider();
		virtual ~FSoundSubmixProvider() = default;

		static FName GetName_Static();

		virtual UE::Trace::IAnalyzer* ConstructAnalyzer(TraceServices::IAnalysisSession& InSession) override;

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSubmixDeactivated, const TWeakObjectPtr<UObject> /*Asset*/);
		inline static FOnSubmixDeactivated OnSubmixDeactivated;

	private:
		virtual bool ProcessMessages() override;

		FSoundSubmixMessages TraceMessages;
	};
} // namespace UE::Audio::Insights
