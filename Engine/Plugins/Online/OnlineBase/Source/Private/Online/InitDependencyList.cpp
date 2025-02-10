// Copyright Epic Games, Inc. All Rights Reserved.

#include "InitDependencyList.h"

#include "Algo/Transform.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"

DEFINE_LOG_CATEGORY_STATIC(LogInitDependencies, Log, All);

#define INITDEPENDENCIES_LOG_NOARG(this, Level, EventName) \
UE_LOGFMT(LogInitDependencies, Level, "ConfigSection=[{config_section}],Event=[{event_name}]:", UE_LOGFMT_VALUE(ConfigSection), UE_LOGFMT_VALUE(EventName))

#define INITDEPENDENCIES_LOG(this, Level, EventName, Fmt, ...) \
UE_LOGFMT(LogInitDependencies, Level, "ConfigSection=[{config_section}],Event=[{event_name}]:" Fmt, UE_LOGFMT_VALUE(ConfigSection), UE_LOGFMT_VALUE(EventName), ##__VA_ARGS__)

namespace
{

const double LogFrequencySecondsInitial = 30;

/* anonymous */ }

FInitDependencyList::FInitDependencyList(const FString& InConfigSection)
	: ConfigSection(InConfigSection)
	, WaitingDependencies()
	, InitStartTime(FPlatformTime::Seconds())
	, LogFrequencySeconds(LogFrequencySecondsInitial)
{
	LoadConfig();

	if (WaitingDependencies.IsEmpty())
	{
		INITDEPENDENCIES_LOG(this, Verbose, "all_dependencies_resolved", "No configured dependencies.");
	}
	else
	{
		INITDEPENDENCIES_LOG(this, Log, "dependencies_initialized", "Waiting dependencies=[{waiting_dependencies}]", UE_LOGFMT_VALUE(FString::JoinBy(WaitingDependencies, TEXT(","), UE_PROJECTION_MEMBER(FName, ToString))));

		if (IsReady())
		{
			SignalReady();
		}
		else
		{
			ScheduleUpdateLog();
		}
	}
}

FInitDependencyList::~FInitDependencyList()
{
	CancelUpdateLog();
}

bool FInitDependencyList::IsReady()
{
	return WaitingDependencies.IsEmpty();
}

void FInitDependencyList::NotifyDependencyResolved(FName Dependency)
{
	if (WaitingDependencies.Contains(Dependency))
	{
		WaitingDependencies.Remove(Dependency);
		INITDEPENDENCIES_LOG(this, Verbose, "dependency_resolved", "Resolved dependency=[{resolved_dependency}], Waiting dependencies=[{waiting_dependencies}]", UE_LOGFMT_VALUE(Dependency.ToString()), UE_LOGFMT_VALUE(FString::JoinBy(WaitingDependencies, TEXT(","), UE_PROJECTION_MEMBER(FName, ToString))));

		if (IsReady())
		{
			SignalReady();
		}
	}
}

void FInitDependencyList::LoadConfig()
{
	WaitingDependencies.Empty();
	TArray<FString> InInitDependencies;
	GConfig->GetArray(*ConfigSection, TEXT("InitDependencies"), InInitDependencies, GEngineIni);
	Algo::Transform(InInitDependencies, WaitingDependencies, [](const FString& Dependency)
		{
			return FName(Dependency);
		});

	double InLogFrequencySeconds = LogFrequencySecondsInitial;
	GConfig->GetDouble(*ConfigSection, TEXT("InitDependenciesLogFrequencySeconds"), InLogFrequencySeconds, GEngineIni);
	LogFrequencySeconds = FMath::Max(InLogFrequencySeconds, 1);
}

void FInitDependencyList::SignalReady()
{
	CancelUpdateLog();
	const double Elapsed = FPlatformTime::Seconds() - InitStartTime;
	INITDEPENDENCIES_LOG(this, Log, "all_dependencies_resolved", "Elapsed time=[{elapsed}]", UE_LOGFMT_VALUE(Elapsed));
	FOnlineInitDependencies::OnReady.Broadcast();
}

void FInitDependencyList::ScheduleUpdateLog()
{
	CancelUpdateLog();
	LogTimerDelegateHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FInitDependencyList::OnUpdateLogTimerElapsed), LogFrequencySeconds);
}

void FInitDependencyList::CancelUpdateLog()
{
	FTSTicker::GetCoreTicker().RemoveTicker(LogTimerDelegateHandle);
	LogTimerDelegateHandle = FTSTicker::FDelegateHandle();
}

bool FInitDependencyList::OnUpdateLogTimerElapsed(float Dt)
{
	if (!IsReady())
	{
		const double Elapsed = FPlatformTime::Seconds() - InitStartTime;
		INITDEPENDENCIES_LOG(this, Verbose, "wait_timer_update", "Waiting dependencies=[{waiting_dependencies}], Elapsed time=[{elapsed}]", UE_LOGFMT_VALUE(FString::JoinBy(WaitingDependencies, TEXT(","), UE_PROJECTION_MEMBER(FName, ToString))), UE_LOGFMT_VALUE(Elapsed));
		ScheduleUpdateLog();
	}

	return false;
}
