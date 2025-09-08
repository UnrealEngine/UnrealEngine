// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/Delegate.h"
#include "Insights/ITimingViewExtender.h"

namespace Insights
{
	class ITimingViewSession;
	enum class ETimeChangedFlags : int32;
}

class IAnalysisSession;

namespace UE::Audio::Insights
{
	// How the cache manage handles new incoming messages
	// Cache - will save the incoming message inside the cache to be retrievable later
	// Process - sends the message to the Audio Insights providers to be processed and displayed in the UI
	enum class ECacheAndProcess
	{
		Latest = 0,				// Cache and process all new messages
		CacheLatestNoProcess,	// Cache new messages but do not process them
		None					// Do not cache or process any new messages
	};

	class  FAudioInsightsTimingViewExtender : public UE::Insights::Timing::ITimingViewExtender
	{
	public:
		// Insights::ITimingViewExtender interface
		virtual void OnBeginSession(UE::Insights::Timing::ITimingViewSession& InSession) override;
		virtual void OnEndSession(UE::Insights::Timing::ITimingViewSession& InSession) override;
		virtual void Tick(UE::Insights::Timing::ITimingViewSession& InSession, const TraceServices::IAnalysisSession& InAnalysisSession) override;

		ECacheAndProcess GetMessageCacheAndProcessingStatus() const { return CacheAndProcessMessageStatus; }

		void StopProcessingNewMessages() { CacheAndProcessMessageStatus = ECacheAndProcess::CacheLatestNoProcess; }
		void StopCachingAndProcessingNewMessages() { CacheAndProcessMessageStatus = ECacheAndProcess::None; }
		void ResetMessageProcessType();

		double GetCurrentDurationSeconds() const;

		void SetTimeMarker(const double Timestamp);

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnTimingViewTimeMarkerChanged, double /*TimeMarker*/);
		FOnTimingViewTimeMarkerChanged OnTimingViewTimeMarkerChanged;

		DECLARE_MULTICAST_DELEGATE(FOnTimeControlMethodReset);
		FOnTimeControlMethodReset OnTimeControlMethodReset;

	private:
		void OnTimeMarkerChanged(UE::Insights::Timing::ETimeChangedFlags InFlags, double InTimeMarker);

		const TraceServices::IAnalysisSession* AnalysisSession = nullptr;
		UE::Insights::Timing::ITimingViewSession* TimingView = nullptr;

		ECacheAndProcess CacheAndProcessMessageStatus = ECacheAndProcess::Latest;
		double TraceDurationSeconds = 0.0;
	};
} // namespace UE::Audio::Insights
