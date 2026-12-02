// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncFunctionResult/AsyncFunctionResultContext.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "Containers/Ticker.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogVerbosity.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Net/NetworkMetricsConfig.h"
#include "Net/NetworkMetricsDatabase.h"
#include "Net/NetworkMetricsDefs.h"
#include "Net/NetworkMetricsMutators.h"
#include "Net/NetworkProfiler.h"
#include "NetworkReplicationSubsystem.h"
#include "Stats/Stats.h"
#include "Tasks/Task.h"
#include "Tests/NetTestHelpers.h"
#include "Tests/NetworkReplicationSubsystemTestTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

#include <atomic>
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::Net::Private::NetworkReplicationSubsystemTests
{

constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/** Reads UNetworkReplicationSubsystem's private sampling state. */
struct FSubsystemTestAccessor
{
	/** Number of SampleMetrics calls that haven't finished. */
	static int32 GetNumPendingSamples(const UNetworkReplicationSubsystem& Subsystem)
	{
		return Subsystem.PendingSamples.Num();
	}

	/** Whether the subsystem is bound to FWorldDelegates::OnWorldTickEnd and the core ticker, which it is only while samples are pending. */
	static bool IsBoundToWorldTickEnd(const UNetworkReplicationSubsystem& Subsystem)
	{
		return Subsystem.WorldTickEndHandle.IsValid() && Subsystem.CoreTickerHandle.IsValid();
	}

	/** Number of pending samples whose window is waiting for the driver's next StatPeriod update. */
	static int32 GetNumSamplesAwaitingStatPeriodUpdate(const UNetworkReplicationSubsystem& Subsystem)
	{
		int32 Count = 0;
		for (const FNetworkMetricsPendingSample& Sample : Subsystem.PendingSamples)
		{
			Count += Sample.bAwaitingStatPeriodUpdate ? 1 : 0;
		}
		return Count;
	}

	/** Moves every pending sample's request time back by Seconds, so its wait for a StatPeriod update can time out without real waiting. */
	static void AgeSampleRequests(UNetworkReplicationSubsystem& Subsystem, double Seconds)
	{
		for (FNetworkMetricsPendingSample& Sample : Subsystem.PendingSamples)
		{
			Sample.RequestPlatformSeconds -= Seconds;
		}
	}
};

/** A server with clients, and a subsystem instance of the test's own so no state leaks between tests. */
struct FSubsystemTestWorlds
{
	explicit FSubsystemTestWorlds(EReplicationSystem ReplicationSystem = EReplicationSystem::Iris, int32 NumClients = 1)
		: TestWorlds(FTestWorldEngineParams(ReplicationSystem))
		, Subsystem(NewObject<UNetworkReplicationSubsystem>())
	{
		bClientsConnected = true;
		for (int32 ClientIndex = 0; ClientIndex < NumClients; ++ClientIndex)
		{
			bClientsConnected &= TestWorlds.CreateAndConnectClient();
		}

		// A fresh driver has never updated its StatPeriod metrics, so a sample on it would wait up to a StatPeriod of wall time for
		// the first update, longer than most tests tick for. Collecting from the start, with one update forced, lets samples start at
		// the next tick end. Tests of collection turn it back off with FScopedNetStatsFromListenersOnly.
		TArray<UNetDriver*> Drivers = { TestWorlds.Server.GetNetDriver() };
		for (const FTestWorldInstance& Client : TestWorlds.Clients)
		{
			Drivers.Add(Client.GetNetDriver());
		}
		for (UNetDriver* Driver : Drivers)
		{
			if (Driver)
			{
				Driver->bCollectNetStats = true;
				Driver->StatUpdateTime = 0.0;
			}
		}
		TestWorlds.TickAll(1);
	}

	/** Ends pending samples while the worlds are still alive. */
	~FSubsystemTestWorlds()
	{
		Subsystem->Deinitialize();
	}

	UNetDriver* GetServerDriver() const
	{
		return TestWorlds.Server.GetNetDriver();
	}

	UWorld* GetServerWorld() const
	{
		return TestWorlds.Server.GetWorld();
	}

	// Declared before the worlds so it's destroyed after them, since their teardown clears GWorld.
	FScopedNetTestPIERestoration PIERestoration;
	FTestWorlds TestWorlds;
	// UWorld::Tick can collect garbage, and nothing else references the subsystem.
	TStrongObjectPtr<UNetworkReplicationSubsystem> Subsystem;
	bool bClientsConnected = false;
};

/** Calls Func within a script frame and returns the script error it raised, empty if none. */
FString CaptureScriptError(TFunction<void()>&& Func)
{
	FScopedScriptExceptionCapture Capture;
	FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Func));
	return Capture.GetCapturedMessage();
}

/**
 * Turns off net.EnableNetStats and bCollectNetStats on a driver while in scope, so IsCollectingNetStats() only reflects listeners
 * owned by the metrics database. The Stats system can't be turned off, so while it's collecting, this can't be observed.
 */
class FScopedNetStatsFromListenersOnly
{
public:
	FScopedNetStatsFromListenersOnly(FAutomationTestBase& Test, UNetDriver* InDriver)
		: Driver(InDriver)
		, EnableNetStats(IConsoleManager::Get().FindConsoleVariable(TEXT("net.EnableNetStats")))
	{
		bSavedCollectNetStats = Driver->bCollectNetStats != 0;
		Driver->bCollectNetStats = false;

		if (EnableNetStats)
		{
			bSavedEnableNetStats = EnableNetStats->GetBool();
			bSavedSetByConsole = (EnableNetStats->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;

			// Console is the highest SetBy priority, so the override wins over however the cvar was set.
			EnableNetStats->Set(false, ECVF_SetByConsole);
		}

		bCanObserveCollection = !Driver->IsCollectingNetStats();
		if (!bCanObserveCollection)
		{
			// Only the Stats system may legitimately keep collection on here, so anything else is a regression rather than a reason to skip.
			bool bStatsSystemCollecting = false;
#if STATS
			bStatsSystemCollecting = FThreadStats::IsCollectingData();
#endif
			if (bStatsSystemCollecting)
			{
				Test.AddWarning(TEXT("The Stats system is collecting, which keeps net stats collected, so stats collection checks are skipped."));
			}
			else
			{
				Test.AddError(TEXT("IsCollectingNetStats() is true with bCollectNetStats and net.EnableNetStats off and no runtime listeners."));
			}
		}
	}

	~FScopedNetStatsFromListenersOnly()
	{
		if (UNetDriver* DriverPtr = Driver.Get())
		{
			DriverPtr->bCollectNetStats = bSavedCollectNetStats;
		}

		if (EnableNetStats)
		{
			if (bSavedSetByConsole)
			{
				EnableNetStats->Set(bSavedEnableNetStats, ECVF_SetByConsole);
			}
			else
			{
				// Drops the console-level override so the value and priority come from the remaining history.
				EnableNetStats->Unset(ECVF_SetByConsole);
				if (EnableNetStats->GetBool() != bSavedEnableNetStats)
				{
					// Without cvar history, Unset can't recover the old value.
					EnableNetStats->Set(bSavedEnableNetStats, ECVF_SetByCode);
				}
			}
		}
	}

	bool CanObserveCollection() const
	{
		return bCanObserveCollection;
	}

private:
	TWeakObjectPtr<UNetDriver> Driver;
	IConsoleVariable* EnableNetStats = nullptr;
	bool bSavedCollectNetStats = false;
	bool bSavedEnableNetStats = false;
	bool bSavedSetByConsole = false;
	bool bCanObserveCollection = false;
};

const FNetDriverInfo* FindDriverInfo(const TArray<FNetDriverInfo>& Infos, const UWorld* World, FName NetDriverName)
{
	return Infos.FindByPredicate([World, NetDriverName](const FNetDriverInfo& Info)
	{
		return Info.World == World && Info.NetDriverName == NetDriverName;
	});
}

/** The result points into Infos, so a temporary array would leave it dangling. */
const FNetDriverInfo* FindDriverInfo(TArray<FNetDriverInfo>&& Infos, const UWorld* World, FName NetDriverName) = delete;

/** Whether the clients connected and the server has a driver. Fails the test otherwise. */
bool TestServerReady(FAutomationTestBase& Test, const FSubsystemTestWorlds& Worlds, const UNetDriver* Driver)
{
	return Test.TestTrue(TEXT("The clients connected"), Worlds.bClientsConnected) && Test.TestNotNull(TEXT("The server has a driver"), Driver);
}

const FNetworkMetricValue* FindValue(const TArray<FNetworkMetricValue>& Values, FName Name)
{
	return Values.FindByPredicate([Name](const FNetworkMetricValue& Value) { return Value.Name == Name; });
}

void TestListNetDrivers(FAutomationTestBase& Test, EReplicationSystem ReplicationSystem)
{
	const bool bExpectIris = ReplicationSystem == EReplicationSystem::Iris;
	const FString Suffix = bExpectIris ? TEXT(" (Iris)") : TEXT(" (Generic)");

	FSubsystemTestWorlds Worlds(ReplicationSystem, 2);
	if (!Test.TestTrue(TEXT("Both clients connected") + Suffix, Worlds.bClientsConnected))
	{
		return;
	}

	const TArray<FNetDriverInfo> Infos = Worlds.Subsystem->ListNetDrivers();

	auto TestDriver = [&Test, &Infos, &Suffix, bExpectIris](const FTestWorldInstance& Instance, const TCHAR* Label, bool bExpectServer, int32 ExpectedConnections)
	{
		const FString What = FString(Label) + Suffix;
		const UNetDriver* Driver = Instance.GetNetDriver();
		const FWorldContext* Context = Instance.GetWorldContext();
		const FNetDriverInfo* Info = FindDriverInfo(Infos, Instance.GetWorld(), NAME_GameNetDriver);
		if (!Test.TestNotNull(What + TEXT(" is listed"), Info) || !Driver || !Context)
		{
			return;
		}

		Test.TestEqual(What + TEXT(" definition"), Info->NetDriverDefinition, Driver->GetNetDriverDefinition());
		Test.TestEqual(What + TEXT(" bIsServer"), Info->bIsServer, bExpectServer);
		Test.TestEqual(What + TEXT(" NumConnections"), Info->NumConnections, ExpectedConnections);
		Test.TestTrue(What + TEXT(" is a PIE world"), Info->WorldType == EWorldType::PIE);
		Test.TestEqual(What + TEXT(" PIEInstance"), Info->PIEInstance, Context->PIEInstance);
		Test.TestEqual(What + TEXT(" bUsesIris"), Info->bUsesIris, bExpectIris);
		Test.TestFalse(What + TEXT(" isn't a replay driver"), Info->bIsReplayDriver);
		Test.TestTrue(What + TEXT(" updates StatPeriod metrics"), Info->bUpdatesStatPeriodMetrics);
		Test.TestEqual(What + TEXT(" bCollectingNetStats"), Info->bCollectingNetStats, Driver->IsCollectingNetStats());
	};

	TestDriver(Worlds.TestWorlds.Server, TEXT("Server"), true, 2);
	TestDriver(Worlds.TestWorlds.Clients[0], TEXT("First client"), false, 1);
	TestDriver(Worlds.TestWorlds.Clients[1], TEXT("Second client"), false, 1);

	Test.TestNotEqual(TEXT("The clients are different PIE instances") + Suffix,
		Worlds.TestWorlds.Clients[0].GetWorldContext()->PIEInstance, Worlds.TestWorlds.Clients[1].GetWorldContext()->PIEInstance);
}

} // namespace UE::Net::Private::NetworkReplicationSubsystemTests

using namespace UE::Net;
using namespace UE::Net::Private::NetworkReplicationSubsystemTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemListNetDriversTest, "System.Engine.Networking.ReplicationSubsystem.ListNetDrivers", TestFlags)
bool FNetworkReplicationSubsystemListNetDriversTest::RunTest(const FString& Parameters)
{
	TestListNetDrivers(*this, EReplicationSystem::Iris);
	TestListNetDrivers(*this, EReplicationSystem::Generic);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemReadMetricsTest, "System.Engine.Networking.ReplicationSubsystem.ReadMetrics", TestFlags)
