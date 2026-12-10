// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Insights/Common/InsightsAnalytics.h"

#if WITH_EDITOR
	#include "AnalyticsEventAttribute.h"
	#include "EngineAnalytics.h"
	#include "HAL/PlatformTime.h"
	#include "IAnalyticsProviderET.h"
	#include "Misc/Guid.h"
#endif // WITH_EDITOR

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/TimingProfiler/TimingProfilerManager.h"
#include "Insights/TimingProfiler/Widgets/STimingProfilerWindow.h"

namespace UE::Insights
{

#if WITH_EDITOR
static FString GuidToString(const FGuid& Guid)
{
	return Guid.IsValid() ? Guid.ToString(EGuidFormats::DigitsWithHyphens) : FString();
}

static FString GetTimingProfilerToolGuidString()
{
	TSharedPtr<TimingProfiler::FTimingProfilerManager> TimingProfilerManager = TimingProfiler::FTimingProfilerManager::Get();
	TSharedPtr<TimingProfiler::STimingProfilerWindow> Window = TimingProfilerManager.IsValid() ? TimingProfilerManager->GetProfilerWindow() : nullptr;
	return Window.IsValid() ? GuidToString(Window->GetToolGuid()) : FString();
}
#endif // WITH_EDITOR

void FInsightsAnalytics::FireEvent_TimingProfilerFrameSelected(const TCHAR* FrameType, int32 FrameIndex, double FrameDurationSeconds)
{
#if WITH_EDITOR
	if (!FInsightsManager::Get()->IsInSimplifiedMode() || !FEngineAnalytics::IsAvailable())
	{
		return;
	}

	TArray<FAnalyticsEventAttribute> Attributes;
	Attributes.Emplace(TEXT("ToolSessionId"), GetTimingProfilerToolGuidString());
	Attributes.Emplace(TEXT("TraceId"), GuidToString(FInsightsManager::Get()->GetCurrentAnalysisSessionGuid()));
	Attributes.Emplace(TEXT("FrameType"), FrameType);
	Attributes.Emplace(TEXT("FrameIndex"), FrameIndex);
	Attributes.Emplace(TEXT("FrameDurationSeconds"), FrameDurationSeconds);

	FEngineAnalytics::GetProvider().RecordEvent(TEXT("TimingInsights.FrameSelected"), Attributes);
#endif // WITH_EDITOR
}

void FInsightsAnalytics::FireEvent_TimingProfilerTimerSelected(FStringView Source, FStringView TimerName, TOptional<double> EventDurationSeconds)
{
#if WITH_EDITOR
	if (!FInsightsManager::Get()->IsInSimplifiedMode() || !FEngineAnalytics::IsAvailable())
	{
		return;
	}

	// Selection changes arrive in bursts (e.g. keyboard navigation walks event by event), so record only a change
	// of timer, surface or analysis session, and at most one selection per second.
	static FString LastRecordedSource;
	static FString LastRecordedTimerName;
	static FGuid LastRecordedSessionGuid;
	static double LastRecordedTime = 0.0;
	const double Now = FPlatformTime::Seconds();
	const FGuid SessionGuid = FInsightsManager::Get()->GetCurrentAnalysisSessionGuid();
	const bool bIsRepeatedSelection =
		TimerName == LastRecordedTimerName && Source == LastRecordedSource && SessionGuid == LastRecordedSessionGuid;
	if (bIsRepeatedSelection || Now - LastRecordedTime < 1.0)
	{
		return;
	}
	LastRecordedSource = FString(Source);
	LastRecordedTimerName = FString(TimerName);
	LastRecordedSessionGuid = SessionGuid;
	LastRecordedTime = Now;

	TArray<FAnalyticsEventAttribute> Attributes;
	Attributes.Emplace(TEXT("ToolSessionId"), GetTimingProfilerToolGuidString());
	Attributes.Emplace(TEXT("TraceId"), GuidToString(SessionGuid));
	Attributes.Emplace(TEXT("Source"), FString(Source));
	Attributes.Emplace(TEXT("TimerName"), FString(TimerName));
	if (EventDurationSeconds.IsSet())
	{
		Attributes.Emplace(TEXT("EventDurationSeconds"), EventDurationSeconds.GetValue());
	}

	FEngineAnalytics::GetProvider().RecordEvent(TEXT("TimingInsights.TimerSelected"), Attributes);
#endif // WITH_EDITOR
}

} // namespace UE::Insights
