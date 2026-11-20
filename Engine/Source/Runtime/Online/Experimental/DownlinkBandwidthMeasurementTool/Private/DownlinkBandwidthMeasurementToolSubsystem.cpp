// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownlinkBandwidthMeasurementToolSubsystem.h"
#include "Misc/App.h"
#include "BandwidthDebugDelegates.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "Math/NumericLimits.h"
#include "Methods/BaseBandwidthMeasurementMethod.h"
#include "Methods/HTTPMeasurementMethod.h"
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

	if (ActiveMethod)
	{
		ActiveMethod->Cancel();
	}

	OnBandwidthMeasurementComplete.Clear();

	BWMT::CVarBWMTEnableMeasurementTool->OnChangedDelegate().Remove(EnableChangedDelegate);
	EnableChangedDelegate.Reset();

	HttpMethod.Reset();
	ActiveMethod = nullptr;

	IModularFeatures::Get().UnregisterModularFeature(IBandwidthMeasurementToolFeature::GetModuleFeatureName(), this);
}

bool UDownlinkBandwidthMeasurementToolSubsystem::IsBandwidthBeingMeasured() const
{
	if (ActiveMethod)
	{
		return ActiveMethod->IsRunning();
	}

	return false;
}

float UDownlinkBandwidthMeasurementToolSubsystem::GetTimeNeededForMeasurement() const
{
	if (ActiveMethod)
	{
		return ActiveMethod->GetTimeNeeded();
	}

	// prevents invalid data for system checks that occur prior to ActiveMethod initialization
	return FHttpMeasurementMethod::GetConfiguredMeasurementTime();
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

	// Static load for configuration will handle any possible construction needs for data
	FHttpMeasurementMethod::LoadConfiguration();
	if (!HttpMethod.IsValid())
	{
		HttpMethod = MakeShared<FHttpMeasurementMethod>(TelemetryData);

		// Hard setting here will be changed to a selection type later when we have other measurement options
		ActiveMethod = HttpMethod.Get();
	}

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

void UDownlinkBandwidthMeasurementToolSubsystem::RegisterForCompletedMeasurement(TFunction<void(uint64)>&& FunctionPtr)
{
	if (FunctionPtr.IsSet())
	{
		OnBandwidthMeasurementComplete.AddLambda(MoveTemp(FunctionPtr));
	}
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

	if (!ActiveMethod)
	{
		UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "Bandwidth Measurement attempted with no measurement method available. No Measurement will be performed.");
		return;
	}

	if (!ActiveMethod->Start([this](const FBandwidthMeasurementResult& Result)
		{
			HandleMethodDone(Result);
		}))
	{
		UE_LOGF(LogDownlinkBandwidthMeasurementTool, Warning, "%ls measurement refused to start. No Measurement will be performed.",
			*ActiveMethod->GetName().ToString());
	}
}

void UDownlinkBandwidthMeasurementToolSubsystem::HandleMethodDone(const FBandwidthMeasurementResult& Result)
{
	if (!Result.bValid)
	{
		UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "Discarded %ls measurement (%ls) after %.2f s.",
			*Result.MethodName.ToString(), *Result.TerminationReason, Result.DurationSeconds);
		return;
	}

	TelemetryData.RecentReportedBytesReceived.store(Result.BytesConsumed);
	TelemetryData.RecentMeasurementTime.store(Result.DurationSeconds);
	TelemetryData.RecentMeasurementInBps.store(Result.BytesPerSecond);

	uint64 BytesPerSecond = Result.BytesPerSecond;
	AugmentBandwidthMeasurement(BytesPerSecond);

	ensureMsgf(!Result.MethodName.IsNone(), TEXT("Measurement method returned a result without a name"));
	const uint64 AverageBps = RecordAndAverageHistory(Result.MethodName, BytesPerSecond);

	CurrentBandwidthMeasurementInBps.store(AverageBps);

	// Broadcast the measurement to any subscribers
	OnBandwidthMeasurementComplete.Broadcast(CurrentBandwidthMeasurementInBps.load());
	Log(false);
	UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "UDownlinkBandwidthMeasurementToolSubsystem has measured a bandwidth of %llu Bps.", CurrentBandwidthMeasurementInBps.load());
}

void UDownlinkBandwidthMeasurementToolSubsystem::AugmentBandwidthMeasurement(uint64& MeasurementToAlterInBytes) const
{
	// This will do nothing at the moment, but as we have need for certain cases,
	// like platform considerations, they will go here
}

uint64 UDownlinkBandwidthMeasurementToolSubsystem::RecordAndAverageHistory(const FName MethodName, const uint64 CalculatedBytesPerSecond)
{
	{
		UE::TScopeLock Lock(HistoryMutex);

		FMeasurementSamples& History = HistoryByMethod.FindOrAdd(MethodName);

		// Zero results are not recorded, as before
		if (CalculatedBytesPerSecond != 0)
		{
			if (History.Samples.Num() >= BWMT::GMaxThroughputHistory)
			{
				// If we are at the limit we need to remove the oldest elements
				const int32 ReductionAmount = FMath::Min(History.Samples.Num(), History.Samples.Num() - BWMT::GMaxThroughputHistory + 1);
				History.Samples.RemoveAt(0, ReductionAmount);
			}
			History.Samples.Add(CalculatedBytesPerSecond);
		}

		TelemetryData.RecentHistory = History.Samples;
	}

	const uint64 Count = static_cast<uint64>(TelemetryData.RecentHistory.Num());
	uint64 AverageBps = 0;
	for (uint64 Measurement : TelemetryData.RecentHistory)
	{
		// Divide each entry before accumulating to prevent rollover on the sum
		AverageBps = BandwidthHelpers::SafeIncrementForUInt64(AverageBps, Measurement / Count);
	}

	TelemetryData.RecentMeasurementCount.store(Count);
	TelemetryData.RecentAverageInBps.store(AverageBps);

	return AverageBps;
}

void UDownlinkBandwidthMeasurementToolSubsystem::ClearHistory()
{
	UE::TScopeLock Lock(HistoryMutex);

	for (TPair<FName, FMeasurementSamples>& Pair : HistoryByMethod)
	{
		Pair.Value.Samples.Empty();
	}
}

TOptional<IBandwidthMeasurementToolFeature::FMeasurementQualityStats> UDownlinkBandwidthMeasurementToolSubsystem::ComputeMeasurementQuality() const
{
	TArray<uint64> History;
	{
		UE::TScopeLock Lock(HistoryMutex);
		History = TelemetryData.RecentHistory;
	}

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

	TArray<uint64> History;
	{
		UE::TScopeLock Lock(HistoryMutex);
		History = TelemetryData.RecentHistory;
	}

	for (const uint64& Measurement : History)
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