bool FNetworkReplicationSubsystemReadMetricsTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds;
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}
	Worlds.TestWorlds.TickAll(5);

	UNetworkMetricsDatabase* Database = Driver->GetMetrics();
	UWorld* World = Worlds.GetServerWorld();

	// ListMetrics: every metric, sorted, each value of the metric's own type.
	{
		TArray<FNetworkMetricValue> Metrics;
		const FString Error = CaptureScriptError([&Metrics, &Worlds, World]() { Metrics = Worlds.Subsystem->ListMetrics(World, NAME_GameNetDriver); });
		TestTrue(TEXT("ListMetrics raises no error"), Error.IsEmpty());

		TArray<FName> ExpectedNames;
		Database->GetMetricNames(ExpectedNames);
		TestEqual(TEXT("ListMetrics lists every metric"), Metrics.Num(), ExpectedNames.Num());

		for (int32 Index = 1; Index < Metrics.Num(); ++Index)
		{
			if (!FNameLexicalLess()(Metrics[Index - 1].Name, Metrics[Index].Name))
			{
				AddError(FString::Printf(TEXT("ListMetrics isn't sorted by name: %s before %s"), *Metrics[Index - 1].Name.ToString(), *Metrics[Index].Name.ToString()));
				break;
			}
		}

		for (const FNetworkMetricValue& Metric : Metrics)
		{
			const TOptional<FNetworkMetricValueVariant> Value = Database->GetValue(Metric.Name);
			if (!TestTrue(FString::Printf(TEXT("Listed metric %s exists"), *Metric.Name.ToString()), Value.IsSet()))
			{
				continue;
			}

			if (Value->IsType<int64>())
			{
				if (TestTrue(FString::Printf(TEXT("%s is an Int64"), *Metric.Name.ToString()), Metric.Value.GetType() == EVariantTypes::Int64))
				{
					TestEqual(FString::Printf(TEXT("%s matches GetInt"), *Metric.Name.ToString()), Metric.Value.GetValue<int64>(), Database->GetInt(Metric.Name));
				}
			}
			else
			{
				if (TestTrue(FString::Printf(TEXT("%s is a Float"), *Metric.Name.ToString()), Metric.Value.GetType() == EVariantTypes::Float))
				{
					TestEqual(FString::Printf(TEXT("%s matches GetFloat"), *Metric.Name.ToString()), Metric.Value.GetValue<float>(), Database->GetFloat(Metric.Name));
				}
			}
		}

		const FNetworkMetricValue* OutPackets = FindValue(Metrics, Metric::OutPacketsPerFrame);
		const FNetworkMetricValue* Jitter = FindValue(Metrics, Metric::AverageJitterInMS);
		TestTrue(TEXT("An int metric is listed as Int64"), OutPackets && OutPackets->Value.GetType() == EVariantTypes::Int64);
		TestTrue(TEXT("A float metric is listed as Float"), Jitter && Jitter->Value.GetType() == EVariantTypes::Float);
	}

	// GetMetrics: the requested metrics, in the requested order. NetDriverName None means GameNetDriver.
	{
		const TArray<FName> Requested = { Metric::AverageJitterInMS, Metric::OutPacketsPerFrame, Metric::InPacketsPerFrame };
		TArray<FNetworkMetricValue> Metrics;
		const FString Error = CaptureScriptError([&Metrics, &Worlds, World, &Requested]() { Metrics = Worlds.Subsystem->GetMetrics(World, NAME_None, Requested); });
		TestTrue(TEXT("GetMetrics raises no error"), Error.IsEmpty());

		if (TestEqual(TEXT("GetMetrics returns one value per requested metric"), Metrics.Num(), Requested.Num()))
		{
			for (int32 Index = 0; Index < Requested.Num(); ++Index)
			{
				TestEqual(TEXT("GetMetrics keeps the requested order"), Metrics[Index].Name, Requested[Index]);
			}
			if (TestTrue(TEXT("GetMetrics reads a float metric as a Float"), Metrics[0].Value.GetType() == EVariantTypes::Float))
			{
				TestEqual(TEXT("GetMetrics reads a float metric"), Metrics[0].Value.GetValue<float>(), Database->GetFloat(Metric::AverageJitterInMS));
			}
			if (TestTrue(TEXT("GetMetrics reads an int metric as an Int64"), Metrics[1].Value.GetType() == EVariantTypes::Int64))
			{
				TestEqual(TEXT("GetMetrics reads an int metric"), Metrics[1].Value.GetValue<int64>(), Database->GetInt(Metric::OutPacketsPerFrame));
			}
		}
	}

	// Errors, none of which may ensure.
	{
		FNetTestEnsureScope EnsureScope;
		const UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();

		TArray<FNetworkMetricValue> Metrics;
		FString Error = CaptureScriptError([&Metrics, Subsystem, World]() { Metrics = Subsystem->GetMetrics(World, NAME_None, { Metric::OutPacketsPerFrame, FName("NoSuchMetric") }); });
		TestTrue(TEXT("An unknown metric raises an error naming it"), Error.Contains(TEXT("NoSuchMetric")));
		TestTrue(TEXT("An unknown metric returns nothing"), Metrics.IsEmpty());

		Error = CaptureScriptError([&Metrics, Subsystem]() { Metrics = Subsystem->ListMetrics(nullptr, NAME_None); });
		TestTrue(TEXT("A null world raises an error"), Error.Contains(TEXT("null")));
		TestTrue(TEXT("A null world returns nothing"), Metrics.IsEmpty());

		Error = CaptureScriptError([&Metrics, Subsystem, World]() { Metrics = Subsystem->ListMetrics(World, FName("NoSuchNetDriver")); });
		TestTrue(TEXT("An unknown driver name raises an error naming it"), Error.Contains(TEXT("NoSuchNetDriver")));
		TestTrue(TEXT("An unknown driver name returns nothing"), Metrics.IsEmpty());

		TestEqual(TEXT("Bad input doesn't ensure"), EnsureScope.GetCount(), 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemUnresolvableWorldsTest, "System.Engine.Networking.ReplicationSubsystem.UnresolvableWorlds", TestFlags)
bool FNetworkReplicationSubsystemUnresolvableWorldsTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds(EReplicationSystem::Iris, 2);
	if (!TestTrue(TEXT("Both clients connected"), Worlds.bClientsConnected))
	{
		return false;
	}

	FNetTestEnsureScope EnsureScope;
	const UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();

	// A client whose instance was shut down: its world has no context any more, and is marked as garbage once the editor finishes
	// tearing the session down, before it's collected.
	{
		UWorld* ShutDownWorld = Worlds.TestWorlds.Clients[1].GetWorld();
		Worlds.TestWorlds.Clients.RemoveAt(1);
		if (TestNotNull(TEXT("The shut down client had a world"), ShutDownWorld))
		{
			TArray<FNetworkMetricValue> Metrics;
			FString Error = CaptureScriptError([&Metrics, Subsystem, ShutDownWorld]() { Metrics = Subsystem->ListMetrics(ShutDownWorld, NAME_None); });
			TestTrue(TEXT("A shut down client's world raises an error"), Error.Contains(TEXT("context")));
			TestTrue(TEXT("A shut down client's world returns nothing"), Metrics.IsEmpty());

			ShutDownWorld->MarkAsGarbage();
			Error = CaptureScriptError([&Metrics, Subsystem, ShutDownWorld]() { Metrics = Subsystem->ListMetrics(ShutDownWorld, NAME_None); });
			TestTrue(TEXT("A shut down client's world marked as garbage raises an error"), Error.Contains(TEXT("destroyed")));
			TestTrue(TEXT("A shut down client's world marked as garbage returns nothing"), Metrics.IsEmpty());
		}
	}

	// A live world with no engine world context.
	{
		UWorld* ContextlessWorld = UWorld::CreateWorld(EWorldType::GamePreview, /*bInformEngineOfWorld*/ false);
		if (TestNotNull(TEXT("A world was created"), ContextlessWorld))
		{
			TestNull(TEXT("The world has no context"), GEngine->GetWorldContextFromWorld(ContextlessWorld));

			TArray<FNetworkMetricValue> Metrics;
			const FString Error = CaptureScriptError([&Metrics, Subsystem, ContextlessWorld]() { Metrics = Subsystem->ListMetrics(ContextlessWorld, NAME_None); });
			TestTrue(TEXT("A world without a context raises an error"), Error.Contains(TEXT("context")));
			TestTrue(TEXT("A world without a context returns nothing"), Metrics.IsEmpty());

			ContextlessWorld->DestroyWorld(/*bInformEngineOfWorld*/ false);
		}
	}

	TestEqual(TEXT("Unresolvable worlds don't ensure"), EnsureScope.GetCount(), 0);

	// The remaining client still resolves.
	TArray<FNetworkMetricValue> Metrics;
	UWorld* ClientWorld = Worlds.TestWorlds.Clients[0].GetWorld();
	const FString Error = CaptureScriptError([&Metrics, Subsystem, ClientWorld]() { Metrics = Subsystem->ListMetrics(ClientWorld, NAME_None); });
	TestTrue(TEXT("A live client world still resolves"), Error.IsEmpty() && !Metrics.IsEmpty());

	return true;
}

namespace UE::Net::Private::NetworkReplicationSubsystemTests
{

/** Sets a reflected FName config property on a mutator. Mutator config properties are often private. */
void SetMutatorNameProperty(TInstancedStruct<FNetworkMetricsMutator>& Mutator, FName PropertyName, FName Value)
{
	const FNameProperty* Property = FindFProperty<FNameProperty>(Mutator.GetScriptStruct(), PropertyName);
	check(Property);
	Property->SetPropertyValue_InContainer(Mutator.GetMutableMemory(), Value);
}

TInstancedStruct<FNetworkMetricsMutator> MakeSumMutator(FName MetricName)
{
	TInstancedStruct<FNetworkMetricsMutator> Mutator;
	Mutator.InitializeAs<FNetworkMetricsSubsystemTestSumMutator>().MetricName = MetricName;
	return Mutator;
}

TInstancedStruct<FNetworkMetricsMutator> MakeLastMutator(FName MetricName)
{
	TInstancedStruct<FNetworkMetricsMutator> Mutator;
	Mutator.InitializeAs<FNetworkMetricsSubsystemTestLastMutator>().MetricName = MetricName;
	return Mutator;
}

FNetworkMetricConfig MakeRow(FName MetricName, const UClass* ListenerClass, const TInstancedStruct<FNetworkMetricsMutator>& Mutator = {})
{
	FNetworkMetricConfig Row;
	Row.MetricName = MetricName;
	Row.Mutator = Mutator;
	Row.Class = ListenerClass;
	return Row;
}

int32 GetNumOwnedListeners(UNetDriver* Driver)
{
	return Driver->GetMetrics()->GetOwnedListeners().Num();
}

/** Reads an Int64 or Float variant as a double, or 0 for anything else. */
double GetNumber(const FVariant& Value)
{
	if (Value.GetType() == EVariantTypes::Int64)
	{
		return static_cast<double>(Value.GetValue<int64>());
	}
	if (Value.GetType() == EVariantTypes::Float)
	{
		return Value.GetValue<float>();
	}
	return 0.0;
}

/**
 * Checks a SampleMetrics call that was refused. Like other async tools, it must report the failure only through its result, already
 * completed with an error, and not raise ScriptError as well: Python gets the error when it awaits the result.
 */
void TestRefusedSample(FAutomationTestBase& Test, const TCHAR* What, const FString& ScriptError, const UNetworkMetricsSampleAsyncResult* Result)
{
	Test.TestTrue(FString::Printf(TEXT("%s raises no script error: %s"), What, *ScriptError), ScriptError.IsEmpty());
	if (!Test.TestNotNull(FString::Printf(TEXT("%s still returns a result"), What), Result))
	{
		return;
	}
	Test.TestTrue(FString::Printf(TEXT("%s returns a completed result"), What), Result->bIsComplete);
	Test.TestFalse(FString::Printf(TEXT("%s puts an error in the result"), What), Result->Error.IsEmpty());
}

/** Starts a sample within a script frame. Fails the test if it raised an error or was refused. */
TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> StartSample(FAutomationTestBase& Test, UNetworkReplicationSubsystem* Subsystem, UWorld* World,
	const TArray<FName>& MetricNames, const TArray<TInstancedStruct<FNetworkMetricsMutator>>& Mutators, float DurationSeconds)
{
	UNetworkMetricsSampleAsyncResult* Result = nullptr;
	const FString Error = CaptureScriptError([&Result, Subsystem, World, &MetricNames, &Mutators, DurationSeconds]()
	{
		Result = Subsystem->SampleMetrics(World, NAME_None, MetricNames, Mutators, DurationSeconds);
	});
	Test.TestTrue(FString::Printf(TEXT("SampleMetrics raises no error: %s"), *Error), Error.IsEmpty());
	if (Test.TestNotNull(TEXT("SampleMetrics returns a result"), Result))
	{
		Test.TestTrue(FString::Printf(TEXT("SampleMetrics doesn't refuse the sample: %s"), *Result->Error), Result->Error.IsEmpty());
	}
	return TStrongObjectPtr<UNetworkMetricsSampleAsyncResult>(Result);
}

/** The sampling listener behind a pending sample: the one listener added to the driver's database since Before was captured. */
UNetworkMetricsSamplingListener* FindNewSamplingListener(UNetDriver* Driver, const TArray<UNetworkMetricsBaseListener*>& Before)
{
	for (UNetworkMetricsBaseListener* Listener : Driver->GetMetrics()->GetOwnedListeners())
	{
		if (!Before.Contains(Listener))
		{
			return Cast<UNetworkMetricsSamplingListener>(Listener);
		}
	}
	return nullptr;
}

TArray<UNetworkMetricsBaseListener*> GetOwnedListenersCopy(UNetDriver* Driver)
{
	TArray<UNetworkMetricsBaseListener*> Listeners;
	for (UNetworkMetricsBaseListener* Listener : Driver->GetMetrics()->GetOwnedListeners())
	{
		Listeners.Add(Listener);
	}
	return Listeners;
}

/** Counts LogNetworkMetrics lines that contain a marker. Thread safe, since the log can be written from any thread. */
class FNetworkMetricsLogCapture : public FOutputDevice
{
public:
	explicit FNetworkMetricsLogCapture(const FString& InMarker)
		: Marker(InMarker)
	{
		GLog->AddOutputDevice(this);
	}

