// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownlinkBandwidthMeasurementToolSubsystem.h"
#include "Misc/App.h"
#include "BandwidthDebugDelegates.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Math/NumericLimits.h"
#include "Misc/ConfigCacheIni.h"
#include "Templates/UniquePtr.h"

DEFINE_LOG_CATEGORY(LogDownlinkBandwidthMeasurementTool);

#include UE_INLINE_GENERATED_CPP_BY_NAME(DownlinkBandwidthMeasurementToolSubsystem)

namespace BWMT
{
	static bool GEnableMeasurementTool = true;
	static FAutoConsoleVariableRef CVarBWMTEnableMeasurementTool(
		TEXT("net.BWMT.Enable"),
		GEnableMeasurementTool,
		TEXT("Turns on/off the Bandwidth Measurement Tool."),
		ECVF_Default);

	static int32 GMaxThroughputHistory = 10;
	static FAutoConsoleVariableRef CVarBWMTMaxThroughputHistory(
		TEXT("net.BWMT.HistoryCount"),
		GMaxThroughputHistory,
		TEXT("Value used to denote the maximum number of previous measurements the tool can average against."),
		ECVF_Default);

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

	static bool GAllowMeasurementInPIE = false;
	static FAutoConsoleVariableRef CVarBWMTAllowMeasurementInPIE(
		TEXT("net.BWMT.AllowInPIE"),
		GAllowMeasurementInPIE,
		TEXT("If true, the Bandwidth Measurement Tool can run measurements in Play In Editor sessions."),
		ECVF_Default);
}

bool UDownlinkBandwidthMeasurementToolSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return false;
	}

	// Only create an instance if there is no game-side override implementation
	TArray<UClass*> ChildClasses;
	GetDerivedClasses(GetClass(), ChildClasses, false);
	if (ChildClasses.Num() > 0)
	{
		return false;
	}

	return Super::ShouldCreateSubsystem(Outer);
}

void UDownlinkBandwidthMeasurementToolSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	//No call to Super needed

	UGameInstance* GameInstance = GetGameInstance();
	if (!ensureMsgf(GameInstance, TEXT("GameInstance not valid for UDownlinkBandwidthMeasurementToolSubsystem")))
	{
		return;
	}
	
	// For cases where there is no game-side override of this class, we allow Downloading by default.
	// Licensees should override this Initialize function and not call the super so they can control configuration manually
	SetDownloadingAllowed(true);
	PerformInitialConfiguration();
	
	UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "UDownlinkBandwidthMeasurementToolSubsystem Initialized");
}

void UDownlinkBandwidthMeasurementToolSubsystem::Deinitialize()
{
	//No call to Super needed

	if (IsBandwidthBeingMeasured())
	{
		StopMeasuring();
	}

	OnBandwidthMeasurementComplete.Clear();

	BWMT::CVarBWMTEnableMeasurementTool->OnChangedDelegate().Remove(EnableChangedDelegate);
	EnableChangedDelegate.Reset();

	IModularFeatures::Get().UnregisterModularFeature(IBandwidthMeasurementToolFeature::GetModuleFeatureName(), this);
}

bool UDownlinkBandwidthMeasurementToolSubsystem::IsConfigured()
{
	return bIsConfigured;
}

bool UDownlinkBandwidthMeasurementToolSubsystem::IsGloballyEnabled()
{
	return BWMT::GEnableMeasurementTool;
}

void UDownlinkBandwidthMeasurementToolSubsystem::PerformInitialConfiguration()
{
	IModularFeatures::Get().RegisterModularFeature(IBandwidthMeasurementToolFeature::GetModuleFeatureName(), this);

	// Command to manually run a measurement and log the outcome
	ManualBandwidthMeasurementTestCommand = MakeUnique<FAutoConsoleCommand>(
		TEXT("net.BWMT.ManualMeasure"),
		TEXT("Starts a manual run of the bandwidth measurement tool and will log the resulting value."),
		FConsoleCommandDelegate::CreateLambda([this]()
		{
			this->RegisterForCompletedMeasurement([](uint64 MeasurementInBps)
			{
				UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "UDownlinkBandwidthMeasurementToolSubsystem has measured a bandwidth of %llu Bps.", MeasurementInBps);
			});
		
		  this->BeginMeasurement();
		}),
		ECVF_Cheat);

	// Command to manually clear the accumulated historical measurement data
	ClearMeasurementHistoryCommand = MakeUnique<FAutoConsoleCommand>(
		TEXT("net.BWMT.ClearHistory"),
		TEXT("Clears the collected history of bandwidth measurements."),
		FConsoleCommandDelegate::CreateLambda([this]()
		{
			this->ClearHistory();
		}),
		ECVF_Cheat);

	// Command to print telemetry data to the log
	PrintTelemetryDataCommand = MakeUnique<FAutoConsoleCommand>(
		TEXT("net.BWMT.PrintTelemetryData"),
		TEXT("Prints most recent snapshot of bandwidth measurement data."),
		FConsoleCommandDelegate::CreateLambda([this]()
		{
			this->Log(true);
		}),
		ECVF_Cheat);

	FString MeasurementUrl;
	GConfig->GetString(TEXT("BandwidthMeasurementTool"), TEXT("MeasurementUrl"), MeasurementUrl, GEngineIni);
	BWMT::CVarBWMTMeasurementURL->Set(*MeasurementUrl, ECVF_SetByCode);

	if (!EnableChangedDelegate.IsValid())
	{
		EnableChangedDelegate = BWMT::CVarBWMTEnableMeasurementTool->OnChangedDelegate().AddLambda([this](IConsoleVariable* Var)
		{
			if (Var->GetBool())
			{
				BeginMeasurement();
			}
		});
	}
	bIsConfigured = true;

	//Kick off an initial measurement (internally checks if one has already started)
	BeginMeasurement();
}

