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
	enum class ETimeControlMethod
	{
		LatestMessageTime = 0,
		Manual
	};

	class  FAudioInsightsTimingViewExtender : public UE::Insights::Timing::ITimingViewExtender
	{
	public:
		// Insights::ITimingViewExtender interface
		virtual void OnBeginSession(UE::Insights::Timing::ITimingViewSession& InSession) override;
		virtual void OnEndSession(UE::Insights::Timing::ITimingViewSession& InSession) override;
		virtual void Tick(UE::Insights::Timing::ITimingViewSession& InSession, const TraceServices::IAnalysisSession& InAnalysisSession) override;

		ETimeControlMethod GetTimeControlMethod() const { return TimeControlMethod; }
		void ResetTimeControlMethod();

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

		ETimeControlMethod TimeControlMethod = ETimeControlMethod::LatestMessageTime;
		double TraceDurationSeconds = 0.0;
	};
} // namespace UE::Audio::Insights
