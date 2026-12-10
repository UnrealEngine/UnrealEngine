// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HTTPMeasurementMethod.h"

#include "DownlinkBandwidthMeasurementToolSubsystem.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/ConfigCacheIni.h"

namespace BWMT
{
	static int32 GMaxNumHttpRequests = 5;
	static FAutoConsoleVariableRef CVarBWMTMaxNumHttpRequests(
		TEXT("net.BWMT.RequestCount"),
		GMaxNumHttpRequests,
		TEXT("The number of network requests to send out to flood the network for measurement."),
		ECVF_Default);

	static float GMaxTimeInSecondsToMeasure = 5.0f;
	static FAutoConsoleVariableRef CVarBWMTMaxTimeInSecondsToMeasure(
		TEXT("net.BWMT.MeasurementTime"),
		GMaxTimeInSecondsToMeasure,
		TEXT("The time in seconds that we want to allow the measurement tool to collect data from the download requests."),
		ECVF_Default);

	static float GWarmupPeriodTimeInSeconds = 0.0f;
	static FAutoConsoleVariableRef CVarBWMTWarmupPeriodTimeInSeconds(
		TEXT("net.BWMT.WarmupPeriod"),
		GWarmupPeriodTimeInSeconds,
		TEXT("The time in seconds we want to not capture download data to let the CDN warmup and provide a more accurate measurement."),
		ECVF_Default);

	static FString GMeasurementURL = TEXT("");
	static FAutoConsoleVariableRef CVarBWMTMeasurementURL(
		TEXT("net.BWMT.MeasurementURL"),
		GMeasurementURL,
		TEXT("The CDN URL to download from when measuring bandwidth."),
		ECVF_Default);

	// The measurement ticker ends the window and cancels the requests. The timeout only covers
	// the case where that does not happen, so it must expire after the window ends.
	static constexpr float RequestTimeoutMarginSeconds = 2.0f;
}


FHttpMeasurementMethod::~FHttpMeasurementMethod()
{
	StopTimersAndRequests();
}

FName FHttpMeasurementMethod::GetName() const
{
	return BWMT::MethodNames::Http;
}

float FHttpMeasurementMethod::GetTimeNeeded() const
{
	return GetConfiguredMeasurementTime();
}

bool FHttpMeasurementMethod::IsAvailable() const
{
	// Returning false for an empty URL would change existing behavior, which still sends the requests.
	// This is behavior we should address after the first Phase, when we have had discussions and 
	// confirmed everything is still working as intended.
	return true;
}

bool FHttpMeasurementMethod::IsRunning() const
{
	return bIsMeasuring;
}

void FHttpMeasurementMethod::LoadConfiguration()
{
	FString MeasurementUrl;
	GConfig->GetString(TEXT("BandwidthMeasurementTool"), TEXT("MeasurementUrl"), MeasurementUrl, GEngineIni);
	BWMT::CVarBWMTMeasurementURL->Set(*MeasurementUrl, ECVF_SetByCode);
}

float FHttpMeasurementMethod::GetConfiguredMeasurementTime()
{
	return BWMT::GMaxTimeInSecondsToMeasure + BWMT::GWarmupPeriodTimeInSeconds;
}

bool FHttpMeasurementMethod::Start(FOnMeasurementComplete&& InOnComplete)
{
	if (IsRunning()) 
	{
		UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "FHttpMeasurementMethod Start() Failed due to existing measurement running!");
		return false; 
	}

	// Sanity check to make sure additional measurements do not roll over
	TotalBytesReceived = 0;

	OnComplete = MoveTemp(InOnComplete);
	const uint32 ThisRunId = ++RunId;
	CreateRequestTraffic(ThisRunId);

	MeasurementTimer = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FHttpMeasurementMethod::TickMeasurement));

	WarmupTimer = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateSP(this, &FHttpMeasurementMethod::TickWarmup),
		BWMT::GWarmupPeriodTimeInSeconds);

	bIsMeasuring = MeasurementTimer.IsValid();
	return bIsMeasuring;
}