void UDownlinkBandwidthMeasurementToolSubsystem::SetDownloadingAllowed(const bool bCanDownload)
{
	bIsDownloadingAllowed = bCanDownload;
}

bool UDownlinkBandwidthMeasurementToolSubsystem::IsBandwidthBeingMeasured() const
{
	return bIsMeasuring.load();
}

void UDownlinkBandwidthMeasurementToolSubsystem::RegisterForCompletedMeasurement(TFunction<void(uint64)>&& FunctionPtr)
{
	if (FunctionPtr.IsSet())
	{
		OnBandwidthMeasurementComplete.AddLambda(MoveTemp(FunctionPtr));
	}
}

float UDownlinkBandwidthMeasurementToolSubsystem::GetTimeNeededForMeasurement() const
{
	return BWMT::GMaxTimeInSecondsToMeasure;
}

const FBandwidthSnapshotData& UDownlinkBandwidthMeasurementToolSubsystem::GetTelemetryData() const
{
	return TelemetryData; 
}

void UDownlinkBandwidthMeasurementToolSubsystem::BeginMeasurement()
{
	if (!bIsConfigured)
	{
		UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "Bandwidth Measurement attempted when MeasurementTool is not configured yet. No Measurement will be performed.");
		return;
	}

	if (!bIsDownloadingAllowed)
	{
		UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "Bandwidth Measurement attempted when Downloading is not permitted (e.g No Cellular Downloads). No Measurement will be performed.");
		return;
	}

	if (!BWMT::GAllowMeasurementInPIE)
	{
		const UGameInstance* GameInstance = GetGameInstance();
		const FWorldContext* WorldContext = GameInstance ? GameInstance->GetWorldContext() : nullptr;
		if (WorldContext && WorldContext->WorldType == EWorldType::PIE)
		{
			UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "Bandwidth Measurement attempted in a PIE session and net.BWMT.AllowInPIE is false. No Measurement will be performed.");
			return;
		}
	}

	if (IsBandwidthBeingMeasured() || !BWMT::GEnableMeasurementTool)
	{
		// We already have a measurement being performed
		return;
	}

	CreateRequestTraffic();

	// We only want this tick to finish when we meet our requirements for stopping
	MeasurementTimer = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float InDeltaSeconds)->bool
	{
		bool bTimeToStop = bHasTheLastRequestFinishedEarly.load();
		const double StartTime = MeasurementStartTimestamp.load();
		if (!bTimeToStop && StartTime > 0.0)
		{
			const double ElapsedMeasurementTime = FPlatformTime::Seconds() - StartTime;
			bTimeToStop = ElapsedMeasurementTime >= GetTimeNeededForMeasurement();
		}
	
		if (bTimeToStop)
		{
			StopMeasuring();
		}
	
		return !bTimeToStop;
	}));

	bIsMeasuring.store(MeasurementTimer.IsValid());

	// This will create the delay time we want to allow the CDN to warm up
	WarmupTimer = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float InDeltaSeconds)->bool
																					 {
																						 bReadyToMeasureAfterWarmupPeriod.store(true);
																						 MeasurementStartTimestamp.store(FPlatformTime::Seconds());
																						 return false;
																					 }), BWMT::GWarmupPeriodTimeInSeconds);
}

uint64 UDownlinkBandwidthMeasurementToolSubsystem::SafeIncrementForUInt64(const uint64 Base, const uint64 Increase) const
{
	if (Base <= TNumericLimits<uint64>::Max() - Increase)
	{
		// adding is within or at numerical max
		return Base + Increase;
	}
	else
	{
		// adding the average would take us outside the max, so we are capping
		return TNumericLimits<uint64>::Max();
	}
}