	virtual ~FNetworkMetricsLogCapture() override
	{
		GLog->RemoveOutputDevice(this);
	}

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Category == LogNetworkMetricsName && FCString::Strstr(Message, *Marker) != nullptr)
		{
			NumLines.fetch_add(1);
		}
	}

	virtual bool CanBeUsedOnAnyThread() const override
	{
		return true;
	}

	int32 GetNumLines() const
	{
		GLog->Flush();
		return NumLines.load();
	}

private:
	const FName LogNetworkMetricsName = FName("LogNetworkMetrics");
	FString Marker;
	std::atomic<int32> NumLines = 0;
};

/** Lets LogNetworkMetrics print at Log verbosity while in scope, then restores its boot-time verbosity. */
class FScopedNetworkMetricsLogVerbosity
{
public:
	FScopedNetworkMetricsLogVerbosity()
	{
		GEngine->Exec(nullptr, TEXT("log LogNetworkMetrics Log"));
	}

	~FScopedNetworkMetricsLogVerbosity()
	{
		GEngine->Exec(nullptr, TEXT("log LogNetworkMetrics Default"));
	}
};

/**
 * Removes a driver made by CreateNamedNetDriver that was never initialized. DestroyNamedNetDriver would shut it down, which
 * assumes InitBase created its metrics database.
 */
void RemoveUninitializedNetDriver(UWorld* World, FName NetDriverName)
{
	FWorldContext* Context = GEngine->GetWorldContextFromWorld(World);
	if (Context == nullptr)
	{
		return;
	}

	for (int32 Index = Context->ActiveNetDrivers.Num() - 1; Index >= 0; --Index)
	{
		UNetDriver* Driver = Context->ActiveNetDrivers[Index].NetDriver;
		if (Driver && Driver->NetDriverName == NetDriverName)
		{
			Context->ActiveNetDrivers.RemoveAt(Index);
			Driver->MarkAsGarbage();
		}
	}
}

/** Ticks until DurationSeconds of wall-clock time have passed, for listener intervals, which use platform time. */
void TickForWallClockSeconds(FSubsystemTestWorlds& Worlds, double DurationSeconds)
{
	const double EndTime = FPlatformTime::Seconds() + DurationSeconds;
	Worlds.TestWorlds.TickAllUntil([EndTime]() { return FPlatformTime::Seconds() >= EndTime; }, 0.0166f, 1000000);
}

} // namespace UE::Net::Private::NetworkReplicationSubsystemTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemMutatorTemplatesTest, "System.Engine.Networking.ReplicationSubsystem.GetMetricsMutatorTemplates", TestFlags)
bool FNetworkReplicationSubsystemMutatorTemplatesTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UNetworkReplicationSubsystem> Subsystem(NewObject<UNetworkReplicationSubsystem>());

	TArray<TInstancedStruct<FNetworkMetricsMutator>> Templates;
	const FString Error = CaptureScriptError([&Templates, &Subsystem]() { Templates = Subsystem->GetMetricsMutatorTemplates(); });
	TestTrue(TEXT("GetMetricsMutatorTemplates raises no error"), Error.IsEmpty());

	auto HasTemplate = [&Templates](const UScriptStruct* Struct)
	{
		return Templates.ContainsByPredicate([Struct](const TInstancedStruct<FNetworkMetricsMutator>& Template) { return Template.GetScriptStruct() == Struct; });
	};

	TestTrue(TEXT("The plugin's test mutator is a template"), HasTemplate(FNetworkMetricsSubsystemTestSumMutator::StaticStruct()));
	TestTrue(TEXT("InPacketLoss is a template"), HasTemplate(FNetworkMetricsMutatorInPacketLoss::StaticStruct()));
	TestTrue(TEXT("Percent, which other mutators derive from, is a template"), HasTemplate(FNetworkMetricsMutatorPercent::StaticStruct()));
	TestFalse(TEXT("The abstract base isn't a template"), HasTemplate(FNetworkMetricsMutator::StaticStruct()));

	for (int32 Index = 1; Index < Templates.Num(); ++Index)
	{
		if (Templates[Index - 1].GetScriptStruct()->GetName() > Templates[Index].GetScriptStruct()->GetName())
		{
			AddError(TEXT("The templates aren't sorted by type name."));
			break;
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemListenersTest, "System.Engine.Networking.ReplicationSubsystem.Listeners", TestFlags)
bool FNetworkReplicationSubsystemListenersTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds;
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}

	UWorld* World = Worlds.GetServerWorld();
	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();
	UNetworkMetricsDatabase* Database = Driver->GetMetrics();

	// Stands in for an ini listener: registered directly, so the database doesn't own it.
	TStrongObjectPtr<UNetworkMetricsLog> IniListener(NewObject<UNetworkMetricsLog>(Driver));
	Database->Register(Metric::InPacketsPerFrame, IniListener.Get());

	// AddMetricsListeners: one listener per class, registered, owned and with the requested interval.
	const TArray<FNetworkMetricConfig> Configs =
	{
		MakeRow(Metric::OutPacketsPerFrame, UNetworkMetricsLog::StaticClass()),
		MakeRow(NAME_None, UNetworkMetricsLog::StaticClass(), MakeSumMutator(Metric::InPacketsPerFrame)),
		MakeRow(Metric::OutPacketsPerFrame, UNetworkMetricsPerfCounters::StaticClass()),
	};

	TArray<UNetworkMetricsBaseListener*> Added;
	FString Error = CaptureScriptError([&Added, Subsystem, World, &Configs]() { Added = Subsystem->AddMetricsListeners(World, NAME_None, Configs, 5.0f); });
	TestTrue(FString::Printf(TEXT("AddMetricsListeners raises no error: %s"), *Error), Error.IsEmpty());
	if (!TestEqual(TEXT("AddMetricsListeners adds one listener per class"), Added.Num(), 2))
	{
		return false;
	}

	UNetworkMetricsBaseListener* LogListener = Added[0]->IsA<UNetworkMetricsLog>() ? Added[0] : Added[1];
	UNetworkMetricsBaseListener* PerfListener = Added[0]->IsA<UNetworkMetricsLog>() ? Added[1] : Added[0];
	TestTrue(TEXT("The Log listener is owned"), Database->IsListenerOwned(LogListener));
	TestTrue(TEXT("The PerfCounters listener is owned"), Database->IsListenerOwned(PerfListener));
	TestEqual(TEXT("The listener has the requested interval"), LogListener->GetInterval(), 5.0);
	TestEqual(TEXT("The Log listener has the mutator"), LogListener->GetMutators().Num(), 1);

	// ListMetricsListeners: ini, Stats and runtime listeners, with identity, interval and rows.
	TArray<FNetworkMetricsListenerInfo> Infos;
	Error = CaptureScriptError([&Infos, Subsystem, World]() { Infos = Subsystem->ListMetricsListeners(World, NAME_None); });
	TestTrue(TEXT("ListMetricsListeners raises no error"), Error.IsEmpty());

	auto FindInfo = [&Infos](const UNetworkMetricsBaseListener* Listener)
	{
		return Infos.FindByPredicate([Listener](const FNetworkMetricsListenerInfo& Info) { return Info.Listener == Listener; });
	};

	if (const FNetworkMetricsListenerInfo* Info = FindInfo(LogListener); TestNotNull(TEXT("ListMetricsListeners lists the runtime listener"), Info))
	{
		TestTrue(TEXT("The runtime listener is listed as runtime"), Info->bIsRuntime);
		TestTrue(TEXT("The runtime listener's class is listed"), Info->Class == UNetworkMetricsLog::StaticClass());
		TestEqual(TEXT("The runtime listener's interval is listed"), Info->IntervalSeconds, 5.0);
		if (TestEqual(TEXT("The runtime listener has a metric config and a mutator config"), Info->Configs.Num(), 2))
		{
			TestEqual(TEXT("The metric config comes first"), Info->Configs[0].MetricName, Metric::OutPacketsPerFrame);
			TestTrue(TEXT("The mutator config holds the mutator"), Info->Configs[1].Mutator.GetScriptStruct() == FNetworkMetricsSubsystemTestSumMutator::StaticStruct());
		}
	}

	if (const FNetworkMetricsListenerInfo* Info = FindInfo(IniListener.Get()); TestNotNull(TEXT("ListMetricsListeners lists the ini listener"), Info))
	{
		TestFalse(TEXT("The ini listener isn't listed as runtime"), Info->bIsRuntime);
	}

	const FNetworkMetricsListenerInfo* StatsInfo = Infos.FindByPredicate([](const FNetworkMetricsListenerInfo& Info) { return Info.Class && Info.Class->IsChildOf<UNetworkMetricsStats>(); });
#if STATS
	TestNotNull(TEXT("ListMetricsListeners lists Stats listeners"), StatsInfo);
#endif

	// RemoveMetricsListener refuses ini and Stats listeners, and removes runtime ones.
	{
		FNetTestEnsureScope EnsureScope;

		Error = CaptureScriptError([Subsystem, &IniListener]() { Subsystem->RemoveMetricsListener(IniListener.Get()); });
		TestTrue(TEXT("Removing an ini listener raises an error"), Error.Contains(TEXT("isn't a runtime listener")));

		if (StatsInfo)
		{
			UNetworkMetricsBaseListener* StatsListener = StatsInfo->Listener;
			Error = CaptureScriptError([Subsystem, StatsListener]() { Subsystem->RemoveMetricsListener(StatsListener); });
			TestTrue(TEXT("Removing a Stats listener raises an error"), Error.Contains(TEXT("isn't a runtime listener")));
		}

		Error = CaptureScriptError([Subsystem]() { Subsystem->RemoveMetricsListener(nullptr); });
		TestFalse(TEXT("Removing a null listener raises an error"), Error.IsEmpty());

		TestEqual(TEXT("Refused removals don't ensure"), EnsureScope.GetCount(), 0);
	}

	TArray<TPair<UNetworkMetricsBaseListener*, TArray<FName>>> Registered;
	Database->GetRegisteredListeners(Registered);
	TestTrue(TEXT("The ini listener is still registered"), Registered.ContainsByPredicate([&IniListener](const TPair<UNetworkMetricsBaseListener*, TArray<FName>>& Pair) { return Pair.Key == IniListener.Get(); }));

	Error = CaptureScriptError([Subsystem, LogListener]() { Subsystem->RemoveMetricsListener(LogListener); });
	TestTrue(TEXT("Removing a runtime listener raises no error"), Error.IsEmpty());
	TestFalse(TEXT("A removed runtime listener isn't owned"), Database->IsListenerOwned(LogListener));

	Error = CaptureScriptError([Subsystem, LogListener]() { Subsystem->RemoveMetricsListener(LogListener); });
	TestTrue(TEXT("Removing a runtime listener twice raises an error"), Error.Contains(TEXT("already removed")));

	Error = CaptureScriptError([Subsystem, PerfListener]() { Subsystem->RemoveMetricsListener(PerfListener); });
	TestTrue(TEXT("Removing the other runtime listener raises no error"), Error.IsEmpty());
	TestEqual(TEXT("No runtime listeners are left"), GetNumOwnedListeners(Driver), 0);

	Database->UnregisterListener(IniListener.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemListenerValidationTest, "System.Engine.Networking.ReplicationSubsystem.ListenerValidation", TestFlags)