bool FHttpMeasurementMethod::TickMeasurement(float InDeltaSeconds)
{
	bool bTimeToStop = bHasTheLastRequestFinishedEarly.load();
	const double StartTime = MeasurementStartTimestamp.load();
	if (!bTimeToStop && StartTime > 0.0)
	{
		const double ElapsedMeasurementTime = FPlatformTime::Seconds() - StartTime;
		bTimeToStop = ElapsedMeasurementTime >= BWMT::GMaxTimeInSecondsToMeasure;
	}

	if (bTimeToStop)
	{
		if (bHasTheLastRequestFinishedEarly.load())
		{
			Finish(TEXT("FinishedEarly"));
		}
		else
		{
			Finish(TEXT("Completed"));
		}
	}

	return !bTimeToStop;
}

bool FHttpMeasurementMethod::TickWarmup(float InDeltaSeconds)
{
	bReadyToMeasureAfterWarmupPeriod.store(true);
	MeasurementStartTimestamp.store(FPlatformTime::Seconds());
	return false;
}

void FHttpMeasurementMethod::CreateRequestTraffic(uint32 ThisRunId)
{
	TelemetryData.FinishRequestCount.store(0);
	TelemetryData.CompleteRequestCount.store(0);
	TelemetryData.PostWarmupCompleteRequestCount.store(0);

	UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "Bandwidth Measurement Triggered with %i requests sent to %ls", BWMT::GMaxNumHttpRequests, *BWMT::GMeasurementURL);

	// Need to repeatedly send requests to fill line
	int32 LastFailedRequest = 0;
	constexpr int32 SpamPreventingRange = 0;
	for (int32 RequestCount = 0; RequestCount < BWMT::GMaxNumHttpRequests; RequestCount++)
	{
		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> HttpRequest = FHttpModule::Get().CreateRequest();
		HttpRequest->SetVerb(TEXT("GET"));
		HttpRequest->SetURL(BWMT::GMeasurementURL);
		HttpRequest->SetTimeout(GetTimeNeeded() + BWMT::RequestTimeoutMarginSeconds);
		HttpRequest->SetResponseBodyReceiveStreamDelegateV2(FHttpRequestStreamDelegateV2::CreateLambda([WeakThis = AsWeak(), ThisRunId](void* Ptr, int64& Length)
			{
				TSharedPtr<FHttpMeasurementMethod, ESPMode::ThreadSafe> StrongThis = WeakThis.Pin();
				if (!StrongThis || StrongThis->RunId.load() != ThisRunId)
				{
					return;
				}

				if (StrongThis->bReadyToMeasureAfterWarmupPeriod.load() && StrongThis->IsRunning())
				{
					uint64 Old = StrongThis->TotalBytesReceived.load(std::memory_order_relaxed);
					while (!StrongThis->TotalBytesReceived.compare_exchange_weak(Old, BandwidthHelpers::SafeIncrementForUInt64(Old, Length), std::memory_order_relaxed, std::memory_order_relaxed))
					{
						// Old is refreshed by compare_exchange_weak on failure; retry.
					}

					UE_LOGF(LogDownlinkBandwidthMeasurementTool, Verbose, "Packet Data received! BytesReceived: %llu \t CurrentTotal: %llu", Length, StrongThis->TotalBytesReceived.load());
				}
			}));

		HttpRequest->OnProcessRequestComplete().BindLambda(
			[WeakThis = AsWeak(), ThisRunId](FHttpRequestPtr Request, FHttpResponsePtr Response, bool bProcessedSuccessfully)
			{
				TSharedPtr<FHttpMeasurementMethod, ESPMode::ThreadSafe> StrongThis = WeakThis.Pin();
				const bool bTimedOut = Request.IsValid() && Request->GetFailureReason() == EHttpFailureReason::TimedOut;
				if (!StrongThis || StrongThis->RunId.load() != ThisRunId || bTimedOut)
				{
					//Exit early if this is invalid, or the request completed due to time out and should not be counted as finishing early
					return;
				}

				if (StrongThis->IsRunning())
				{
					StrongThis->TelemetryData.FinishRequestCount.fetch_add(1);

					if (bProcessedSuccessfully)
					{
						StrongThis->TelemetryData.CompleteRequestCount.fetch_add(1);

						if (StrongThis->bReadyToMeasureAfterWarmupPeriod.load())
						{
							StrongThis->TelemetryData.PostWarmupCompleteRequestCount.fetch_add(1);
						}
					}

					if (StrongThis->TelemetryData.FinishRequestCount.load() >= static_cast<uint64>(StrongThis->ActiveRequests.Num()))
					{
						StrongThis->bHasTheLastRequestFinishedEarly.store(true);
					}
				}
			});

		if (HttpRequest->ProcessRequest())
		{
			ActiveRequests.Add(HttpRequest);
		}
		else
		{
			// Not in ActiveRequests, so it must not count toward FinishRequestCount
			HttpRequest->OnProcessRequestComplete().Unbind();

			if (RequestCount >= LastFailedRequest + SpamPreventingRange)
			{
				// Log a failed processing attempt
				UE_LOGF(LogDownlinkBandwidthMeasurementTool, Warning, "%ls - Request attempt %i failed to process!",
					UE_SOURCE_LOCATION, RequestCount);

				LastFailedRequest = RequestCount;
			}
		}
	}
}

