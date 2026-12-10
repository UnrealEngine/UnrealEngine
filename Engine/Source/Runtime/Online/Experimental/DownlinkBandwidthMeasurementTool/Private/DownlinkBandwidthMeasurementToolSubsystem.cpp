// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DownlinkBandwidthMeasurementToolSubsystem.h"
#include "Misc/App.h"
#include "BandwidthDebugDelegates.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "Math/NumericLimits.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeLock.h"
#include "Misc/TransactionallySafeCriticalSection.h"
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

	static bool GAllowHeadlessMeasurement = false;
	static FAutoConsoleVariableRef CVarBWMTAllowHeadlessMeasurement(
		TEXT("net.BWMT.AllowHeadless"),
		GAllowHeadlessMeasurement,
		TEXT("If true, the Bandwidth Measurement Tool can run measurements in clients that can't render (bots, -nullrhi automation)."),
		ECVF_Default);
}

bool UDownlinkBandwidthMeasurementToolSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (IsRunningCommandlet() || IsRunningCookCommandlet())
	{
		return false;
	}
	// Engine subsystems are also created for UEditorEngine; only run there if PIE measurement is allowed
	if (GIsEditor && !BWMT::GAllowMeasurementInPIE)
	{
		return false;
	}

	// No render/DS check here: the subsystem exists in clients, dedicated servers, listen servers
	// and headless processes alike. Whether a measurement runs is decided at runtime by the
	// process role and IsMethodAllowed().
	// 
	// Defer to a game-side override when one is configured to exist. This means we can respect whether 
	// the base class should be created if a licensee has a module with a child class that has yet to be loaded.
	bool bCreateDefaultImplementation = true;
	GConfig->GetBool(TEXT("BandwidthMeasurementTool"), TEXT("bCreateDefaultImplementation"),
		bCreateDefaultImplementation, GEngineIni);
	if (GetClass() == UDownlinkBandwidthMeasurementToolSubsystem::StaticClass() && !bCreateDefaultImplementation)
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

	Role = (IsRunningDedicatedServer()) ? BWMT::EBWMTProcessRole::DedicatedServer : BWMT::EBWMTProcessRole::Client;
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(this, &UDownlinkBandwidthMeasurementToolSubsystem::HandleWorldCleanup);
	
#if WITH_EDITOR
	if (GIsEditor)
	{
		PIEEndedHandle = FWorldDelegates::OnPIEEnded.AddUObject(this, &UDownlinkBandwidthMeasurementToolSubsystem::HandlePIEEnded);
	}
#endif

	if (ShouldAutoConfigureOnInitialization())
	{
		// For cases where there is no game-side override of this class, we allow Downloading by default.
		SetDownloadingAllowed(true);
		PerformInitialConfiguration();
	}

	UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "UDownlinkBandwidthMeasurementToolSubsystem Initialized");
}