bool FNetworkReplicationSubsystemListenerValidationTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds;
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}

	const FScopedNetStatsFromListenersOnly ListenersOnly(*this, Driver);
	UWorld* World = Worlds.GetServerWorld();
	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();
	const UClass* MetricsLogClass = UNetworkMetricsLog::StaticClass();

	auto ExpectRejected = [this, Subsystem, World, Driver, &ListenersOnly](const TCHAR* What, const TArray<FNetworkMetricConfig>& Configs, float Interval,
		FName DriverName = NAME_None, const TCHAR* ExpectedError = nullptr)
	{
		FNetTestEnsureScope EnsureScope;
		TArray<UNetworkMetricsBaseListener*> Added;
		const FString Error = CaptureScriptError([&Added, Subsystem, World, &Configs, Interval, DriverName]() { Added = Subsystem->AddMetricsListeners(World, DriverName, Configs, Interval); });
		TestFalse(FString::Printf(TEXT("%s raises an error"), What), Error.IsEmpty());
		if (ExpectedError)
		{
			TestTrue(FString::Printf(TEXT("%s raises the expected error: %s"), What, *Error), Error.Contains(ExpectedError));
		}
		TestTrue(FString::Printf(TEXT("%s adds nothing"), What), Added.IsEmpty());
		TestEqual(FString::Printf(TEXT("%s leaves no listener behind"), What), GetNumOwnedListeners(Driver), 0);
		if (ListenersOnly.CanObserveCollection())
		{
			TestFalse(FString::Printf(TEXT("%s leaves stats collection off"), What), Driver->IsCollectingNetStats());
		}
		TestEqual(FString::Printf(TEXT("%s doesn't ensure"), What), EnsureScope.GetCount(), 0);
	};

	const TArray<FNetworkMetricConfig> GoodRow = { MakeRow(Metric::OutPacketsPerFrame, MetricsLogClass) };
	ExpectRejected(TEXT("A negative interval"), GoodRow, -1.0f);
	ExpectRejected(TEXT("A NaN interval"), GoodRow, std::numeric_limits<float>::quiet_NaN());
	ExpectRejected(TEXT("An infinite interval"), GoodRow, std::numeric_limits<float>::infinity());
	ExpectRejected(TEXT("No rows"), {}, 1.0f);
	ExpectRejected(TEXT("An empty row"), { MakeRow(NAME_None, MetricsLogClass) }, 1.0f);

	{
		FNetworkMetricConfig Row = MakeRow(Metric::OutPacketsPerFrame, MetricsLogClass);
		Row.EnableMode = static_cast<ENetworkMetricEnableMode>(200);
		ExpectRejected(TEXT("An invalid EnableMode"), { Row }, 1.0f);

		Row.EnableMode = ENetworkMetricEnableMode::ClientOnly;
		ExpectRejected(TEXT("An EnableMode that excludes the driver"), { Row }, 1.0f);
	}

	ExpectRejected(TEXT("A null class"), { MakeRow(Metric::OutPacketsPerFrame, nullptr) }, 1.0f);
	ExpectRejected(TEXT("An abstract class"), { MakeRow(Metric::OutPacketsPerFrame, UNetworkMetricsBaseListener::StaticClass()) }, 1.0f);
	ExpectRejected(TEXT("A class that isn't a listener"), { MakeRow(Metric::OutPacketsPerFrame, UNetworkMetricsDatabase::StaticClass()) }, 1.0f);
	ExpectRejected(TEXT("The Stats class"), { MakeRow(Metric::OutPacketsPerFrame, UNetworkMetricsStats::StaticClass()) }, 1.0f);
	ExpectRejected(TEXT("The sampling class"), { MakeRow(Metric::OutPacketsPerFrame, UNetworkMetricsSamplingListener::StaticClass()) }, 1.0f);
	ExpectRejected(TEXT("An unknown metric"), { MakeRow(FName("NoSuchMetric"), MetricsLogClass) }, 1.0f);

	{
		FNetworkMetricConfig Row = MakeRow(NAME_None, MetricsLogClass);
		const_cast<FInstancedStruct&>(static_cast<const FInstancedStruct&>(Row.Mutator)).InitializeAs<FNetDriverInfo>();
		ExpectRejected(TEXT("A struct that isn't a mutator"), { Row }, 1.0f);

		Row.Mutator.InitializeAsScriptStruct(FNetworkMetricsMutator::StaticStruct());
		ExpectRejected(TEXT("The base mutator type"), { Row }, 1.0f);
	}

	{
		TInstancedStruct<FNetworkMetricsMutator> Avg = TInstancedStruct<FNetworkMetricsMutator>::Make<FNetworkMetricsMutatorAvg>();
		SetMutatorNameProperty(Avg, FName("MetricName"), FName("NoSuchMetric"));
		ExpectRejected(TEXT("A mutator reading an unknown metric"), { MakeRow(NAME_None, MetricsLogClass, Avg) }, 1.0f);
	}

	ExpectRejected(TEXT("Two mutators with the same name"),
		{ MakeRow(NAME_None, MetricsLogClass, MakeSumMutator(Metric::InPacketsPerFrame)), MakeRow(NAME_None, MetricsLogClass, MakeSumMutator(Metric::InPacketsPerFrame)) }, 1.0f);

	{
		TInstancedStruct<FNetworkMetricsMutator> Named = MakeSumMutator(Metric::InPacketsPerFrame);
		SetMutatorNameProperty(Named, FName("NameOverride"), Metric::OutPacketsPerFrame);
		ExpectRejected(TEXT("A mutator named like a metric before it"), { MakeRow(Metric::OutPacketsPerFrame, MetricsLogClass), MakeRow(NAME_None, MetricsLogClass, Named) }, 1.0f);
		ExpectRejected(TEXT("A metric named like a mutator before it"), { MakeRow(NAME_None, MetricsLogClass, Named), MakeRow(Metric::OutPacketsPerFrame, MetricsLogClass) }, 1.0f);
	}

	ExpectRejected(TEXT("A valid row with an invalid one"), { MakeRow(Metric::OutPacketsPerFrame, MetricsLogClass), MakeRow(FName("NoSuchMetric"), MetricsLogClass) }, 1.0f);

	// Same names for different listener classes don't collide.
	{
		TArray<UNetworkMetricsBaseListener*> Added;
		const TArray<FNetworkMetricConfig> Configs =
		{
			MakeRow(NAME_None, MetricsLogClass, MakeSumMutator(Metric::InPacketsPerFrame)),
			MakeRow(NAME_None, UNetworkMetricsPerfCounters::StaticClass(), MakeSumMutator(Metric::InPacketsPerFrame)),
		};
		const FString Error = CaptureScriptError([&Added, Subsystem, World, &Configs]() { Added = Subsystem->AddMetricsListeners(World, NAME_None, Configs, 1.0f); });
		TestTrue(TEXT("The same mutator name on two listener classes is accepted"), Error.IsEmpty() && Added.Num() == 2);
		for (UNetworkMetricsBaseListener* Listener : Added)
		{
			Driver->GetMetrics()->UnregisterListener(Listener);
		}
	}

	// A replay driver can be read, but refuses listeners.
	const FName DemoDriverName("ReplicationSubsystemTestDemoNetDriver");
	if (GEngine->CreateNamedNetDriver(World, DemoDriverName, NAME_DemoNetDriver))
	{
		// The replay check runs before the database check, so the uninitialized driver's missing database doesn't hide it.
		ExpectRejected(TEXT("A replay driver"), GoodRow, 1.0f, DemoDriverName, TEXT("is a replay driver"));

#if !UE_SUPPORT_PARALLEL_IRIS
		// Without parallel Iris the metrics database doesn't lock, and a replay driver can update it off the game thread.
		{
			FNetTestEnsureScope ReadEnsureScope;
			const FString ExpectedError = FString::Printf(TEXT("Net driver %s is a replay driver, which can update its metrics off the game thread"), *DemoDriverName.ToString());

			TArray<FNetworkMetricValue> Metrics;
			FString ReadError = CaptureScriptError([&Metrics, Subsystem, World, DemoDriverName]() { Metrics = Subsystem->ListMetrics(World, DemoDriverName); });
			TestTrue(FString::Printf(TEXT("ListMetrics refuses a replay driver: %s"), *ReadError), ReadError.Contains(ExpectedError) && Metrics.IsEmpty());

			ReadError = CaptureScriptError([&Metrics, Subsystem, World, DemoDriverName]() { Metrics = Subsystem->GetMetrics(World, DemoDriverName, { Metric::OutPacketsPerFrame }); });
			TestTrue(FString::Printf(TEXT("GetMetrics refuses a replay driver: %s"), *ReadError), ReadError.Contains(ExpectedError) && Metrics.IsEmpty());

			TArray<FNetworkMetricsListenerInfo> Infos;
			ReadError = CaptureScriptError([&Infos, Subsystem, World, DemoDriverName]() { Infos = Subsystem->ListMetricsListeners(World, DemoDriverName); });
			TestTrue(FString::Printf(TEXT("ListMetricsListeners refuses a replay driver: %s"), *ReadError), ReadError.Contains(ExpectedError) && Infos.IsEmpty());

			TestEqual(TEXT("Refused replay driver reads don't ensure"), ReadEnsureScope.GetCount(), 0);
		}
#else
		// With parallel Iris the database locks, so reads aren't refused for being on a replay driver. This one was never initialized,
		// so it has no database to read.
		{
			TArray<FNetworkMetricValue> Metrics;
			const FString ReadError = CaptureScriptError([&Metrics, Subsystem, World, DemoDriverName]() { Metrics = Subsystem->ListMetrics(World, DemoDriverName); });
			TestTrue(FString::Printf(TEXT("ListMetrics doesn't refuse a replay driver when the database locks: %s"), *ReadError), ReadError.Contains(TEXT("has no metrics database")));
		}
#endif
		RemoveUninitializedNetDriver(World, DemoDriverName);
	}
	else
	{
		AddWarning(TEXT("Couldn't create a replay driver, so its refusal isn't covered by this run."));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemLogListenerTest, "System.Engine.Networking.ReplicationSubsystem.LogListenerOutput", TestFlags)
bool FNetworkReplicationSubsystemLogListenerTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds;
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}

	UWorld* World = Worlds.GetServerWorld();
	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();

	const FScopedNetworkMetricsLogVerbosity LogVerbosity;
	FNetworkMetricsLogCapture LogCapture(TEXT("InPacketsPerFrameSum="));

	const TArray<FNetworkMetricConfig> Configs = { MakeRow(NAME_None, UNetworkMetricsLog::StaticClass(), MakeSumMutator(Metric::InPacketsPerFrame)) };
	TArray<UNetworkMetricsBaseListener*> Added;
	FString Error = CaptureScriptError([&Added, Subsystem, World, &Configs]() { Added = Subsystem->AddMetricsListeners(World, NAME_None, Configs, 0.1f); });
	if (!TestTrue(TEXT("AddMetricsListeners adds a Log listener"), Error.IsEmpty() && Added.Num() == 1))
	{
		return false;
	}

	// The listener interval runs on platform time, so this waits on the wall clock. It waits for the lines rather than a fixed time, and
	// keeps ticking for a while after the timeout, so a stalled process can't end the wait before the worlds tick enough for them.
	const double TimeoutTime = FPlatformTime::Seconds() + 10.0;
	double GraceEndTime = 0.0;
	Worlds.TestWorlds.TickAllUntil([&LogCapture, &GraceEndTime, TimeoutTime]()
	{
		if (LogCapture.GetNumLines() >= 2)
		{
			return true;
		}

		const double Now = FPlatformTime::Seconds();
		if (Now < TimeoutTime)
		{
			return false;
		}

		if (GraceEndTime == 0.0)
		{
			GraceEndTime = Now + 1.0;
		}
		return Now >= GraceEndTime;
	}, 0.0166f, 1000000);
	const int32 NumLinesWhileAdded = LogCapture.GetNumLines();
	TestTrue(FString::Printf(TEXT("A runtime Log listener prints at its 0.1 s interval (%d lines)"), NumLinesWhileAdded), NumLinesWhileAdded >= 2);

	UNetworkMetricsBaseListener* Listener = Added[0];
	Error = CaptureScriptError([Subsystem, Listener]() { Subsystem->RemoveMetricsListener(Listener); });
	TestTrue(TEXT("RemoveMetricsListener raises no error"), Error.IsEmpty());

	const int32 NumLinesAtRemoval = LogCapture.GetNumLines();
	TickForWallClockSeconds(Worlds, 0.3);
	TestEqual(TEXT("A removed Log listener stops printing"), LogCapture.GetNumLines(), NumLinesAtRemoval);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemSampleValidationTest, "System.Engine.Networking.ReplicationSubsystem.SampleValidation", TestFlags)
bool FNetworkReplicationSubsystemSampleValidationTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds;
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}

	UWorld* World = Worlds.GetServerWorld();
	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();

	auto ExpectRejected = [this, Subsystem, World, Driver](const TCHAR* What, const TArray<FName>& MetricNames, const TArray<TInstancedStruct<FNetworkMetricsMutator>>& Mutators, float Duration)
	{
		FNetTestEnsureScope EnsureScope;
		UNetworkMetricsSampleAsyncResult* Result = nullptr;
		const FString Error = CaptureScriptError([&Result, Subsystem, World, &MetricNames, &Mutators, Duration]() { Result = Subsystem->SampleMetrics(World, NAME_None, MetricNames, Mutators, Duration); });
		TestRefusedSample(*this, What, Error, Result);
		TestEqual(FString::Printf(TEXT("%s leaves no listener behind"), What), GetNumOwnedListeners(Driver), 0);
		TestEqual(FString::Printf(TEXT("%s leaves no sample pending"), What), FSubsystemTestAccessor::GetNumPendingSamples(*Subsystem), 0);
		TestEqual(FString::Printf(TEXT("%s doesn't ensure"), What), EnsureScope.GetCount(), 0);
	};

	const TArray<FName> Metrics = { Metric::OutPacketsPerFrame };
	ExpectRejected(TEXT("A zero duration"), Metrics, {}, 0.0f);
	ExpectRejected(TEXT("A negative duration"), Metrics, {}, -1.0f);
	ExpectRejected(TEXT("A NaN duration"), Metrics, {}, std::numeric_limits<float>::quiet_NaN());
	ExpectRejected(TEXT("An infinite duration"), Metrics, {}, std::numeric_limits<float>::infinity());
	ExpectRejected(TEXT("An empty request"), {}, {}, 1.0f);
	ExpectRejected(TEXT("An unknown metric"), { FName("NoSuchMetric") }, {}, 1.0f);
	ExpectRejected(TEXT("Two mutators with the same name"), {}, { MakeSumMutator(Metric::InPacketsPerFrame), MakeSumMutator(Metric::InPacketsPerFrame) }, 1.0f);

	{
		TInstancedStruct<FNetworkMetricsMutator> Named = MakeSumMutator(Metric::InPacketsPerFrame);
		SetMutatorNameProperty(Named, FName("NameOverride"), Metric::OutPacketsPerFrame);
		ExpectRejected(TEXT("A mutator named like a requested metric"), Metrics, { Named }, 1.0f);
	}

	{
		TInstancedStruct<FNetworkMetricsMutator> Base;
		Base.InitializeAsScriptStruct(FNetworkMetricsMutator::StaticStruct());
		ExpectRejected(TEXT("The base mutator type"), {}, { Base }, 1.0f);

		// Script can put any struct in an instanced struct parameter.
		TInstancedStruct<FNetworkMetricsMutator> NotAMutator;
		const_cast<FInstancedStruct&>(static_cast<const FInstancedStruct&>(NotAMutator)).InitializeAs<FNetDriverInfo>();
		ExpectRejected(TEXT("A struct that isn't a mutator"), {}, { NotAMutator }, 1.0f);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemSampleResultsTest, "System.Engine.Networking.ReplicationSubsystem.SampleResults", TestFlags)