void FHttpMeasurementMethod::StopTimersAndRequests()
{
	check(IsInGameThread());

	// We have had the data collection period and need to remove the timers to prevent unnecessary execution
	FTSTicker::GetCoreTicker().RemoveTicker(MeasurementTimer);
	MeasurementTimer.Reset();
	FTSTicker::GetCoreTicker().RemoveTicker(WarmupTimer);
	WarmupTimer.Reset();

	for (TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& HttpRequest : ActiveRequests)
	{
		// Cancelled requests still complete on a later HTTP manager tick, which must not count toward the next measurement.
		HttpRequest->OnProcessRequestComplete().Unbind();

		if (HttpRequest->GetStatus() == EHttpRequestStatus::Processing)
		{
			HttpRequest->CancelRequest();
		}
	}
}

FBandwidthMeasurementResult FHttpMeasurementMethod::BuildResult(const TCHAR* TerminationReason) const
{
	// Calculate raw throughput for this measurement window
	const double StartTime = MeasurementStartTimestamp.load();
	double ActualMeasurementWindowInSeconds = (StartTime > 0.0)
		? (FPlatformTime::Seconds() - StartTime)
		: 0.0;
	ActualMeasurementWindowInSeconds = FMath::Max(ActualMeasurementWindowInSeconds, UE_DOUBLE_SMALL_NUMBER);

	// Load once so the rate and the byte count agree
	const uint64 BytesReceived = TotalBytesReceived.load();
	const uint64 RawThroughputBps = static_cast<uint64>(static_cast<double>(BytesReceived) / ActualMeasurementWindowInSeconds);

	// A cancelled run, or a run where warm-up never ended, has no usable window
	const bool bCancelled = FCString::Strcmp(TerminationReason, TEXT("Cancelled")) == 0;

	FBandwidthMeasurementResult Result;
	Result.bValid = !bCancelled && StartTime > 0.0;
	Result.BytesPerSecond = RawThroughputBps;
	Result.BytesConsumed = BytesReceived;
	Result.DurationSeconds = ActualMeasurementWindowInSeconds;
	Result.MethodName = GetName();
	Result.TerminationReason = TerminationReason;

	// RangeBytesPerSecond and GreyRegionBytesPerSecond stay unset; only SLoPS fills them
	return Result;
}

void FHttpMeasurementMethod::Finish(const TCHAR* TerminationReason)
{
	StopTimersAndRequests();
	const FBandwidthMeasurementResult Result = BuildResult(TerminationReason);

	// IsRunning() stays true during the callback, so a re-entrant BeginMeasurement is refused
	FOnMeasurementComplete Callback = MoveTemp(OnComplete);
	if (Callback)
	{
		Callback(Result);
	}

	ResetState();
}

void FHttpMeasurementMethod::ResetState()
{
	ActiveRequests.Empty();
	MeasurementStartTimestamp.store(0.0);
	bHasTheLastRequestFinishedEarly.store(false);
	bReadyToMeasureAfterWarmupPeriod.store(false);
	TotalBytesReceived.store(0);
	bIsMeasuring.store(false);
}

void FHttpMeasurementMethod::Cancel()
{
	if (IsRunning()) 
	{ 
		Finish(TEXT("Cancelled")); 
	}
}