void UDownlinkBandwidthMeasurementToolSubsystem::CreateRequestTraffic()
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
		HttpRequest->SetTimeout(GetTimeNeededForMeasurement());
		HttpRequest->SetResponseBodyReceiveStreamDelegateV2(FHttpRequestStreamDelegateV2::CreateLambda([this](void* Ptr, int64& Length)
			{
			   if (bReadyToMeasureAfterWarmupPeriod.load() && IsBandwidthBeingMeasured())
			   {
				   uint64 Old = TotalBytesReceived.load(std::memory_order_relaxed);
				   while (!TotalBytesReceived.compare_exchange_weak(Old, SafeIncrementForUInt64(Old, Length), std::memory_order_relaxed, std::memory_order_relaxed))
				   {
					   // Old is refreshed by compare_exchange_weak on failure; retry.
				   }

				   UE_LOGF(LogDownlinkBandwidthMeasurementTool, Verbose, "Packet Data received! BytesReceived: %llu \t CurrentTotal: %llu", Length, TotalBytesReceived.load());
			   }
			}));

		HttpRequest->OnProcessRequestComplete().BindLambda(
			[WeakThis = TWeakObjectPtr<UDownlinkBandwidthMeasurementToolSubsystem>(this)](FHttpRequestPtr Request, FHttpResponsePtr Response, bool bProcessedSuccessfully)
			{
				UDownlinkBandwidthMeasurementToolSubsystem* StrongThis = WeakThis.Get();
				if (!StrongThis)
				{
					return;
				}

				if (StrongThis->IsBandwidthBeingMeasured())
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
			if (RequestCount >= LastFailedRequest + SpamPreventingRange)
			{
				// Log a failed processing attempt
				UE_LOGF(LogDownlinkBandwidthMeasurementTool, Warning, "%ls - Request attempt %i Failed to process!",
						UE_SOURCE_LOCATION, RequestCount);

				LastFailedRequest = RequestCount;
			}
		}
	}
}

void UDownlinkBandwidthMeasurementToolSubsystem::StopMeasuring()
{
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

	CalculateAverageBandwidth();
	// Broadcast the measurement to any subscribers
	OnBandwidthMeasurementComplete.Broadcast(CurrentBandwidthMeasurementInBps.load());
	Log(false);
	UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "UDownlinkBandwidthMeasurementToolSubsystem has measured a bandwidth of %llu Bps.", CurrentBandwidthMeasurementInBps.load());

	// Reset Values for next cycle
	ActiveRequests.Empty();
	MeasurementStartTimestamp.store(0.0);
	bHasTheLastRequestFinishedEarly.store(false);
	bReadyToMeasureAfterWarmupPeriod.store(false);
	TotalBytesReceived.store(0);
	bIsMeasuring.store(false);
}

void UDownlinkBandwidthMeasurementToolSubsystem::CalculateAverageBandwidth()
{
	// Calculate raw throughput for this measurement window
	const double StartTime = MeasurementStartTimestamp.load();
	double ActualMeasurementWindowInSeconds = (StartTime > 0.0)
		? (FPlatformTime::Seconds() - StartTime)
	: 0.0;
	ActualMeasurementWindowInSeconds = FMath::Max(ActualMeasurementWindowInSeconds, UE_DOUBLE_SMALL_NUMBER);
	uint64 RawThroughputBps = static_cast<uint64>(static_cast<double>(TotalBytesReceived.load()) / ActualMeasurementWindowInSeconds);

	TelemetryData.RecentReportedBytesReceived.store(TotalBytesReceived.load());
	TelemetryData.RecentMeasurementTime.store(ActualMeasurementWindowInSeconds);
	TelemetryData.RecentMeasurementInBps.store(RawThroughputBps);

	AugmentBandwidthMeasurement(RawThroughputBps);
	RecordBandwidthHistory(RawThroughputBps);

	// Get history for averaging
	const uint64 Count = static_cast<uint64>(RequestMemoryThroughputHistory.Num());
	uint64 AverageBps = 0;

	{
		UE::TScopeLock Lock(HistoryMutex);
		for (uint64 Measurement : RequestMemoryThroughputHistory)
		{
			// Divide each entry before accumulating to prevent rollover on the sum
			AverageBps = SafeIncrementForUInt64(AverageBps, Measurement / Count);
		}
		TelemetryData.RecentHistory = RequestMemoryThroughputHistory;
	}

	TelemetryData.RecentMeasurementCount.store(Count);
	TelemetryData.RecentAverageInBps.store(AverageBps);

	CurrentBandwidthMeasurementInBps.store(AverageBps);
}