void UDownlinkBandwidthMeasurementToolSubsystem::Deinitialize()
{
	//No call to Super needed

#if WITH_EDITOR
	FWorldDelegates::OnPIEEnded.Remove(PIEEndedHandle);
	PIEEndedHandle.Reset();
#endif

	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
	WorldCleanupHandle.Reset();

	// Engine subsystems Deinitialize in UEngine::PreExit. The core ticker was already reset in
	// FEngineLoop::Exit (RemoveTicker on a stale handle is a no-op), and the HTTP module is still
	// loaded, so Cancel() is safe here.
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
	check(IsInGameThread());

	// Every call: re-read the ini URL, so a hot-fixed URL is picked up on the next login
	if (GetRole() != BWMT::EBWMTProcessRole::DedicatedServer)
	{
		FHttpMeasurementMethod::LoadConfiguration();
	}

	// One-time setup. With one engine subsystem per process, the game can call this once per
	// game instance (PIE clients, each PIE session, re-login). Registering again would add a
	// duplicate FDownlinkBandwidthManager callback and re-register the console commands.
	if (!bIsConfigured)
	{
		ensureMsgf(IModularFeatures::Get().GetModularFeatureImplementationCount(IBandwidthMeasurementToolFeature::GetModuleFeatureName()) == 0,
			TEXT("A second IBandwidthMeasurementToolFeature is being registered (%ls). Check bCreateDefaultImplementation."), *GetClass()->GetName());

		IModularFeatures::Get().RegisterModularFeature(IBandwidthMeasurementToolFeature::GetModuleFeatureName(), this);

		// Command to manually run a measurement. HandleMethodDone logs the result.
		ManualBandwidthMeasurementTestCommand = MakeUnique<FAutoConsoleCommand>(
			TEXT("net.BWMT.ManualMeasure"),
			TEXT("Starts a manual run of the bandwidth measurement tool and will log the resulting value."),
			FConsoleCommandDelegate::CreateLambda([this]()
				{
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

		if (GetRole() != BWMT::EBWMTProcessRole::DedicatedServer)
		{
			HttpMethod = MakeShared<FHttpMeasurementMethod>(TelemetryData);

			// Hard setting here will be changed to a selection type later when we have other measurement options
			ActiveMethod = HttpMethod.Get();
		}

		EnableChangedDelegate = BWMT::CVarBWMTEnableMeasurementTool->OnChangedDelegate().AddLambda([this](IConsoleVariable* Var)
			{
				if (Var->GetBool())
				{
					BeginMeasurement();
				}
			});

		bIsConfigured = true;
	}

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

FBandwidthTelemetrySnapshot UDownlinkBandwidthMeasurementToolSubsystem::GetTelemetrySnapshot() const
{
	FBandwidthTelemetrySnapshot Snapshot;

	// The request counters change during a run, and will show the live state at the time of the call
	Snapshot.FinishRequestCount = TelemetryData.FinishRequestCount.load();
	Snapshot.CompleteRequestCount = TelemetryData.CompleteRequestCount.load();
	Snapshot.PostWarmupCompleteRequestCount = TelemetryData.PostWarmupCompleteRequestCount.load();

	UE::TScopeLock Lock(HistoryMutex);
	Snapshot.RecentReportedBytesReceived = TelemetryData.RecentReportedBytesReceived;
	Snapshot.RecentMeasurementTime = TelemetryData.RecentMeasurementTime;
	Snapshot.RecentMeasurementInBps = TelemetryData.RecentMeasurementInBps;
	Snapshot.RecentMeasurementCount = TelemetryData.RecentMeasurementCount;
	Snapshot.RecentAverageInBps = TelemetryData.RecentAverageInBps;

	if (const FMeasurementSamples* History = HistoryByMethod.Find(LastResultMethod))
	{
		Snapshot.RecentHistory = History->Samples;
	}
	return Snapshot;
}

#if WITH_EDITOR
void UDownlinkBandwidthMeasurementToolSubsystem::HandlePIEEnded(UGameInstance* GameInstance)
{
	// Before Phase 2 each PIE game instance owned a subsystem, so a run and its history ended with PIE.
	// Keep that: stop any run and start the next PIE session with empty history.
	if (ActiveMethod && ActiveMethod->IsRunning())
	{
		ActiveMethod->Cancel();
	}
	ClearHistory();
}
#endif

void UDownlinkBandwidthMeasurementToolSubsystem::HandleWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	// UGameEngine::PreExit cleans up worlds before UEngine::PreExit broadcasts OnEnginePreExit, where
	// telemetry flushes the HTTP manager and waits for every open request. Cancel here so an active run
	// does not delay exit until its request timeout. Before Phase 2, game-instance shutdown did this.
	if (IsEngineExitRequested() && ActiveMethod && ActiveMethod->IsRunning())
	{
		ActiveMethod->Cancel();
	}

	// Phase 4: end the client and server SLoPS sessions that belong to this world.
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

	const FName MethodName = ActiveMethod->GetName();
	if (!IsMethodAllowed(MethodName, nullptr))
	{
		UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "%ls measurement not allowed by IsMethodAllowed. No Measurement will be performed.", *MethodName.ToString());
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


bool UDownlinkBandwidthMeasurementToolSubsystem::IsMethodAllowed(FName MethodName, const UWorld* World) const
{
	// Headless clients (bots, -nullrhi automation) don't measure unless explicitly enabled
	if (Role == BWMT::EBWMTProcessRole::Client && !FApp::CanEverRender() && !BWMT::GAllowHeadlessMeasurement)
	{
		UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "%ls measurement refused: this client can't render and net.BWMT.AllowHeadless is false.", *MethodName.ToString());
		return false;
	}

	if (MethodName == BWMT::MethodNames::Http)
    {
        // HTTP/CDN is client-only.
        if (Role == BWMT::EBWMTProcessRole::DedicatedServer)
        {
            UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "Http measurement refused: HTTP/CDN measurement does not run on a dedicated server.");
            return false;
        }

        // HTTP is process-wide (World is null), so check every world context
        bool bHasPIEWorld = false;
        if (GEngine)
        {
            for (const FWorldContext& Context : GEngine->GetWorldContexts())
            {
                if (Context.WorldType == EWorldType::PIE)
                {
                    bHasPIEWorld = true;
                    break;
                }
            }
        }

        if (bHasPIEWorld && !BWMT::GAllowMeasurementInPIE)
        {
            UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "Bandwidth Measurement attempted in a PIE session and net.BWMT.AllowInPIE is false. No Measurement will be performed.");
            return false;
        }

        // Makes sure the subsystem only exists inside a PIE game instance, so the editor never measures outside PIE.
        if (GIsEditor && !bHasPIEWorld)
        {
            UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "Http measurement refused: the editor measures only during a PIE session.");
            return false;
        }

        return true;
    }

	// TODO: Add SLoPS method case checks

    // Unknown method: refuse.
    UE_LOGF(LogDownlinkBandwidthMeasurementTool, Warning, "%ls measurement refused: no policy for this method.", *MethodName.ToString());
    return false;
}