bool FNetworkReplicationSubsystemSampleResultsTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds;
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}

	UWorld* World = Worlds.GetServerWorld();
	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();
	Worlds.TestWorlds.TickAll(10);

	// A used mutator whose config is edited afterwards samples with the new config.
	TInstancedStruct<FNetworkMetricsMutator> Avg = TInstancedStruct<FNetworkMetricsMutator>::Make<FNetworkMetricsMutatorAvg>();
	SetMutatorNameProperty(Avg, FName("MetricName"), Metric::InPacketsPerFrame);
	TestEqual(TEXT("The Avg mutator caches its name"), Avg.Get().GetName(), FName("InPacketsPerFrameAvg"));
	SetMutatorNameProperty(Avg, FName("MetricName"), Metric::OutPacketsPerFrame);

	// Two concurrent samples on one driver.
	const TArray<TInstancedStruct<FNetworkMetricsMutator>> Mutators = { MakeSumMutator(Metric::OutPacketsPerFrame), Avg, MakeLastMutator(Metric::OutPacketsPerFrame) };
	TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Short = StartSample(*this, Subsystem, World, { Metric::OutPacketsPerFrame }, Mutators, 0.5f);
	TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Long = StartSample(*this, Subsystem, World, { Metric::OutPacketsPerFrame }, Mutators, 1.0f);
	if (!Short || !Long)
	{
		return false;
	}

	TestEqual(TEXT("Each sample has its own listener"), GetNumOwnedListeners(Driver), 2);
	TestTrue(TEXT("The subsystem waits for tick ends while samples are pending"), FSubsystemTestAccessor::IsBoundToWorldTickEnd(*Subsystem));

	// The windows start at the next tick end. Then the StatPeriod metrics are made to update on the tick after, inside the windows.
	Worlds.TestWorlds.TickAll(1);
	TestFalse(TEXT("A window starts at the first tick end, rather than finishing"), Short->bIsComplete || Long->bIsComplete);
	Driver->StatUpdateTime = 0.0;

	Worlds.TestWorlds.TickAllUntil([&Short, &Long]() { return Short->bIsComplete && Long->bIsComplete; }, 0.0166f, 200);
	if (!TestTrue(TEXT("Both samples complete"), Short->bIsComplete && Long->bIsComplete))
	{
		return false;
	}

	TestTrue(FString::Printf(TEXT("The short sample succeeds: %s"), *Short->Error), Short->Error.IsEmpty());
	TestTrue(FString::Printf(TEXT("The long sample succeeds: %s"), *Long->Error), Long->Error.IsEmpty());
	TestEqual(TEXT("Finished samples release their listeners"), GetNumOwnedListeners(Driver), 0);
	TestFalse(TEXT("The subsystem stops waiting for tick ends with the last sample"), FSubsystemTestAccessor::IsBoundToWorldTickEnd(*Subsystem));

	auto CheckResult = [this](const TCHAR* Label, const FNetworkMetricsSampleResult& Value, double Duration)
	{
		TestTrue(FString::Printf(TEXT("%s: ElapsedSeconds covers the window (%f)"), Label, Value.ElapsedSeconds), Value.ElapsedSeconds >= Duration);
		TestTrue(FString::Printf(TEXT("%s: NumFrames is set (%d)"), Label, Value.NumFrames), Value.NumFrames > 0);
		TestTrue(FString::Printf(TEXT("%s: the StatPeriod update in the window is counted (%d)"), Label, Value.NumStatPeriodUpdatesInWindow), Value.NumStatPeriodUpdatesInWindow >= 1);
		TestTrue(FString::Printf(TEXT("%s: the metric is read"), Label), Value.Metrics.Num() == 1 && Value.Metrics[0].Name == Metric::OutPacketsPerFrame);

		const FNetworkMetricValue* Sum = FindValue(Value.Mutators, FName("OutPacketsPerFrameSum"));
		const FNetworkMetricValue* EditedAvg = FindValue(Value.Mutators, FName("OutPacketsPerFrameAvg"));
		TestNotNull(FString::Printf(TEXT("%s: the test mutator is sampled"), Label), Sum);
		TestNotNull(FString::Printf(TEXT("%s: the edited mutator samples with its new config"), Label), EditedAvg);
		TestNull(FString::Printf(TEXT("%s: the edited mutator's old name is gone"), Label), FindValue(Value.Mutators, FName("InPacketsPerFrameAvg")));
		if (Sum && EditedAvg)
		{
			TestTrue(FString::Printf(TEXT("%s: the test mutator sums a value"), Label), Sum->Value.GetType() == EVariantTypes::Int64 && GetNumber(Sum->Value) > 0.0);
			// The metric is read from the window's last frame, which the mutators process too.
			const FNetworkMetricValue* Last = FindValue(Value.Mutators, FName("OutPacketsPerFrameLast"));
			if (TestNotNull(FString::Printf(TEXT("%s: the last-frame mutator is sampled"), Label), Last) && Value.Metrics.Num() == 1)
			{
				const FVariant& MetricValue = Value.Metrics[0].Value;
				TestEqual(FString::Printf(TEXT("%s: the metric is an Int64"), Label), MetricValue.GetType(), EVariantTypes::Int64);
				TestEqual(FString::Printf(TEXT("%s: the metric is the last frame's value"), Label), GetNumber(MetricValue), GetNumber(Last->Value));
			}
			// Both mutators see the same frames, so the average over NumFrames gives back the sum.
			TestTrue(FString::Printf(TEXT("%s: the sum matches the average over the window"), Label),
				FMath::Abs(GetNumber(EditedAvg->Value) * Value.NumFrames - GetNumber(Sum->Value)) < 0.5);
		}
	};

	CheckResult(TEXT("Short"), Short->Value, 0.5);
	CheckResult(TEXT("Long"), Long->Value, 1.0);
	TestTrue(TEXT("Concurrent samples are independent: the longer window sees more frames"), Long->Value.NumFrames > Short->Value.NumFrames);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemSampleStatPeriodWaitTest, "System.Engine.Networking.ReplicationSubsystem.SampleStatPeriodWait", TestFlags)