void UDownlinkBandwidthMeasurementToolSubsystem::AugmentBandwidthMeasurement(uint64& MeasurementToAlterInBytes) const
{
	// This will do nothing at the moment, but as we have need for certain cases,
	// like platform considerations, they will go here
}

void UDownlinkBandwidthMeasurementToolSubsystem::RecordBandwidthHistory(const uint64 CalculatedBytesPerSecond)
{
	if (CalculatedBytesPerSecond == 0)
	{
		return;
	}

	UE::TScopeLock Lock(HistoryMutex);

	if (RequestMemoryThroughputHistory.Num() >= BWMT::GMaxThroughputHistory)
	{
		// If we are at the limit we need to remove the oldest element
		RequestMemoryThroughputHistory.RemoveAt(0);
	}

	RequestMemoryThroughputHistory.Add(CalculatedBytesPerSecond);
}

void UDownlinkBandwidthMeasurementToolSubsystem::ClearHistory()
{
	UE::TScopeLock Lock(HistoryMutex);
	RequestMemoryThroughputHistory.Empty(BWMT::GMaxThroughputHistory);
}

TOptional<IBandwidthMeasurementToolFeature::FMeasurementQualityStats> UDownlinkBandwidthMeasurementToolSubsystem::ComputeMeasurementQuality() const
{
	const TArray<uint64>& History = TelemetryData.RecentHistory;
	if (History.Num() < 2)
	{
		return {};
	}

	FMeasurementQualityStats Stats;
	Stats.MinBps = TNumericLimits<uint64>::Max();
	Stats.MaxBps = 0;
	double Sum = 0.0;
	for (uint64 Val : History)
	{
		Sum += static_cast<double>(Val);
		Stats.MinBps = FMath::Min(Stats.MinBps, Val);
		Stats.MaxBps = FMath::Max(Stats.MaxBps, Val);
	}

	const double Mean = Sum / History.Num();
	if (Mean > 0.0)
	{
		double SumSqDiff = 0.0;
		for (uint64 Val : History)
		{
			SumSqDiff += FMath::Square(static_cast<double>(Val) - Mean);
		}
		const double StdDev = FMath::Sqrt(SumSqDiff / (History.Num() - 1));
		Stats.VariancePercent = static_cast<float>((StdDev / Mean) * 100.0);
	}

	return Stats;
}

void UDownlinkBandwidthMeasurementToolSubsystem::Log(bool bPrint)
{
	constexpr const FStringView CategoryName = TEXT("Bandwidth Measurement Tool");
	constexpr const float CategoryScale = 2.0f;
	constexpr const float EntryScale = 1.25;
	const FColor CategoryColor = FColor::Emerald;
	const FColor EntryColor = FColor::Cyan;
	TArray<FString> LogText;

	auto WriteLogEntry = [bPrint, &LogText, &CategoryName](FString& Message, float Scale, FColor Color, bool bIsSubHeader = false)
	{
		IClientBandwidthGlobalDelegates::AddTextToDebugDisplay(CategoryName, Message, Scale, Color, bIsSubHeader);
		if (bPrint)
		{
			LogText.Add(Message);
		}
	};

	// Safety since multiple calls can act like a tick
	IClientBandwidthGlobalDelegates::ClearDebugInfoForTick(CategoryName);

	FString PrintMsg = TEXT("UDownlinkBandwidthMeasurementToolSubsystem Telemetry Data:");
	WriteLogEntry(PrintMsg, CategoryScale, CategoryColor, true);

	PrintMsg = FString::Printf(TEXT("Finished Requests: %llu\t\t Completed Requests: %llu\t\t Post-Warmup Completed: %llu"), 
							   TelemetryData.FinishRequestCount.load(), TelemetryData.CompleteRequestCount.load(), TelemetryData.PostWarmupCompleteRequestCount.load());
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Final Received Bytes: %llu\t\t Raw Bps: %llu"),
							   TelemetryData.RecentReportedBytesReceived.load(), TelemetryData.RecentMeasurementInBps.load());
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Measured Time: %f\t\t Measurement Count: %llu"),
							   TelemetryData.RecentMeasurementTime.load(), TelemetryData.RecentMeasurementCount.load());
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = TEXT("UDownlinkBandwidthMeasurementToolSubsystem Historical Measurements:");
	WriteLogEntry(PrintMsg, CategoryScale, CategoryColor, true);

	for (const uint64& Measurement : TelemetryData.RecentHistory)
	{
		PrintMsg = FString::Printf(TEXT("Previous Bps: %llu"), Measurement);
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);
	}

	PrintMsg = FString::Printf(TEXT("Historical Avg Bps: %llu"), TelemetryData.RecentAverageInBps.load());
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	if (bPrint)
	{
		for (FString& Text : LogText)
		{
			UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "%ls", *Text);
		}
	}
}