void UDownlinkBandwidthMeasurementToolSubsystem::HandleMethodDone(const FBandwidthMeasurementResult& Result)
{
	if (!Result.bValid)
	{
		UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "Discarded %ls measurement (%ls) after %.2f s.",
			*Result.MethodName.ToString(), *Result.TerminationReason, Result.DurationSeconds);
		return;
	}

	if (!ensureMsgf(!Result.MethodName.IsNone(), TEXT("Measurement method returned a result without a name")))
	{
		return;
	}

	uint64 BytesPerSecond = Result.BytesPerSecond;
	AugmentBandwidthMeasurement(BytesPerSecond);

	uint64 AverageBps = SetTelemetryAndGetAverageBandwidth(Result, BytesPerSecond);

	CurrentBandwidthMeasurementInBps.store(AverageBps);

	// Broadcast outside the lock so subscribers can call back in
	OnBandwidthMeasurementComplete.Broadcast(AverageBps);
	Log(false);
	UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "UDownlinkBandwidthMeasurementToolSubsystem has measured a bandwidth of %llu Bps.", CurrentBandwidthMeasurementInBps.load());
}

void UDownlinkBandwidthMeasurementToolSubsystem::AugmentBandwidthMeasurement(uint64& MeasurementToAlterInBytes) const
{
	// This will do nothing at the moment, but as we have need for certain cases,
	// like platform considerations, they will go here
}

uint64 UDownlinkBandwidthMeasurementToolSubsystem::SetTelemetryAndGetAverageBandwidth(const FBandwidthMeasurementResult& Result, const uint64 CalculatedBytesPerSecond)
{
	UE::TScopeLock Lock(HistoryMutex);

	FMeasurementSamples& History = HistoryByMethod.FindOrAdd(Result.MethodName);
	if (CalculatedBytesPerSecond != 0)
	{
		if (History.Samples.Num() >= BWMT::GMaxThroughputHistory)
		{
			const int32 ReductionAmount = FMath::Min(History.Samples.Num(), History.Samples.Num() - BWMT::GMaxThroughputHistory + 1);
			History.Samples.RemoveAt(0, ReductionAmount);
		}
		History.Samples.Add(CalculatedBytesPerSecond);
	}

	const uint64 Count = static_cast<uint64>(History.Samples.Num());
	uint64 AverageBps = 0;
	for (uint64 Measurement : History.Samples)
	{
		AverageBps = BandwidthHelpers::SafeIncrementForUInt64(AverageBps, Measurement / Count);
	}

	TelemetryData.RecentMeasurementCount = Count;
	TelemetryData.RecentAverageInBps = AverageBps;
	TelemetryData.RecentReportedBytesReceived = Result.BytesConsumed;
	TelemetryData.RecentMeasurementTime = Result.DurationSeconds;
	TelemetryData.RecentMeasurementInBps = Result.BytesPerSecond;
	LastResultMethod = Result.MethodName;
	return AverageBps;
}

void UDownlinkBandwidthMeasurementToolSubsystem::ClearHistory()
{
	UE::TScopeLock Lock(HistoryMutex);
	for (TPair<FName, FMeasurementSamples>& Pair : HistoryByMethod)
	{
		Pair.Value.Samples.Empty();
	}

	// Fixes stale stats after PIE ends
	TelemetryData.RecentMeasurementCount = 0;
	TelemetryData.RecentAverageInBps = 0;
}

TOptional<IBandwidthMeasurementToolFeature::FMeasurementQualityStats> UDownlinkBandwidthMeasurementToolSubsystem::ComputeMeasurementQuality() const
{
	TArray<uint64> History = GetTelemetrySnapshot().RecentHistory;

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

	const FBandwidthTelemetrySnapshot Snapshot = GetTelemetrySnapshot();

	FString PrintMsg = TEXT("UDownlinkBandwidthMeasurementToolSubsystem Telemetry Data:");
	WriteLogEntry(PrintMsg, CategoryScale, CategoryColor, true);

	PrintMsg = FString::Printf(TEXT("Finished Requests: %llu\t\t Completed Requests: %llu\t\t Post-Warmup Completed: %llu"), 
		Snapshot.FinishRequestCount, Snapshot.CompleteRequestCount, Snapshot.PostWarmupCompleteRequestCount);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Final Received Bytes: %llu\t\t Raw Bps: %llu"),
		Snapshot.RecentReportedBytesReceived, Snapshot.RecentMeasurementInBps);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = FString::Printf(TEXT("Measured Time: %f\t\t Measurement Count: %llu"),
		Snapshot.RecentMeasurementTime, Snapshot.RecentMeasurementCount);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	PrintMsg = TEXT("UDownlinkBandwidthMeasurementToolSubsystem Historical Measurements:");
	WriteLogEntry(PrintMsg, CategoryScale, CategoryColor, true);

	for (const uint64& Measurement : Snapshot.RecentHistory)
	{
		PrintMsg = FString::Printf(TEXT("Previous Bps: %llu"), Measurement);
		WriteLogEntry(PrintMsg, EntryScale, EntryColor);
	}

	PrintMsg = FString::Printf(TEXT("Historical Avg Bps: %llu"), Snapshot.RecentAverageInBps);
	WriteLogEntry(PrintMsg, EntryScale, EntryColor);

	if (bPrint)
	{
		for (FString& Text : LogText)
		{
			UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "%ls", *Text);
		}
	}
}