bool FNetworkReplicationSubsystemSampleStatPeriodWaitTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds;
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}

	const FScopedNetStatsFromListenersOnly ListenersOnly(*this, Driver);
	if (!ListenersOnly.CanObserveCollection())
	{
		// Collection can't be turned off, so samples never wait.
		return true;
	}

	UWorld* World = Worlds.GetServerWorld();
	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();
	UNetworkMetricsDatabase* Database = Driver->GetMetrics();

	// The driver only updates its StatPeriod metrics once StatPeriod has passed since StatUpdateTime, on the platform clock.
	auto BlockStatPeriodUpdates = [Driver]() { Driver->StatUpdateTime = FPlatformTime::Seconds() + 1000.0; };
	auto AllowStatPeriodUpdate = [Driver]() { Driver->StatUpdateTime = FPlatformTime::Seconds() - Driver->StatPeriod - 0.1; };

	auto MakeNamedMutator = [](const UScriptStruct* Type, FName MetricName, FName Name)
	{
		TInstancedStruct<FNetworkMetricsMutator> Mutator;
		Mutator.InitializeAsScriptStruct(Type);
		SetMutatorNameProperty(Mutator, FName("MetricName"), MetricName);
		SetMutatorNameProperty(Mutator, FName("NameOverride"), Name);
		return Mutator;
	};
	const TArray<TInstancedStruct<FNetworkMetricsMutator>> Mutators =
	{
		MakeNamedMutator(FNetworkMetricsMutatorMin::StaticStruct(), Metric::OutRate, FName("OutRateMin")),
		MakeNamedMutator(FNetworkMetricsMutatorMax::StaticStruct(), Metric::OutRate, FName("OutRateMax")),
		MakeNamedMutator(FNetworkMetricsMutatorAvg::StaticStruct(), Metric::OutRate, FName("OutRateAvg")),
	};

	// The value a stale OutRate would have. The driver never stores a negative rate, and this one is large enough that even one
	// stale frame among a window's few moves Avg far past its tolerance. Max can't see it, but the window restarts every mutator alike.
	constexpr int64 StaleOutRate = -1000000;

	// While stats are off, a sample's window waits for the next StatPeriod update, and so does a sample started while it waits,
	// although its request finds the driver collecting.
	{
		// The driver notices that collection stopped at its next flush.
		Worlds.TestWorlds.TickAll(1);
		// Blocked after that flush: without STATS or server perf counters, a flush with stats off resets StatUpdateTime.
		BlockStatPeriodUpdates();
		TestFalse(TEXT("With stats off, the driver's stats aren't current"), Driver->HasNetStatsUpdatedSinceCollectionStarted());
		Database->SetInt(Metric::OutRate, StaleOutRate);

		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> First = StartSample(*this, Subsystem, World, { Metric::OutRate }, Mutators, 0.05f);
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Second = StartSample(*this, Subsystem, World, { Metric::OutRate }, Mutators, 0.05f);
		if (!First || !Second)
		{
			return false;
		}

		TestEqual(TEXT("Both samples wait for a StatPeriod update"), FSubsystemTestAccessor::GetNumSamplesAwaitingStatPeriodUpdate(*Subsystem), 2);
		Worlds.TestWorlds.TickAll(10);
		TestFalse(TEXT("The samples don't finish without a StatPeriod update, though their windows have passed"), First->bIsComplete || Second->bIsComplete);
		TestEqual(TEXT("Both samples still wait"), FSubsystemTestAccessor::GetNumSamplesAwaitingStatPeriodUpdate(*Subsystem), 2);

		AllowStatPeriodUpdate();
		Worlds.TestWorlds.TickAll(1);
		BlockStatPeriodUpdates();
		TestEqual(TEXT("The update ends the wait"), FSubsystemTestAccessor::GetNumSamplesAwaitingStatPeriodUpdate(*Subsystem), 0);
		TestTrue(TEXT("The update makes the driver's stats current"), Driver->HasNetStatsUpdatedSinceCollectionStarted());
		TestNotEqual(TEXT("The update replaces the stale OutRate"), Database->GetInt(Metric::OutRate), StaleOutRate);

		Worlds.TestWorlds.TickAllUntil([&First, &Second]() { return First->bIsComplete && Second->bIsComplete; }, 0.0166f, 20);
		auto CheckResult = [this](const TCHAR* Label, const UNetworkMetricsSampleAsyncResult* Result)
		{
			if (!TestTrue(FString::Printf(TEXT("%s sample succeeds: %s"), Label, *Result->Error), Result->bIsComplete && Result->Error.IsEmpty()))
			{
				return;
			}

			const FNetworkMetricsSampleResult& Value = Result->Value;
			TestEqual(FString::Printf(TEXT("%s: the update the window waited for isn't counted in it"), Label), Value.NumStatPeriodUpdatesInWindow, 0);
			const FNetworkMetricValue* Min = FindValue(Value.Mutators, FName("OutRateMin"));
			const FNetworkMetricValue* Max = FindValue(Value.Mutators, FName("OutRateMax"));
			const FNetworkMetricValue* Avg = FindValue(Value.Mutators, FName("OutRateAvg"));
			const bool bMinSampled = TestNotNull(FString::Printf(TEXT("%s: Min is sampled"), Label), Min);
			const bool bMaxSampled = TestNotNull(FString::Printf(TEXT("%s: Max is sampled"), Label), Max);
			const bool bAvgSampled = TestNotNull(FString::Printf(TEXT("%s: Avg is sampled"), Label), Avg);
			const bool bMutatorsSampled = bMinSampled && bMaxSampled && bAvgSampled;
			if (bMutatorsSampled && TestEqual(FString::Printf(TEXT("%s: the final OutRate is read"), Label), Value.Metrics.Num(), 1))
			{
				// The driver updated once before the window and not during it, so every frame in the window has the final value.
				const double FinalOutRate = GetNumber(Value.Metrics[0].Value);
				TestNotEqual(FString::Printf(TEXT("%s: the window doesn't see the stale value"), Label), GetNumber(Min->Value), static_cast<double>(StaleOutRate));
				TestEqual(FString::Printf(TEXT("%s: Min is the updated value"), Label), GetNumber(Min->Value), FinalOutRate);
				TestEqual(FString::Printf(TEXT("%s: Max is the updated value"), Label), GetNumber(Max->Value), FinalOutRate);
				TestEqual(FString::Printf(TEXT("%s: Avg is the updated value"), Label), GetNumber(Avg->Value), FinalOutRate, 0.5);
			}
		};
		CheckResult(TEXT("The first"), First.Get());
		CheckResult(TEXT("The second"), Second.Get());
	}

	// Collection turned on by something other than a sample, with no update since, still makes the window wait.
	{
		Worlds.TestWorlds.TickAll(1);
		BlockStatPeriodUpdates();
		Driver->bCollectNetStats = true;
		TestFalse(TEXT("Stats aren't current right after collection starts"), Driver->HasNetStatsUpdatedSinceCollectionStarted());

		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartSample(*this, Subsystem, World, { Metric::OutRate }, {}, 0.05f);
		if (!Result)
		{
			return false;
		}

		TestEqual(TEXT("A sample right after collection starts waits"), FSubsystemTestAccessor::GetNumSamplesAwaitingStatPeriodUpdate(*Subsystem), 1);
		Worlds.TestWorlds.TickAll(5);
		TestFalse(TEXT("It doesn't finish without a StatPeriod update"), Result->bIsComplete);

		AllowStatPeriodUpdate();
		Worlds.TestWorlds.TickAll(1);
		BlockStatPeriodUpdates();
		Worlds.TestWorlds.TickAllUntil([&Result]() { return Result->bIsComplete; }, 0.0166f, 20);
		TestTrue(FString::Printf(TEXT("It finishes after the update: %s"), *Result->Error), Result->bIsComplete && Result->Error.IsEmpty());
	}

	// A driver that's collecting and has updated since doesn't make the window wait. bCollectNetStats is still on from above.
	{
		TestTrue(TEXT("The driver's stats are current"), Driver->HasNetStatsUpdatedSinceCollectionStarted());
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartSample(*this, Subsystem, World, { Metric::OutRate }, Mutators, 0.05f);
		if (!Result)
		{
			return false;
		}

		TestEqual(TEXT("A sample on a driver with current stats doesn't wait"), FSubsystemTestAccessor::GetNumSamplesAwaitingStatPeriodUpdate(*Subsystem), 0);
		Worlds.TestWorlds.TickAllUntil([&Result]() { return Result->bIsComplete; }, 0.0166f, 20);
		TestTrue(FString::Printf(TEXT("It finishes without a StatPeriod update: %s"), *Result->Error), Result->bIsComplete && Result->Error.IsEmpty());
		Driver->bCollectNetStats = false;
		Worlds.TestWorlds.TickAll(1);
		BlockStatPeriodUpdates();
	}

	// A driver that doesn't update in time fails the sample.
	{
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartSample(*this, Subsystem, World, { Metric::OutRate }, {}, 0.05f);
		if (!Result)
		{
			return false;
		}

		Worlds.TestWorlds.TickAll(1);
		TestFalse(TEXT("The sample waits"), Result->bIsComplete);
		FSubsystemTestAccessor::AgeSampleRequests(*Subsystem, 1000.0);
		Worlds.TestWorlds.TickAll(1);
		TestTrue(FString::Printf(TEXT("The wait times out with an error: %s"), *Result->Error), Result->bIsComplete && Result->Error.Contains(TEXT("didn't update")));
		TestEqual(TEXT("The timed out sample releases its listener"), GetNumOwnedListeners(Driver), 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemSampleReentrancyTest, "System.Engine.Networking.ReplicationSubsystem.SampleReentrancy", TestFlags)
bool FNetworkReplicationSubsystemSampleReentrancyTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds;
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}

	UWorld* World = Worlds.GetServerWorld();
	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();

	TArray<UNetworkMetricsBaseListener*> Added;
	const TArray<FNetworkMetricConfig> Configs = { MakeRow(Metric::OutPacketsPerFrame, UNetworkMetricsLog::StaticClass()) };
	CaptureScriptError([&Added, Subsystem, World, &Configs]() { Added = Subsystem->AddMetricsListeners(World, NAME_None, Configs, 60.0f); });
	if (!TestEqual(TEXT("A runtime listener is added"), Added.Num(), 1))
	{
		return false;
	}
	UNetworkMetricsBaseListener* RuntimeListener = Added[0];

	FNetTestEnsureScope EnsureScope;

	TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> First = StartSample(*this, Subsystem, World, { Metric::OutPacketsPerFrame }, {}, 0.2f);
	if (!First)
	{
		return false;
	}

	// The completion callback starts a new sample and removes a runtime listener.
	TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Second;
	TStrongObjectPtr<UNetworkReplicationSubsystemTestCompletionHandler> Handler(NewObject<UNetworkReplicationSubsystemTestCompletionHandler>());
	Handler->OnCompleted = [&Second, Subsystem, World, RuntimeListener](UAsyncFunctionResult*)
	{
		Second.Reset(Subsystem->SampleMetrics(World, NAME_None, { Metric::OutPacketsPerFrame }, {}, 0.2f));
		Subsystem->RemoveMetricsListener(RuntimeListener);
	};
	// The callback refers to locals, so it mustn't outlive them if the test ends early and teardown completes the sample.
	ON_SCOPE_EXIT
	{
		Handler->OnCompleted = nullptr;
	};
	Handler->Listen(First.Get());

	Worlds.TestWorlds.TickAllUntil([&First]() { return First->bIsComplete; }, 0.0166f, 100);
	if (!TestTrue(TEXT("The first sample completes"), First->bIsComplete && First->Error.IsEmpty()) || !TestTrue(TEXT("The callback started a sample"), Second.IsValid()))
	{
		return false;
	}

	TestEqual(TEXT("The completion callback ran once"), Handler->NumCompletions, 1);
	TestFalse(TEXT("The callback removed the runtime listener"), Driver->GetMetrics()->IsListenerOwned(RuntimeListener));
	TestFalse(TEXT("A sample started by a completion callback isn't finished in the same batch"), Second->bIsComplete);
	TestEqual(TEXT("Only the new sample is pending"), FSubsystemTestAccessor::GetNumPendingSamples(*Subsystem), 1);
	TestTrue(TEXT("The tick end binding is kept for the new sample"), FSubsystemTestAccessor::IsBoundToWorldTickEnd(*Subsystem));

	Worlds.TestWorlds.TickAllUntil([&Second]() { return Second->bIsComplete; }, 0.0166f, 100);
	TestTrue(TEXT("The new sample completes"), Second->bIsComplete && Second->Error.IsEmpty());
	TestFalse(TEXT("The tick end binding is removed with the last sample"), FSubsystemTestAccessor::IsBoundToWorldTickEnd(*Subsystem));

	// A sample started from OnWorldTickStart, before the world's clock advances, isn't finished at that tick's end even when the
	// tick is longer than its window.
	{
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> TickStartSample;
		const FDelegateHandle TickStartHandle = FWorldDelegates::OnWorldTickStart.AddLambda([&TickStartSample, Subsystem, World](UWorld* TickingWorld, ELevelTick, float)
		{
			if (TickingWorld == World && !TickStartSample)
			{
				TickStartSample.Reset(Subsystem->SampleMetrics(World, NAME_None, { Metric::OutPacketsPerFrame }, {}, 0.001f));
			}
		});
		Worlds.TestWorlds.TickAll(1);
		FWorldDelegates::OnWorldTickStart.Remove(TickStartHandle);

		if (TestTrue(TEXT("A sample was started from OnWorldTickStart"), TickStartSample.IsValid()))
		{
			TestFalse(TEXT("A sample started from OnWorldTickStart isn't finished at the same tick's end"), TickStartSample->bIsComplete);
			Worlds.TestWorlds.TickAllUntil([&TickStartSample]() { return TickStartSample->bIsComplete; }, 0.0166f, 5);
			TestTrue(TEXT("It finishes on a later tick"), TickStartSample->bIsComplete && TickStartSample->Error.IsEmpty());
			TestTrue(FString::Printf(TEXT("Its window leaves out the delta of the tick it started in (%f s)"), TickStartSample->Value.ElapsedSeconds),
				TickStartSample->Value.ElapsedSeconds < 0.03);
		}
	}
	TestEqual(TEXT("Reentrant changes don't ensure"), EnsureScope.GetCount(), 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemSampleDriverEndingTest, "System.Engine.Networking.ReplicationSubsystem.SampleDriverEnding", TestFlags)
bool FNetworkReplicationSubsystemSampleDriverEndingTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds(EReplicationSystem::Iris, 3);
	if (!TestTrue(TEXT("The clients connected"), Worlds.bClientsConnected))
	{
		return false;
	}

	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();
	const TArray<FName> Metrics = { Metric::OutPacketsPerFrame };
	FNetTestEnsureScope EnsureScope;

	// Driver shutdown, requested from a completion callback: each pending result finishes once, at the tick-end check.
	{
		UWorld* ClientWorld = Worlds.TestWorlds.Clients[0].GetWorld();
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Short = StartSample(*this, Subsystem, ClientWorld, Metrics, {}, 0.1f);
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Long = StartSample(*this, Subsystem, ClientWorld, Metrics, {}, 10.0f);
		if (!Short || !Long)
		{
			return false;
		}

		TStrongObjectPtr<UNetworkReplicationSubsystemTestCompletionHandler> ShortHandler(NewObject<UNetworkReplicationSubsystemTestCompletionHandler>());
		TStrongObjectPtr<UNetworkReplicationSubsystemTestCompletionHandler> LongHandler(NewObject<UNetworkReplicationSubsystemTestCompletionHandler>());
		ShortHandler->OnCompleted = [ClientWorld](UAsyncFunctionResult*) { GEngine->DestroyNamedNetDriver(ClientWorld, NAME_GameNetDriver); };
		ShortHandler->Listen(Short.Get());
		LongHandler->Listen(Long.Get());

		Worlds.TestWorlds.TickAllUntil([&Short]() { return Short->bIsComplete; }, 0.0166f, 100);
		TestTrue(TEXT("The short sample succeeds"), Short->bIsComplete && Short->Error.IsEmpty());
		TestTrue(FString::Printf(TEXT("Shutting down the driver ends the other sample with an error in the same check: %s"), *Long->Error),
			Long->bIsComplete && Long->Error.Contains(TEXT("shut down")));

		Worlds.TestWorlds.TickAll(3);
		TestEqual(TEXT("The short result completes once"), ShortHandler->NumCompletions, 1);
		TestEqual(TEXT("The long result completes once"), LongHandler->NumCompletions, 1);
	}

	// A replacement driver with the same name doesn't keep the sample going.
	{
		UWorld* ClientWorld = Worlds.TestWorlds.Clients[1].GetWorld();
		UNetDriver* OldDriver = Worlds.TestWorlds.Clients[1].GetNetDriver();
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartSample(*this, Subsystem, ClientWorld, Metrics, {}, 10.0f);
		if (!Result)
		{
			return false;
		}

		const TStrongObjectPtr<UNetworkMetricsDatabase> OldDatabase(OldDriver->GetMetrics());
		GEngine->DestroyNamedNetDriver(ClientWorld, NAME_GameNetDriver);
		const bool bReplaced = GEngine->CreateNamedNetDriver(ClientWorld, NAME_GameNetDriver, NAME_GameNetDriver);
		Worlds.TestWorlds.TickAll(1);
		TestTrue(FString::Printf(TEXT("Replacing the driver ends the sample with an error: %s"), *Result->Error), Result->bIsComplete && !Result->Error.IsEmpty());
		TestFalse(TEXT("The old driver's sampling listener is released"), OldDatabase->HasOwnedListeners());

		if (bReplaced)
		{
			RemoveUninitializedNetDriver(ClientWorld, NAME_GameNetDriver);
		}
		else
		{
			AddWarning(TEXT("Couldn't create a replacement driver, so this case only covered shutdown."));
		}
	}

	// World cleanup.
	{
		UWorld* ClientWorld = Worlds.TestWorlds.Clients[2].GetWorld();
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartSample(*this, Subsystem, ClientWorld, Metrics, {}, 10.0f);
		if (!Result)
		{
			return false;
		}

		Worlds.TestWorlds.Clients.RemoveAt(2);
		TestTrue(FString::Printf(TEXT("Cleaning up the world ends the sample with an error: %s"), *Result->Error), Result->bIsComplete && !Result->Error.IsEmpty());
	}

	TestEqual(TEXT("No samples are left pending"), FSubsystemTestAccessor::GetNumPendingSamples(*Subsystem), 0);
	TestEqual(TEXT("Ending samples doesn't ensure"), EnsureScope.GetCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemSampleRequestEndingTest, "System.Engine.Networking.ReplicationSubsystem.SampleRequestEnding", TestFlags)
bool FNetworkReplicationSubsystemSampleRequestEndingTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds;
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}

	const FScopedNetStatsFromListenersOnly ListenersOnly(*this, Driver);
	UWorld* World = Worlds.GetServerWorld();
	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();
	UNetworkMetricsDatabase* Database = Driver->GetMetrics();
	const TArray<FName> Metrics = { Metric::OutPacketsPerFrame };
	FNetTestEnsureScope EnsureScope;

	auto ExpectEndedWith = [this, Driver, &ListenersOnly](const TCHAR* What, const UNetworkMetricsSampleAsyncResult* Result, const FString& ExpectedError)
	{
		TestTrue(FString::Printf(TEXT("%s ends the sample with an error: %s"), What, *Result->Error), Result->bIsComplete && Result->Error.Contains(ExpectedError));
		TestEqual(FString::Printf(TEXT("%s releases the listener"), What), GetNumOwnedListeners(Driver), 0);
		if (ListenersOnly.CanObserveCollection())
		{
			TestFalse(FString::Printf(TEXT("%s stops stats collection"), What), Driver->IsCollectingNetStats());
		}
	};

	auto StartCancellableSample = [this, Subsystem, World, &Metrics](UE::AsyncFunctionResult::FCancellationSource& Source)
	{
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartSample(*this, Subsystem, World, Metrics, {}, 10.0f);
		if (Result)
		{
			UE::AsyncFunctionResult::FAsyncFunctionResultContext Context;
			Context.CancellationToken = Source;
			Result->SetToolCallContext(MoveTemp(Context));
		}
		return Result;
	};

	// Cancelling.
	{
		UE::AsyncFunctionResult::FCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartCancellableSample(Source);
		if (!Result)
		{
			return false;
		}

		if (ListenersOnly.CanObserveCollection())
		{
			TestTrue(TEXT("Stats are collected while a sample is pending"), Driver->IsCollectingNetStats());
		}

		Worlds.TestWorlds.TickAll(2);
		TestFalse(TEXT("A sample that isn't cancelled keeps going"), Result->bIsComplete);
		Source->Cancel();
		Worlds.TestWorlds.TickAll(1);
		ExpectEndedWith(TEXT("Cancelling"), Result.Get(), UE::AsyncFunctionResult::CancelError);
	}

	// Cancelling in a paused world.
	{
		UE::AsyncFunctionResult::FCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartCancellableSample(Source);
		if (!Result)
		{
			return false;
		}

		World->bDebugPauseExecution = true;
		TestTrue(TEXT("The world is paused"), World->IsPaused());
		Source->Cancel();
		Worlds.TestWorlds.TickAll(1);
		World->bDebugPauseExecution = false;
		ExpectEndedWith(TEXT("Cancelling in a paused world"), Result.Get(), UE::AsyncFunctionResult::CancelError);
	}

	// Cancelling while the world doesn't tick: the core ticker notices.
	{
		UE::AsyncFunctionResult::FCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartCancellableSample(Source);
		if (!Result)
		{
			return false;
		}

		Source->Cancel();
		FTSTicker::GetCoreTicker().Tick(0.0f);
		ExpectEndedWith(TEXT("Cancelling while the world doesn't tick"), Result.Get(), UE::AsyncFunctionResult::CancelError);
	}

	// A window in which the driver processed no frames.
	{
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartSample(*this, Subsystem, World, Metrics, {}, 1.0f);
		if (!Result)
		{
			return false;
		}

		// Stats were off at the request, so the sample waits for a StatPeriod update. This stands in for one.
		Database->SetInt(Metric::NumStatPeriodUpdates, Database->GetInt(Metric::NumStatPeriodUpdates) + 1);

		// Starts the window, then ends it, without the driver ticking.
		FWorldDelegates::OnWorldTickEnd.Broadcast(World, LEVELTICK_All, 0.0f);
		TestFalse(TEXT("The first tick end only starts the window"), Result->bIsComplete);
		World->RealTimeSeconds += 2.0;
		FWorldDelegates::OnWorldTickEnd.Broadcast(World, LEVELTICK_All, 0.0f);
		ExpectEndedWith(TEXT("A window with no frames"), Result.Get(), TEXT("no frames"));
	}

	// The listener unregistered directly.
	{
		const TArray<UNetworkMetricsBaseListener*> Before = GetOwnedListenersCopy(Driver);
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartSample(*this, Subsystem, World, Metrics, {}, 10.0f);
		UNetworkMetricsSamplingListener* Listener = FindNewSamplingListener(Driver, Before);
		if (!Result || !TestNotNull(TEXT("The sample has a listener"), Listener))
		{
			return false;
		}

		Database->UnregisterListener(Listener);
		Worlds.TestWorlds.TickAll(1);
		ExpectEndedWith(TEXT("Unregistering the listener directly"), Result.Get(), TEXT("unregistered"));
	}

	// The database's listeners reset.
	{
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartSample(*this, Subsystem, World, Metrics, {}, 10.0f);
		if (!Result)
		{
			return false;
		}

		Database->ResetListeners();
		Worlds.TestWorlds.TickAll(1);
		ExpectEndedWith(TEXT("Resetting the database's listeners"), Result.Get(), TEXT("unregistered"));
	}

	// Deinitialize ends pending samples and refuses new ones.
	{
		TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result = StartSample(*this, Subsystem, World, Metrics, {}, 10.0f);
		if (!Result)
		{
			return false;
		}

		Subsystem->Deinitialize();
		ExpectEndedWith(TEXT("Deinitialize"), Result.Get(), TEXT("shut down"));
		TestFalse(TEXT("Deinitialize removes the tick end binding"), FSubsystemTestAccessor::IsBoundToWorldTickEnd(*Subsystem));

		UNetworkMetricsSampleAsyncResult* Refused = nullptr;
		const FString Error = CaptureScriptError([&Refused, Subsystem, World, &Metrics]() { Refused = Subsystem->SampleMetrics(World, NAME_None, Metrics, {}, 1.0f); });
		TestRefusedSample(*this, TEXT("Sampling during teardown"), Error, Refused);
	}

	TestEqual(TEXT("Ending samples doesn't ensure"), EnsureScope.GetCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemSampleLossTest, "System.Engine.Networking.ReplicationSubsystem.SamplePacketLoss", TestFlags)
bool FNetworkReplicationSubsystemSampleLossTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds;
	UNetDriver* ServerDriver = Worlds.GetServerDriver();
	UNetDriver* ClientDriver = Worlds.bClientsConnected ? Worlds.TestWorlds.Clients[0].GetNetDriver() : nullptr;
	if (!TestServerReady(*this, Worlds, ServerDriver) || !TestNotNull(TEXT("The client has a driver"), ClientDriver) || !ServerDriver || !ClientDriver)
	{
		return false;
	}

	constexpr double ExpectedLoss = 0.1;
	FPacketSimulationSettings LossSettings;
	LossSettings.PktLoss = 10;
	const FScopedNetEmulationOverride LossOverride(ClientDriver, LossSettings);

	// Both ends send a packet every frame, so the window has enough packets for the bound below.
	ServerDriver->KeepAliveTime = 0.0f;
	ClientDriver->KeepAliveTime = 0.0f;

	// Warm up, so the window starts with loss detection already running.
	Worlds.TestWorlds.TickAll(60);

	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();
	TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> ServerSample = StartSample(*this, Subsystem, Worlds.GetServerWorld(), {},
		{ TInstancedStruct<FNetworkMetricsMutator>::Make<FNetworkMetricsMutatorInPacketLoss>(), MakeSumMutator(Metric::InPacketsPerFrame), MakeSumMutator(Metric::InLostPacketsFoundPerFrame) }, 10.0f);
	TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> ClientSample = StartSample(*this, Subsystem, Worlds.TestWorlds.Clients[0].GetWorld(), {},
		{ TInstancedStruct<FNetworkMetricsMutator>::Make<FNetworkMetricsMutatorOutPacketLoss>(), MakeSumMutator(Metric::OutPacketsPerFrame) }, 10.0f);
	if (!ServerSample || !ClientSample)
	{
		return false;
	}

	Worlds.TestWorlds.TickAllUntil([&ServerSample, &ClientSample]() { return ServerSample->bIsComplete && ClientSample->bIsComplete; }, 0.0166f, 1200);
	if (!TestTrue(TEXT("Both samples complete without an error"), ServerSample->bIsComplete && ServerSample->Error.IsEmpty() && ClientSample->bIsComplete && ClientSample->Error.IsEmpty()))
	{
		return false;
	}

	// The loss is random, so each endpoint's rate is checked against a 5-sigma binomial bound from its own number of packets.
	auto CheckLoss = [this, ExpectedLoss](const TCHAR* Label, const FNetworkMetricsSampleResult& Value, FName LossName, double NumPackets)
	{
		// Enough that the bound is narrower than the expected loss, so a mutator reporting no loss fails.
		constexpr double MinPackets = 400.0;
		if (!TestTrue(FString::Printf(TEXT("%s: enough packets for a meaningful bound (%.0f)"), Label, NumPackets), NumPackets >= MinPackets))
		{
			return;
		}

		const FNetworkMetricValue* Loss = FindValue(Value.Mutators, LossName);
		if (TestNotNull(FString::Printf(TEXT("%s: the loss is sampled"), Label), Loss))
		{
			TestEqual(FString::Printf(TEXT("%s: the loss is a Float"), Label), Loss->Value.GetType(), EVariantTypes::Float);
			const double MeasuredLoss = GetNumber(Loss->Value) / 100.0;
			const double Bound = 5.0 * FMath::Sqrt(ExpectedLoss * (1.0 - ExpectedLoss) / NumPackets);
			TestTrue(FString::Printf(TEXT("%s: loss %.4f is within %.4f of %.2f over %.0f packets"), Label, MeasuredLoss, Bound, ExpectedLoss, NumPackets),
				FMath::Abs(MeasuredLoss - ExpectedLoss) <= Bound);
			TestTrue(FString::Printf(TEXT("%s: some loss is measured"), Label), MeasuredLoss > 0.0);
		}
	};

	const FNetworkMetricsSampleResult& Server = ServerSample->Value;
	const FNetworkMetricValue* Received = FindValue(Server.Mutators, FName("InPacketsPerFrameSum"));
	const FNetworkMetricValue* Lost = FindValue(Server.Mutators, FName("InLostPacketsFoundPerFrameSum"));
	TestTrue(TEXT("The server's packet counts are sampled"), Received && Lost);
	if (Received && Lost)
	{
		CheckLoss(TEXT("Server incoming"), Server, FName("InPacketLoss"), GetNumber(Received->Value) + GetNumber(Lost->Value));
	}

	const FNetworkMetricsSampleResult& Client = ClientSample->Value;
	if (const FNetworkMetricValue* Sent = FindValue(Client.Mutators, FName("OutPacketsPerFrameSum")); TestNotNull(TEXT("The client's packet count is sampled"), Sent))
	{
		CheckLoss(TEXT("Client outgoing"), Client, FName("OutPacketLoss"), GetNumber(Sent->Value));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemGameModuleMutatorTest, "System.Engine.Networking.ReplicationSubsystem.GameModuleMutator", TestFlags)
bool FNetworkReplicationSubsystemGameModuleMutatorTest::RunTest(const FString& Parameters)
{
	// FNetworkMetricsTestMaxMutator is defined in the EngineTest game module, which this plugin can't link against, so it's found by path.
	const UScriptStruct* MaxMutatorStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/EngineTest.NetworkMetricsTestMaxMutator"));
	if (!MaxMutatorStruct)
	{
		if (FCString::Stricmp(FApp::GetProjectName(), TEXT("EngineTest")) == 0)
		{
			AddError(TEXT("EngineTest's FNetworkMetricsTestMaxMutator wasn't found. Keep its path in sync with this test."));
		}
		else
		{
			AddInfo(TEXT("The game-module mutator is defined in EngineTest, so this check only runs there."));
		}
		return true;
	}

	if (!TestTrue(TEXT("The game-module mutator is a mutator"), MaxMutatorStruct->IsChildOf(FNetworkMetricsMutator::StaticStruct())))
	{
		return false;
	}

	// Exposed to scripts: its config is reflected for Python, and it's offered as a template.
	const FNameProperty* MetricNameProperty = FindFProperty<FNameProperty>(MaxMutatorStruct, TEXT("MetricName"));
	// SetMutatorNameProperty checks the property exists, so stop here rather than crash the runner.
	if (!TestNotNull(TEXT("The game-module mutator reflects MetricName as an FName"), MetricNameProperty))
	{
		return false;
	}

	TestTrue(TEXT("MetricName is Config"), MetricNameProperty->HasAnyPropertyFlags(CPF_Config));
	TestTrue(TEXT("MetricName is PythonReadWrite"), MetricNameProperty->HasMetaData(TEXT("PythonReadWrite")));

	FSubsystemTestWorlds Worlds;
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}

	UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();
	TArray<TInstancedStruct<FNetworkMetricsMutator>> Templates;
	FString Error = CaptureScriptError([&Templates, Subsystem]() { Templates = Subsystem->GetMetricsMutatorTemplates(); });
	TestTrue(TEXT("GetMetricsMutatorTemplates raises no error"), Error.IsEmpty());
	TestTrue(TEXT("The game-module mutator is a template"),
		Templates.ContainsByPredicate([MaxMutatorStruct](const TInstancedStruct<FNetworkMetricsMutator>& Template) { return Template.GetScriptStruct() == MaxMutatorStruct; }));

	// Samples correctly: configured through reflection like a script would, alongside the engine's Max mutator for the same metric.
	TInstancedStruct<FNetworkMetricsMutator> MaxMutator;
	MaxMutator.InitializeAsScriptStruct(MaxMutatorStruct);
	SetMutatorNameProperty(MaxMutator, FName("MetricName"), Metric::OutPacketsPerFrame);

	TInstancedStruct<FNetworkMetricsMutator> EngineMaxMutator = TInstancedStruct<FNetworkMetricsMutator>::Make<FNetworkMetricsMutatorMax>();
	SetMutatorNameProperty(EngineMaxMutator, FName("MetricName"), Metric::OutPacketsPerFrame);
	SetMutatorNameProperty(EngineMaxMutator, FName("NameOverride"), FName("EngineOutPacketsPerFrameMax"));

	TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Sample = StartSample(*this, Subsystem, Worlds.GetServerWorld(), {},
		{ MaxMutator, EngineMaxMutator }, 1.0f);
	if (!Sample)
	{
		return false;
	}

	Worlds.TestWorlds.TickAllUntil([&Sample]() { return Sample->bIsComplete; }, 0.0166f, 200);
	if (!TestTrue(FString::Printf(TEXT("The sample completes without an error: %s"), *Sample->Error), Sample->bIsComplete && Sample->Error.IsEmpty()))
	{
		return false;
	}

	const FNetworkMetricsSampleResult& Result = Sample->Value;
	const FNetworkMetricValue* Max = FindValue(Result.Mutators, FName("OutPacketsPerFrameMax"));
	const FNetworkMetricValue* EngineMax = FindValue(Result.Mutators, FName("EngineOutPacketsPerFrameMax"));
	if (TestNotNull(TEXT("The game-module mutator is sampled under its configured name"), Max) && TestNotNull(TEXT("The engine's Max mutator is sampled"), EngineMax))
	{
		TestEqual(TEXT("The game-module mutator's value is an Int64"), Max->Value.GetType(), EVariantTypes::Int64);
		const double MaxValue = GetNumber(Max->Value);
		TestTrue(FString::Printf(TEXT("The server sent packets in some frame (max %.0f)"), MaxValue), MaxValue >= 1.0);
		TestEqual(TEXT("The game-module mutator's max matches the engine's Max mutator over the same frames"), MaxValue, GetNumber(EngineMax->Value));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemNetworkProfilerStateTest, "System.Engine.Networking.ReplicationSubsystem.NetworkProfilerState", TestFlags)
bool FNetworkReplicationSubsystemNetworkProfilerStateTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UNetworkReplicationSubsystem> Subsystem(NewObject<UNetworkReplicationSubsystem>());

#if USE_NETWORK_PROFILER
	if (GNetworkProfiler.IsTrackingEnabled())
	{
		AddWarning(TEXT("The network profiler is already recording, so the test can't start a session of its own."));
		return true;
	}

	const FNetworkProfilerState Before = Subsystem->GetNetworkProfilerState();
	TestTrue(TEXT("The profiler is available"), Before.bIsAvailable);
	TestFalse(TEXT("Tracking is off before ENABLE"), Before.bIsTrackingEnabled);
	TestTrue(TEXT("There's no session file before ENABLE"), Before.SessionFileName.IsEmpty());

	const FString FileName = FString::Printf(TEXT("NetworkReplicationSubsystemTest-%s.nprof"), *FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		GNetworkProfiler.EnableTracking(false);
		GNetworkProfiler.SetNextFileName(FString());
		IFileManager::Get().Delete(*(FPaths::ProfilingDir() + FileName));
	};

	GNetworkProfiler.SetNextFileName(FileName);
	GNetworkProfiler.Exec(nullptr, TEXT("ENABLE"), *GLog);
	const FNetworkProfilerState Recording = Subsystem->GetNetworkProfilerState();
	TestTrue(TEXT("Tracking is on after ENABLE"), Recording.bIsTrackingEnabled);
	TestTrue(FString::Printf(TEXT("The session file %s is the requested one"), *Recording.SessionFileName), Recording.SessionFileName.EndsWith(FileName));
	TestFalse(TEXT("The session file path is absolute"), FPaths::IsRelative(Recording.SessionFileName));

	GNetworkProfiler.Exec(nullptr, TEXT("DISABLE"), *GLog);
	const FNetworkProfilerState After = Subsystem->GetNetworkProfilerState();
	TestFalse(TEXT("Tracking is off after DISABLE"), After.bIsTrackingEnabled);
	TestTrue(TEXT("There's no session file after DISABLE"), After.SessionFileName.IsEmpty());
#else
	TestFalse(TEXT("The profiler isn't available in this build"), Subsystem->GetNetworkProfilerState().bIsAvailable);
#endif

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemListNetConnectionsTest, "System.Engine.Networking.ReplicationSubsystem.ListNetConnections", TestFlags)
bool FNetworkReplicationSubsystemListNetConnectionsTest::RunTest(const FString& Parameters)
{
	FSubsystemTestWorlds Worlds(EReplicationSystem::Iris, 2);
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}

	const UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();

	TArray<FNetConnectionInfo> ServerConnections;
	FString Error = CaptureScriptError([&ServerConnections, Subsystem, &Worlds]() { ServerConnections = Subsystem->ListNetConnections(Worlds.GetServerWorld(), NAME_None); });
	TestTrue(TEXT("Listing the server's connections raises no error"), Error.IsEmpty());
	if (TestEqual(TEXT("The server lists one connection per client"), ServerConnections.Num(), 2))
	{
		for (const FNetConnectionInfo& Connection : ServerConnections)
		{
			TestFalse(TEXT("A client connection isn't a server connection"), Connection.bIsServerConnection);
			TestFalse(TEXT("A client connection isn't a child connection"), Connection.bIsChildConnection);
			TestEqual(TEXT("A client connection is open"), Connection.State, FString(TEXT("Open")));
			TestFalse(TEXT("A client connection has a description"), Connection.Description.IsEmpty());
		}
		TestNotEqual(TEXT("The client connections have different ids"), ServerConnections[0].ConnectionId, ServerConnections[1].ConnectionId);
	}

	TArray<FNetConnectionInfo> ClientConnections;
	UWorld* ClientWorld = Worlds.TestWorlds.Clients[0].GetWorld();
	Error = CaptureScriptError([&ClientConnections, Subsystem, ClientWorld]() { ClientConnections = Subsystem->ListNetConnections(ClientWorld, NAME_None); });
	TestTrue(TEXT("Listing a client's connections raises no error"), Error.IsEmpty());
	if (TestEqual(TEXT("A client lists its server connection"), ClientConnections.Num(), 1))
	{
		TestTrue(TEXT("A client's connection is a server connection"), ClientConnections[0].bIsServerConnection);
	}

	Error = CaptureScriptError([&ClientConnections, Subsystem, &Worlds]() { ClientConnections = Subsystem->ListNetConnections(Worlds.GetServerWorld(), FName("NoSuchNetDriver")); });
	TestFalse(TEXT("An unknown driver raises an error"), Error.IsEmpty());
	TestTrue(TEXT("An unknown driver returns nothing"), ClientConnections.IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkReplicationSubsystemReplicatedObjectsTest, "System.Engine.Networking.ReplicationSubsystem.ReplicatedObjects", TestFlags)
bool FNetworkReplicationSubsystemReplicatedObjectsTest::RunTest(const FString& Parameters)
{
	// A driver that doesn't replicate with Iris has no replication system to read.
	{
		FSubsystemTestWorlds Worlds(EReplicationSystem::Generic, 1);
		UNetDriver* Driver = Worlds.GetServerDriver();
		if (!TestServerReady(*this, Worlds, Driver))
		{
			return false;
		}

		const UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();
		TArray<FReplicatedObjectInfo> Objects;
		const FString Error = CaptureScriptError([&Objects, Subsystem, &Worlds]() { Objects = Subsystem->ListReplicatedRootObjects(Worlds.GetServerWorld(), NAME_None); });
		TestTrue(TEXT("A driver without Iris raises an error"), Error.Contains(TEXT("Iris")));
		TestTrue(TEXT("A driver without Iris returns nothing"), Objects.IsEmpty());
	}

	FSubsystemTestWorlds Worlds(EReplicationSystem::Iris, 2);
	UNetDriver* Driver = Worlds.GetServerDriver();
	if (!TestServerReady(*this, Worlds, Driver))
	{
		return false;
	}
	Worlds.TestWorlds.TickAll(5);

	const UNetworkReplicationSubsystem* Subsystem = Worlds.Subsystem.Get();
	UWorld* World = Worlds.GetServerWorld();

	TArray<FReplicatedObjectInfo> RootObjects;
	FString Error = CaptureScriptError([&RootObjects, Subsystem, World]() { RootObjects = Subsystem->ListReplicatedRootObjects(World, NAME_None); });
	TestTrue(TEXT("Listing root objects raises no error"), Error.IsEmpty());
	if (!TestFalse(TEXT("The server replicates root objects"), RootObjects.IsEmpty()))
	{
		return false;
	}

	for (const FReplicatedObjectInfo& RootObject : RootObjects)
	{
		TestFalse(TEXT("A root object has a NetRefHandle"), RootObject.NetRefHandle.IsEmpty());
		TestTrue(TEXT("A root object has no root object"), RootObject.RootObjectNetRefHandle.IsEmpty());
	}

	// A name filter that matches nothing.
	{
		TArray<FReplicatedObjectInfo> Filtered;
		Error = CaptureScriptError([&Filtered, Subsystem, World]() { Filtered = Subsystem->ListReplicatedRootObjects(World, NAME_None, TEXT("NoSuchObjectName")); });
		TestTrue(TEXT("A name filter raises no error"), Error.IsEmpty());
		TestTrue(TEXT("A name filter that matches nothing returns nothing"), Filtered.IsEmpty());
	}

	const FReplicatedObjectInfo* RootObjectWithInstance = RootObjects.FindByPredicate([](const FReplicatedObjectInfo& Info) { return Info.Object.IsValid(); });
	if (TestNotNull(TEXT("A root object has an instance"), RootObjectWithInstance))
	{
		UObject* Object = RootObjectWithInstance->Object.Get();
		FReplicatedObjectNetInfo NetInfo;
		Error = CaptureScriptError([&NetInfo, Subsystem, World, Object]() { NetInfo = Subsystem->GetReplicatedObjectNetInfo(World, NAME_None, Object); });
		TestTrue(TEXT("Reading an object's net info raises no error"), Error.IsEmpty());
		TestEqual(TEXT("The net info is for the requested object"), NetInfo.Object.NetRefHandle, RootObjectWithInstance->NetRefHandle);
		TestEqual(TEXT("The net info has one entry per connection"), NetInfo.Connections.Num(), 2);
	}

	// An object the driver doesn't replicate.
	{
		FReplicatedObjectNetInfo NetInfo;
		Error = CaptureScriptError([&NetInfo, Subsystem, World]() { NetInfo = Subsystem->GetReplicatedObjectNetInfo(World, NAME_None, World); });
		TestTrue(TEXT("An object that isn't replicated raises an error"), Error.Contains(TEXT("not replicated")));
		TestTrue(TEXT("An object that isn't replicated returns nothing"), NetInfo.Object.NetRefHandle.IsEmpty());
	}

	TArray<FNetConnectionInfo> Connections;
	Error = CaptureScriptError([&Connections, Subsystem, World]() { Connections = Subsystem->ListNetConnections(World, NAME_None); });
	if (TestFalse(TEXT("The server has connections"), Connections.IsEmpty()))
	{
		const int32 ConnectionId = Connections[0].ConnectionId;

		TArray<FReplicatedObjectInfo> RelevantObjects;
		Error = CaptureScriptError([&RelevantObjects, Subsystem, World, ConnectionId]() { RelevantObjects = Subsystem->ListRelevantRootObjects(World, NAME_None, ConnectionId, TEXT(""), true); });
		TestTrue(TEXT("Listing relevant objects raises no error"), Error.IsEmpty());
		TestFalse(TEXT("The connection has relevant root objects"), RelevantObjects.IsEmpty());
		for (const FReplicatedObjectInfo& RelevantObject : RelevantObjects)
		{
			const bool bIsRootObject = RootObjects.ContainsByPredicate([&RelevantObject](const FReplicatedObjectInfo& Info) { return Info.NetRefHandle == RelevantObject.NetRefHandle; });
			TestTrue(TEXT("A relevant object is a replicated root object"), bIsRootObject);
			TestFalse(TEXT("A relevant object has filter info when requested"), RelevantObject.FilterInfo.IsEmpty());
		}
	}

	// A connection the driver doesn't have.
	{
		TArray<FReplicatedObjectInfo> RelevantObjects;
		Error = CaptureScriptError([&RelevantObjects, Subsystem, World]() { RelevantObjects = Subsystem->ListRelevantRootObjects(World, NAME_None, 12345); });
		TestFalse(TEXT("An unknown connection raises an error"), Error.IsEmpty());
		TestTrue(TEXT("An unknown connection returns nothing"), RelevantObjects.IsEmpty());
	}

	// A client has no per connection relevancy.
	{
		UWorld* ClientWorld = Worlds.TestWorlds.Clients[0].GetWorld();
		TArray<FReplicatedObjectInfo> RelevantObjects;
		Error = CaptureScriptError([&RelevantObjects, Subsystem, ClientWorld]() { RelevantObjects = Subsystem->ListRelevantRootObjects(ClientWorld, NAME_None, 1); });
		TestTrue(TEXT("A client raises an error for relevancy"), Error.Contains(TEXT("server")));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
