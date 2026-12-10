// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/NetworkReplicationSubsystem.h"

#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "Containers/Ticker.h"
#include "Blueprint/BlueprintExceptionInfo.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "Engine/ChildConnection.h"
#include "Engine/DemoNetDriver.h"
#include "Engine/Engine.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "EngineLogs.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Iris/IrisConfig.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemDebugSnapshot.h"
#include "Net/Core/Connection/ConnectionHandle.h"
#include "Net/NetworkMetricsDefs.h"
#include "Net/NetworkMetricsMutators.h"
#include "Net/NetworkMetricsSampleAsyncResult.h"
#include "Net/NetworkProfiler.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NetworkReplicationSubsystem)

namespace UE::Net::Private::NetworkReplicationSubsystem
{
	static bool bNetReplicationSubsystemEnabled = WITH_EDITOR;
	static FAutoConsoleVariableRef CVarNetReplicationSubsystemEnabled(
		TEXT("net.ReplicationSubsystem.Enabled"),
		bNetReplicationSubsystemEnabled,
		TEXT("Whether UNetworkReplicationSubsystem is created: the Python and MCP networking tools (list net drivers and connections, read and sample ")
		TEXT("network metrics, add and remove metrics listeners, read Iris replication state). Read once at engine startup. On by default in editor builds, off in cooked games and servers. ")
		TEXT("Enable in a cooked build with [ConsoleVariables] net.ReplicationSubsystem.Enabled=1 in DefaultEngine.ini, or -dpcvars=net.ReplicationSubsystem.Enabled=1. ")
		TEXT("Never available in Shipping builds."),
		ECVF_ReadOnly);

	/**
	 * Raises a script error, which Python gets as an exception and MCP as an error. Logged instead when there's no script frame.
	 * Broadcasts the exception directly rather than through UKismetSystemLibrary::RaiseScriptError, which only logs outside the
	 * editor, so MCP sees errors in cooked builds too.
	 */
	void RaiseError(const FString& Message)
	{
		if (FFrame* TopFrame = FFrame::GetThreadLocalTopStackFrame())
		{
			const FBlueprintExceptionInfo ExceptionInfo(EBlueprintExceptionType::UserRaisedError, FText::FromString(Message));
			FBlueprintCoreDelegates::ThrowScriptException(TopFrame->Object, *TopFrame, ExceptionInfo);
		}
		else
		{
			UE_LOGF(LogNet, Error, "UNetworkReplicationSubsystem: %ls", *Message);
		}
	}

	FNetworkMetricValue MakeMetricValue(FName Name, const FNetworkMetricValueVariant& Value)
	{
		FNetworkMetricValue Result;
		Result.Name = Name;
		if (const int64* IntValue = Value.TryGet<int64>())
		{
			Result.Value = *IntValue;
		}
		else
		{
			Result.Value = Value.Get<float>();
		}
		return Result;
	}

	/**
	 * Whether a mutator type can be instantiated and called. The base and any other type with real pure virtuals are excluded.
	 * Intermediate types that only use PURE_VIRTUAL can't be detected at runtime outside CHECK_PUREVIRTUALS builds.
	 */
	bool IsConcreteMutatorType(const UScriptStruct* Struct)
	{
		if (Struct == nullptr || !Struct->IsChildOf(FNetworkMetricsMutator::StaticStruct()) || Struct == FNetworkMetricsMutator::StaticStruct())
		{
			return false;
		}

		const UScriptStruct::ICppStructOps* StructOps = Struct->GetCppStructOps();
		return StructOps != nullptr && !StructOps->IsAbstract();
	}

	FString DescribeRow(int32 RowIndex, const FNetworkMetricConfig& Row)
	{
		return FString::Printf(TEXT("Row %d (MetricName=%s, Mutator=%s, Class=%s)"), RowIndex, *Row.MetricName.ToString(),
			Row.Mutator.GetScriptStruct() ? *Row.Mutator.GetScriptStruct()->GetName() : TEXT("None"), *Row.Class.ToString());
	}

	/** The active driver, in any engine world context, whose metrics database is Database, or null if there's none. */
	UNetDriver* FindActiveNetDriverWithDatabase(const UNetworkMetricsDatabase* Database)
	{
		if (GEngine == nullptr || Database == nullptr)
		{
			return nullptr;
		}

		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			for (const FNamedNetDriver& NamedDriver : Context.ActiveNetDrivers)
			{
				UNetDriver* Driver = NamedDriver.NetDriver;
				if (Driver && Driver->GetMetrics() == Database)
				{
					return Driver;
				}
			}
		}

		return nullptr;
	}

	/** The database's NumStatPeriodUpdates metric, or 0 if there's no database or it doesn't have the metric. */
	int64 GetNumStatPeriodUpdates(const UNetworkMetricsDatabase* Database)
	{
		if (Database)
		{
			if (const TOptional<FNetworkMetricValueVariant> NumUpdates = Database->GetValue(Metric::NumStatPeriodUpdates))
			{
				if (const int64* NumUpdatesInt = NumUpdates->TryGet<int64>())
				{
					return *NumUpdatesInt;
				}
			}
		}
		return 0;
	}

	/**
	 * How long past the request a sample waits for the driver's next StatPeriod update before it fails. The update is due within
	 * one StatPeriod of the request, so this only catches a driver that stopped updating.
	 */
	constexpr double StatPeriodUpdateTimeoutMarginSeconds = 5.0;

	/** Whether Driver is still one of the active drivers in World's engine world context. */
	bool IsActiveNetDriver(const UWorld* World, const UNetDriver* Driver)
	{
		const FWorldContext* Context = (GEngine && World) ? GEngine->GetWorldContextFromWorld(World) : nullptr;
		if (Context == nullptr)
		{
			return false;
		}

		return Context->ActiveNetDrivers.ContainsByPredicate([Driver](const FNamedNetDriver& NamedDriver)
		{
			return NamedDriver.NetDriver == Driver;
		});
	}

	/** Adds a connection and its child connections. */
	void AppendConnectionInfos(UNetConnection& Connection, bool bIsServerConnection, TArray<FNetConnectionInfo>& OutInfos)
	{
		TArray<UNetConnection*, TInlineAllocator<4>> Connections;
		Connections.Add(&Connection);
		for (UNetConnection* ChildConnection : Connection.Children)
		{
			if (ChildConnection)
			{
				Connections.Add(ChildConnection);
			}
		}

		for (UNetConnection* CurrentConnection : Connections)
		{
			FNetConnectionInfo& Info = OutInfos.AddDefaulted_GetRef();
			Info.ConnectionId = static_cast<int32>(CurrentConnection->GetConnectionHandle().GetParentConnectionId());
			Info.bIsChildConnection = CurrentConnection != &Connection;
			Info.bIsServerConnection = bIsServerConnection;
			Info.State = LexToString(CurrentConnection->GetConnectionState());
			Info.RemoteAddress = CurrentConnection->LowLevelGetRemoteAddress(true);
			// Only a server caches the view target on the connection.
			const bool bUsePlayerControllerViewTarget = bIsServerConnection && CurrentConnection->PlayerController;
			Info.ViewTarget = bUsePlayerControllerViewTarget ? CurrentConnection->PlayerController->GetViewTarget() : ToRawPtr(CurrentConnection->ViewTarget);
			Info.PlayerController = CurrentConnection->PlayerController;
			Info.PlayerId = CurrentConnection->PlayerId.ToDebugString();
			Info.Description = CurrentConnection->Describe();
		}
	}

	FReplicatedObjectInfo MakeReplicatedObjectInfo(const UE::Net::FReplicatedObjectDebugInfo& DebugInfo)
	{
		FReplicatedObjectInfo Info;
		Info.NetRefHandle = DebugInfo.NetRefHandle.ToString();
		Info.Object = DebugInfo.Instance;
		Info.ProtocolName = DebugInfo.ProtocolName;
		if (DebugInfo.RootObject.IsValid())
		{
			Info.RootObjectNetRefHandle = DebugInfo.RootObject.ToString();
		}
		Info.NumSubObjects = DebugInfo.NumSubObjects;
		Info.FilterInfo = DebugInfo.FilterInfo;
		return Info;
	}

	/** Converts the objects whose object or protocol name contains NameFilter, all of them when it is empty. */
	TArray<FReplicatedObjectInfo> MakeReplicatedObjectInfos(TConstArrayView<UE::Net::FReplicatedObjectDebugInfo> DebugInfos, FStringView NameFilter)
	{
		TArray<FReplicatedObjectInfo> Infos;
		for (const UE::Net::FReplicatedObjectDebugInfo& DebugInfo : DebugInfos)
		{
			const UObject* Instance = DebugInfo.Instance.Get();
			if (NameFilter.IsEmpty() || DebugInfo.ProtocolName.Contains(NameFilter) || (Instance && Instance->GetName().Contains(NameFilter)))
			{
				Infos.Add(MakeReplicatedObjectInfo(DebugInfo));
			}
		}
		return Infos;
	}
}

bool UNetworkReplicationSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if UE_BUILD_SHIPPING
	return false;
#else
	// Always created in the cook: the cook only bakes toolsets registered while it runs, and the baked entry lets a cooked
	// build be switched on at launch without recooking.
	if (!UE::Net::Private::NetworkReplicationSubsystem::bNetReplicationSubsystemEnabled && !IsRunningCookCommandlet())
	{
		static bool bLogged = false;
		if (!bLogged)
		{
			bLogged = true;
			UE_LOGF(LogNet, Log, "NetworkReplicationSubsystem not created: net.ReplicationSubsystem.Enabled is 0. Set it to 1 in DefaultEngine.ini [ConsoleVariables] or launch with -dpcvars=net.ReplicationSubsystem.Enabled=1 to enable the networking tools for Python and MCP.");
		}
		return false;
	}
	return Super::ShouldCreateSubsystem(Outer);
#endif
}

void UNetworkReplicationSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	BindWorldDelegates();

	ToolsetRegistration.Emplace(StaticClass());
}

void UNetworkReplicationSubsystem::Deinitialize()
{
	bTearingDown = true;

	for (const int32 SampleId : GetPendingSampleIds())
	{
		FinishSample(SampleId, TEXT("The networking subsystem shut down before the sample finished."));
	}

	UnbindPendingSampleTicks();
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
	WorldCleanupHandle.Reset();

	ToolsetRegistration.Reset();

	Super::Deinitialize();
}

UObject* UNetworkReplicationSubsystem::ResolveToolDispatchTarget() const
{
	return GEngine ? GEngine->GetEngineSubsystem<UNetworkReplicationSubsystem>() : nullptr;
}

TArray<FNetDriverInfo> UNetworkReplicationSubsystem::ListNetDrivers() const
{
	TArray<FNetDriverInfo> Infos;
	if (!GEngine)
	{
		return Infos;
	}

	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		for (const FNamedNetDriver& NamedDriver : Context.ActiveNetDrivers)
		{
			const UNetDriver* Driver = NamedDriver.NetDriver;
			if (!IsValid(Driver))
			{
				continue;
			}

			FNetDriverInfo& Info = Infos.AddDefaulted_GetRef();
			Info.World = Context.World();
			Info.NetDriverName = Driver->NetDriverName;
			Info.NetDriverDefinition = Driver->GetNetDriverDefinition();
			Info.WorldType = Context.WorldType;
			Info.PIEInstance = Context.PIEInstance;
			Info.bIsServer = Driver->IsServer();
			Info.bUsesIris = Driver->IsUsingIrisReplication();
			Info.bIsReplayDriver = Driver->IsA<UDemoNetDriver>();
			Info.NumConnections = Info.bIsServer ? Driver->ClientConnections.Num() : (Driver->ServerConnection != nullptr ? 1 : 0);
			Info.bCollectingNetStats = Driver->IsCollectingNetStats();
			Info.bUpdatesStatPeriodMetrics = Driver->ShouldUpdateStats();
		}
	}

	return Infos;
}

FNetworkProfilerState UNetworkReplicationSubsystem::GetNetworkProfilerState() const
{
	FNetworkProfilerState State;
#if USE_NETWORK_PROFILER
	State.bIsAvailable = true;
	State.bIsTrackingEnabled = GNetworkProfiler.IsTrackingEnabled();
	State.SessionFileName = GNetworkProfiler.GetCurrentFileName();
#endif
	return State;
}

TArray<FNetworkMetricValue> UNetworkReplicationSubsystem::ListMetrics(UWorld* World, FName NetDriverName) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	UNetDriver* Driver = nullptr;
	const UNetworkMetricsDatabase* Database = ResolveReadableMetricsOrRaiseError(World, NetDriverName, Driver);
	if (!Database)
	{
		return {};
	}

	TArray<FName> MetricNames;
	Database->GetMetricNames(MetricNames);
	MetricNames.Sort(FNameLexicalLess());

	TArray<FNetworkMetricValue> Values;
	Values.Reserve(MetricNames.Num());
	for (const FName MetricName : MetricNames)
	{
		if (const TOptional<UE::Net::FNetworkMetricValueVariant> Value = Database->GetValue(MetricName))
		{
			Values.Add(MakeMetricValue(MetricName, *Value));
		}
	}

	return Values;
}

TArray<FNetworkMetricValue> UNetworkReplicationSubsystem::GetMetrics(UWorld* World, FName NetDriverName, const TArray<FName>& MetricNames) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	UNetDriver* Driver = nullptr;
	const UNetworkMetricsDatabase* Database = ResolveReadableMetricsOrRaiseError(World, NetDriverName, Driver);
	if (!Database)
	{
		return {};
	}

	TArray<FNetworkMetricValue> Values;
	Values.Reserve(MetricNames.Num());

	TArray<FString> UnknownNames;
	for (const FName MetricName : MetricNames)
	{
		if (const TOptional<UE::Net::FNetworkMetricValueVariant> Value = Database->GetValue(MetricName))
		{
			Values.Add(MakeMetricValue(MetricName, *Value));
		}
		else
		{
			UnknownNames.Add(MetricName.ToString());
		}
	}

	if (!UnknownNames.IsEmpty())
	{
		RaiseError(FString::Printf(TEXT("Unknown metric(s) on net driver %s: %s. ListMetrics lists the metrics a driver has."),
			*Driver->NetDriverName.ToString(), *FString::Join(UnknownNames, TEXT(", "))));
		return {};
	}

	return Values;
}

TArray<TInstancedStruct<FNetworkMetricsMutator>> UNetworkReplicationSubsystem::GetMetricsMutatorTemplates() const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	TArray<const UScriptStruct*> MutatorTypes;
	for (TObjectIterator<UScriptStruct> It; It; ++It)
	{
		const UScriptStruct* Struct = *It;
		if (IsConcreteMutatorType(Struct) && (Struct->StructFlags & STRUCT_NewerVersionExists) == 0)
		{
			MutatorTypes.Add(Struct);
		}
	}

	MutatorTypes.Sort([](const UScriptStruct& A, const UScriptStruct& B)
	{
		return A.GetName() < B.GetName();
	});

	TArray<TInstancedStruct<FNetworkMetricsMutator>> Templates;
	Templates.Reserve(MutatorTypes.Num());
	for (const UScriptStruct* Struct : MutatorTypes)
	{
		Templates.AddDefaulted_GetRef().InitializeAsScriptStruct(Struct);
	}

	return Templates;
}

TArray<UNetworkMetricsBaseListener*> UNetworkReplicationSubsystem::AddMetricsListeners(UWorld* World, FName NetDriverName, const TArray<FNetworkMetricConfig>& Configs, float IntervalSeconds)
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	UNetDriver* Driver = ResolveNetDriverOrRaiseError(World, NetDriverName);
	if (!Driver)
	{
		return {};
	}

	if (!FMath::IsFinite(IntervalSeconds) || IntervalSeconds < 0.0f)
	{
		RaiseError(FString::Printf(TEXT("The listener interval must be a finite number of seconds, 0 or more, not %f."), IntervalSeconds));
		return {};
	}

	TArray<FNetworkMetricConfig> Rows = Configs;
	FString Error;
	if (!ValidateRequest(*Driver, Rows, ERequestListenerClasses::Runtime, Error))
	{
		RaiseError(Error);
		return {};
	}

	const TArray<TWeakObjectPtr<UNetworkMetricsBaseListener>> NewListeners = Driver->AddNetworkMetricsListeners(Rows, IntervalSeconds);
	if (NewListeners.IsEmpty())
	{
		RaiseError(FString::Printf(TEXT("Net driver %s refused the listeners. The log has the reason."), *Driver->NetDriverName.ToString()));
		return {};
	}

	TArray<UNetworkMetricsBaseListener*> Listeners;
	Listeners.Reserve(NewListeners.Num());
	for (const TWeakObjectPtr<UNetworkMetricsBaseListener>& Listener : NewListeners)
	{
		Listeners.Add(Listener.Get());
	}

	return Listeners;
}

void UNetworkReplicationSubsystem::RemoveMetricsListener(UNetworkMetricsBaseListener* Listener)
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	if (!IsValid(Listener))
	{
		RaiseError(TEXT("The listener is null or has been destroyed."));
		return;
	}

	if (Listener->IsA<UE::Net::Private::UNetworkMetricsSamplingListener>())
	{
		RaiseError(FString::Printf(TEXT("Listener %s belongs to a SampleMetrics call and is removed when the sample finishes."), *Listener->GetName()));
		return;
	}

	// Runtime listeners are owned by their database, which is their outer.
	UNetworkMetricsDatabase* Database = Cast<UNetworkMetricsDatabase>(Listener->GetOuter());
	if (Database == nullptr || !Database->IsListenerOwned(Listener))
	{
		RaiseError(FString::Printf(TEXT("Listener %s isn't a runtime listener, or was already removed. Ini and Stats listeners can't be removed."),
			*Listener->GetName()));
		return;
	}

	// A replay driver can process listeners off the game thread. The database's outer isn't its driver, so look the driver up.
	const UNetDriver* Driver = FindActiveNetDriverWithDatabase(Database);
	if (Driver && Driver->IsA<UDemoNetDriver>())
	{
		RaiseError(FString::Printf(TEXT("Listener %s is on a replay driver, whose listeners can't be changed."), *Listener->GetName()));
		return;
	}

	Database->UnregisterListener(Listener);
}

TArray<FNetworkMetricsListenerInfo> UNetworkReplicationSubsystem::ListMetricsListeners(UWorld* World, FName NetDriverName) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	UNetDriver* Driver = nullptr;
	const UNetworkMetricsDatabase* Database = ResolveReadableMetricsOrRaiseError(World, NetDriverName, Driver);
	if (!Database)
	{
		return {};
	}

	// A replay driver can process its listeners' mutators off the game thread, so they can't be copied safely.
	const bool bCanReadMutators = !Driver->IsA<UDemoNetDriver>();

	TArray<TPair<UNetworkMetricsBaseListener*, TArray<FName>>> RegisteredListeners;
	Database->GetRegisteredListeners(RegisteredListeners);

	TArray<FNetworkMetricsListenerInfo> Infos;
	Infos.Reserve(RegisteredListeners.Num());
	for (TPair<UNetworkMetricsBaseListener*, TArray<FName>>& Registered : RegisteredListeners)
	{
		UNetworkMetricsBaseListener* Listener = Registered.Key;
		if (Listener->IsA<UE::Net::Private::UNetworkMetricsSamplingListener>())
		{
			continue;
		}

		FNetworkMetricsListenerInfo& Info = Infos.AddDefaulted_GetRef();
		Info.Listener = Listener;
		Info.Class = Listener->GetClass();
		Info.IntervalSeconds = Listener->GetInterval();
		Info.bIsRuntime = Database->IsListenerOwned(Listener);

		Registered.Value.Sort(FNameLexicalLess());
		for (const FName MetricName : Registered.Value)
		{
			FNetworkMetricConfig& Row = Info.Configs.AddDefaulted_GetRef();
			Row.MetricName = MetricName;
			Row.Class = Listener->GetClass();
		}

		if (bCanReadMutators)
		{
			for (const TInstancedStruct<FNetworkMetricsMutator>& Mutator : Listener->GetMutators())
			{
				FNetworkMetricConfig& Row = Info.Configs.AddDefaulted_GetRef();
				Row.Mutator = Mutator;
				Row.Class = Listener->GetClass();
			}
		}
	}

	return Infos;
}

UNetworkMetricsSampleAsyncResult* UNetworkReplicationSubsystem::SampleMetrics(UWorld* World, FName NetDriverName, const TArray<FName>& MetricNames,
	const TArray<TInstancedStruct<FNetworkMetricsMutator>>& Mutators, float DurationSeconds)
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;
	using UE::AsyncFunctionResult::MakeErrorResult;

	if (bTearingDown)
	{
		return MakeErrorResult<UNetworkMetricsSampleAsyncResult>(TEXT("The networking subsystem is shutting down and can't start new samples."));
	}

	FString Error;
	UNetDriver* Driver = ResolveNetDriver(World, NetDriverName, Error);
	if (!Driver)
	{
		return MakeErrorResult<UNetworkMetricsSampleAsyncResult>(Error);
	}

	// Held for the whole cleanup, including callbacks after this subsystem's OnWorldCleanup handler has finished its samples.
	if (World->IsBeingCleanedUp())
	{
		return MakeErrorResult<UNetworkMetricsSampleAsyncResult>(FString::Printf(TEXT("World %s is being cleaned up and can't be sampled."),
			*World->GetPathName()));
	}

	if (!FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.0f)
	{
		return MakeErrorResult<UNetworkMetricsSampleAsyncResult>(FString::Printf(TEXT("The sample duration must be a finite number of seconds, more than 0, not %f."),
			DurationSeconds));
	}

	if (MetricNames.IsEmpty() && Mutators.IsEmpty())
	{
		return MakeErrorResult<UNetworkMetricsSampleAsyncResult>(TEXT("Nothing to sample: give at least one metric name or mutator."));
	}

	TArray<FNetworkMetricConfig> Rows;
	Rows.Reserve(MetricNames.Num() + Mutators.Num());
	for (const FName MetricName : MetricNames)
	{
		FNetworkMetricConfig& Row = Rows.AddDefaulted_GetRef();
		Row.MetricName = MetricName;
		Row.Class = UE::Net::Private::UNetworkMetricsSamplingListener::StaticClass();
	}
	for (const TInstancedStruct<FNetworkMetricsMutator>& Mutator : Mutators)
	{
		FNetworkMetricConfig& Row = Rows.AddDefaulted_GetRef();
		Row.Mutator = Mutator;
		Row.Class = UE::Net::Private::UNetworkMetricsSamplingListener::StaticClass();
	}

	if (!ValidateRequest(*Driver, Rows, ERequestListenerClasses::Sampling, Error))
	{
		return MakeErrorResult<UNetworkMetricsSampleAsyncResult>(Error);
	}

	// Checked before this sample's listener turns collection on.
	const int64 RequestNumStatPeriodUpdates = GetNumStatPeriodUpdates(Driver->GetMetrics());
	const bool bAwaitStatPeriodUpdate = Driver->ShouldUpdateStats() && !Driver->HasNetStatsUpdatedSinceCollectionStarted();

	// Every row has the same class, so this makes exactly one listener, of this call's own.
	const TArray<TWeakObjectPtr<UNetworkMetricsBaseListener>> NewListeners = Driver->AddNetworkMetricsListeners(Rows, 0.0);
	UE::Net::Private::UNetworkMetricsSamplingListener* Listener = NewListeners.Num() == 1 ? Cast<UE::Net::Private::UNetworkMetricsSamplingListener>(NewListeners[0].Get()) : nullptr;
	if (Listener == nullptr)
	{
		return MakeErrorResult<UNetworkMetricsSampleAsyncResult>(FString::Printf(TEXT("Net driver %s refused the sample. The log has the reason."),
			*Driver->NetDriverName.ToString()));
	}

	UNetworkMetricsSampleAsyncResult* Result = NewObject<UNetworkMetricsSampleAsyncResult>();

	UE::Net::Private::FNetworkMetricsPendingSample& Sample = PendingSamples.AddDefaulted_GetRef();
	Sample.Id = NextSampleId++;
	Sample.NetDriver = Driver;
	Sample.World = World;
	Sample.Listener = Listener;
	Sample.Result = Result;
	Sample.MetricNames = MetricNames;
	Sample.DurationSeconds = DurationSeconds;
	Sample.bAwaitingStatPeriodUpdate = bAwaitStatPeriodUpdate;
	Sample.RequestNumStatPeriodUpdates = RequestNumStatPeriodUpdates;
	Sample.RequestPlatformSeconds = FPlatformTime::Seconds();

	BindWorldDelegates();
	UpdatePendingSampleBindings();

	return Result;
}

TArray<FNetConnectionInfo> UNetworkReplicationSubsystem::ListNetConnections(UWorld* World, FName NetDriverName) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	const UNetDriver* Driver = ResolveNetDriverOrRaiseError(World, NetDriverName);
	if (!Driver)
	{
		return {};
	}

	TArray<FNetConnectionInfo> Infos;
	if (Driver->ServerConnection)
	{
		AppendConnectionInfos(*Driver->ServerConnection, true, Infos);
	}

	for (UNetConnection* Connection : Driver->ClientConnections)
	{
		if (Connection)
		{
			AppendConnectionInfos(*Connection, false, Infos);
		}
	}

	return Infos;
}

TArray<FReplicatedObjectInfo> UNetworkReplicationSubsystem::ListReplicatedRootObjects(UWorld* World, FName NetDriverName, const FString& NameFilter) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	const UReplicationSystem* ReplicationSystem = ResolveReplicationSystemOrRaiseError(World, NetDriverName);
	if (!ReplicationSystem)
	{
		return {};
	}

	TArray<UE::Net::FReplicatedObjectDebugInfo> DebugInfos;
	FString Error;
	if (!UE::Net::GetReplicatedRootObjects(ReplicationSystem, DebugInfos, Error))
	{
		RaiseError(Error);
		return {};
	}

	return MakeReplicatedObjectInfos(DebugInfos, NameFilter);
}

TArray<FReplicatedObjectInfo> UNetworkReplicationSubsystem::ListRelevantRootObjects(UWorld* World, FName NetDriverName, int32 ConnectionId,
	const FString& NameFilter, bool bIncludeFilterInfo) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	const UReplicationSystem* ReplicationSystem = ResolveReplicationSystemOrRaiseError(World, NetDriverName);
	if (!ReplicationSystem)
	{
		return {};
	}

	if (ConnectionId < 0)
	{
		RaiseError(FString::Printf(TEXT("%d is not a connection id. ListNetConnections lists the connections of a driver."), ConnectionId));
		return {};
	}

	TArray<UE::Net::FReplicatedObjectDebugInfo> DebugInfos;
	FString Error;
	const UE::Net::EReplicatedObjectFilterInfo FilterInfo = bIncludeFilterInfo ? UE::Net::EReplicatedObjectFilterInfo::Include : UE::Net::EReplicatedObjectFilterInfo::Exclude;
	if (!UE::Net::GetRelevantRootObjects(ReplicationSystem, static_cast<uint32>(ConnectionId), FilterInfo, DebugInfos, Error))
	{
		RaiseError(Error);
		return {};
	}

	return MakeReplicatedObjectInfos(DebugInfos, NameFilter);
}

FReplicatedObjectNetInfo UNetworkReplicationSubsystem::GetReplicatedObjectNetInfo(UWorld* World, FName NetDriverName, UObject* Object) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	const UReplicationSystem* ReplicationSystem = ResolveReplicationSystemOrRaiseError(World, NetDriverName);
	if (!ReplicationSystem)
	{
		return {};
	}

	if (!IsValid(Object))
	{
		RaiseError(TEXT("The object is null or is being destroyed."));
		return {};
	}

	UE::Net::FReplicatedObjectNetDebugInfo DebugInfo;
	FString Error;
	if (!UE::Net::GetReplicatedObjectNetInfo(ReplicationSystem, Object, DebugInfo, Error))
	{
		RaiseError(Error);
		return {};
	}

	FReplicatedObjectNetInfo Info;
	Info.Object = MakeReplicatedObjectInfo(DebugInfo.Object);
	Info.bHasWorldLocation = DebugInfo.bHasWorldLocation;
	Info.WorldLocation = DebugInfo.WorldLocation;
	Info.NetCullDistance = DebugInfo.CullDistance;
	Info.Connections.Reserve(DebugInfo.Connections.Num());
	for (UE::Net::FReplicatedObjectConnectionDebugInfo& ConnectionDebugInfo : DebugInfo.Connections)
	{
		FReplicatedObjectConnectionInfo& ConnectionInfo = Info.Connections.AddDefaulted_GetRef();
		ConnectionInfo.ConnectionId = static_cast<int32>(ConnectionDebugInfo.ConnectionId);
		ConnectionInfo.bIsRelevant = ConnectionDebugInfo.bIsRelevant;
		ConnectionInfo.Priority = ConnectionDebugInfo.Priority;
		ConnectionInfo.ReplicationWriterInfo = MoveTemp(ConnectionDebugInfo.ReplicationWriterInfo);
		ConnectionInfo.FilterInfo = MoveTemp(ConnectionDebugInfo.FilterInfo);
	}

	return Info;
}

const UReplicationSystem* UNetworkReplicationSubsystem::ResolveReplicationSystemOrRaiseError(UWorld* World, FName NetDriverName) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	const UNetDriver* Driver = ResolveNetDriverOrRaiseError(World, NetDriverName);
	if (!Driver)
	{
		return nullptr;
	}

	const UReplicationSystem* ReplicationSystem = Driver->IsUsingIrisReplication() ? Driver->GetReplicationSystem() : nullptr;
	if (!ReplicationSystem)
	{
		RaiseError(FString::Printf(TEXT("Net driver %s doesn't replicate with Iris. ListNetDrivers reports bUsesIris for each driver."), *Driver->NetDriverName.ToString()));
	}
	return ReplicationSystem;
}

UNetDriver* UNetworkReplicationSubsystem::ResolveNetDriverOrRaiseError(UWorld* World, FName NetDriverName) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	FString Error;
	UNetDriver* Driver = ResolveNetDriver(World, NetDriverName, Error);
	if (!Driver)
	{
		RaiseError(Error);
	}
	return Driver;
}

const UNetworkMetricsDatabase* UNetworkReplicationSubsystem::ResolveReadableMetricsOrRaiseError(UWorld* World, FName NetDriverName, UNetDriver*& OutDriver) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	OutDriver = ResolveNetDriverOrRaiseError(World, NetDriverName);
	if (!OutDriver)
	{
		return nullptr;
	}

#if !UE_SUPPORT_PARALLEL_IRIS
	// A replay driver can process its listeners and update its metrics on another thread (client replay recording with
	// demo.ClientRecordAsyncEndOfFrame), and the database only locks when UE_SUPPORT_PARALLEL_IRIS is set.
	if (OutDriver->IsA<UDemoNetDriver>())
	{
		RaiseError(FString::Printf(TEXT("Net driver %s is a replay driver, which can update its metrics off the game thread, so they can't be read safely in this build."),
			*OutDriver->NetDriverName.ToString()));
		return nullptr;
	}
#endif

	const UNetworkMetricsDatabase* Database = OutDriver->GetMetrics();
	if (!Database)
	{
		RaiseError(FString::Printf(TEXT("Net driver %s has no metrics database."), *OutDriver->NetDriverName.ToString()));
	}
	return Database;
}

UNetDriver* UNetworkReplicationSubsystem::ResolveNetDriver(UWorld* World, FName NetDriverName, FString& OutError) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	const FName DriverName = NetDriverName.IsNone() ? FName(NAME_GameNetDriver) : NetDriverName;

	if (!GEngine)
	{
		OutError = TEXT("There's no engine.");
		return nullptr;
	}

	if (!IsValid(World))
	{
		OutError = TEXT("The world is null or is being destroyed. ListNetDrivers lists the worlds with net drivers.");
		return nullptr;
	}

	// Never GEngine->FindNamedNetDriver: outside the editor it checks that the world has a context.
	const FWorldContext* Context = GEngine->GetWorldContextFromWorld(World);
	if (!Context)
	{
		OutError = FString::Printf(TEXT("World %s has no engine world context, so it has no net drivers."), *World->GetPathName());
		return nullptr;
	}

	for (const FNamedNetDriver& NamedDriver : Context->ActiveNetDrivers)
	{
		UNetDriver* Driver = NamedDriver.NetDriver;
		if (IsValid(Driver) && Driver->NetDriverName == DriverName)
		{
			return Driver;
		}
	}

	OutError = FString::Printf(TEXT("World %s has no active net driver named %s. ListNetDrivers lists the active drivers."),
		*World->GetPathName(), *DriverName.ToString());
	return nullptr;
}

bool UNetworkReplicationSubsystem::ValidateRequest(UNetDriver& Driver, TArray<FNetworkMetricConfig>& InOutRows, ERequestListenerClasses ListenerClasses, FString& OutError) const
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	const FString DriverName = Driver.NetDriverName.ToString();

	if (Driver.IsA<UDemoNetDriver>())
	{
		OutError = FString::Printf(TEXT("Net driver %s is a replay driver, which can be read but doesn't accept listeners or sampling."), *DriverName);
		return false;
	}

	if (!Driver.CanAddNetworkMetricsListeners())
	{
		OutError = FString::Printf(TEXT("Net driver %s is shutting down."), *DriverName);
		return false;
	}

	// CanAddNetworkMetricsListeners() checked that there's a database.
	const UNetworkMetricsDatabase* Database = Driver.GetMetrics();

	if (InOutRows.IsEmpty())
	{
		OutError = TEXT("No config rows were given.");
		return false;
	}

	const UEnum* EnableModeEnum = StaticEnum<ENetworkMetricEnableMode>();
	const UE::Net::ENetworkMetricEnableModeFlags DriverModes = Driver.GetRuntimeNetworkMetricEnableModes();

	struct FClassNames
	{
		TSet<FName> MetricNames;
		TSet<FName> MutatorNames;
	};
	TMap<const UClass*, FClassNames> NamesByClass;

	for (int32 RowIndex = 0; RowIndex < InOutRows.Num(); ++RowIndex)
	{
		FNetworkMetricConfig& Row = InOutRows[RowIndex];

		if (Row.MetricName.IsNone() && !Row.Mutator.IsValid())
		{
			OutError = FString::Printf(TEXT("%s is empty: give a MetricName, a Mutator or both."), *DescribeRow(RowIndex, Row));
			return false;
		}

		if (!EnableModeEnum->IsValidEnumValue(static_cast<int64>(Row.EnableMode)))
		{
			OutError = FString::Printf(TEXT("%s has an invalid EnableMode %d."), *DescribeRow(RowIndex, Row), static_cast<int32>(Row.EnableMode));
			return false;
		}

		if (!UE::Net::HasNetworkMetricEnableMode(DriverModes, Row.EnableMode))
		{
			OutError = FString::Printf(TEXT("%s has EnableMode %s, which excludes net driver %s."), *DescribeRow(RowIndex, Row),
				*EnableModeEnum->GetNameStringByValue(static_cast<int64>(Row.EnableMode)), *DriverName);
			return false;
		}

		const UClass* ListenerClass = Row.Class.Get();
		if (ListenerClasses == ERequestListenerClasses::Sampling)
		{
			// Built by SampleMetrics, never by the caller.
			check(ListenerClass == UE::Net::Private::UNetworkMetricsSamplingListener::StaticClass());
		}
		else if (ListenerClass == nullptr || !ListenerClass->IsChildOf<UNetworkMetricsBaseListener>() || ListenerClass->HasAnyClassFlags(CLASS_Abstract))
		{
			OutError = FString::Printf(TEXT("%s needs a loaded, concrete metrics listener class, such as /Script/Engine.NetworkMetricsLog."), *DescribeRow(RowIndex, Row));
			return false;
		}
		else if (ListenerClass->IsChildOf<UNetworkMetricsStats>() || ListenerClass->IsChildOf<UE::Net::Private::UNetworkMetricsSamplingListener>())
		{
			OutError = FString::Printf(TEXT("%s uses %s, which can't be added at runtime."), *DescribeRow(RowIndex, Row), *ListenerClass->GetName());
			return false;
		}

		FClassNames& ClassNames = NamesByClass.FindOrAdd(ListenerClass);

		if (!Row.MetricName.IsNone())
		{
			if (!Database->Contains(Row.MetricName))
			{
				OutError = FString::Printf(TEXT("%s names unknown metric %s. ListMetrics lists the metrics a driver has."), *DescribeRow(RowIndex, Row),
					*Row.MetricName.ToString());
				return false;
			}

			if (ClassNames.MutatorNames.Contains(Row.MetricName))
			{
				OutError = FString::Printf(TEXT("%s: metric %s has the same name as a mutator for the same listener. Set the mutator's NameOverride."),
					*DescribeRow(RowIndex, Row), *Row.MetricName.ToString());
				return false;
			}

			ClassNames.MetricNames.Add(Row.MetricName);
		}

		if (Row.Mutator.IsValid())
		{
			// Checked before any virtual is called on the mutator, and before GetPtr(), which ensures on a type mismatch.
			const UScriptStruct* MutatorType = Row.Mutator.GetScriptStruct();
			if (!IsConcreteMutatorType(MutatorType) || Row.Mutator.GetMemory() == nullptr)
			{
				OutError = FString::Printf(TEXT("%s: %s isn't a concrete mutator type. GetMetricsMutatorTemplates lists the mutator types."),
					*DescribeRow(RowIndex, Row), *GetNameSafe(MutatorType));
				return false;
			}

			// Reset so names cached from earlier use are regenerated from the current config. The rows are the caller's own copies.
			FNetworkMetricsMutator& Mutator = Row.Mutator.GetMutable();
			Mutator.Reset();

			for (const FName MutatorMetricName : Mutator.GetAllMetricNames())
			{
				if (!Database->Contains(MutatorMetricName))
				{
					OutError = FString::Printf(TEXT("%s: mutator %s reads unknown metric %s. ListMetrics lists the metrics a driver has."),
						*DescribeRow(RowIndex, Row), *MutatorType->GetName(), *MutatorMetricName.ToString());
					return false;
				}
			}

			const FName MutatorName = Mutator.GetName();
			if (ClassNames.MetricNames.Contains(MutatorName) || ClassNames.MutatorNames.Contains(MutatorName))
			{
				OutError = FString::Printf(TEXT("%s: mutator name %s is already used by a metric or mutator for the same listener. Set the mutator's NameOverride."),
					*DescribeRow(RowIndex, Row), *MutatorName.ToString());
				return false;
			}

			ClassNames.MutatorNames.Add(MutatorName);
		}
	}

	return true;
}

int32 UNetworkReplicationSubsystem::FindPendingSample(int32 SampleId) const
{
	return PendingSamples.IndexOfByPredicate([SampleId](const UE::Net::Private::FNetworkMetricsPendingSample& Sample)
	{
		return Sample.Id == SampleId;
	});
}

void UNetworkReplicationSubsystem::FinishSample(int32 SampleId, const FString& Error)
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	int32 SampleIndex = FindPendingSample(SampleId);
	if (SampleIndex == INDEX_NONE || PendingSamples[SampleIndex].bFinishing)
	{
		return;
	}

	PendingSamples[SampleIndex].bFinishing = true;

	const TStrongObjectPtr<UE::Net::Private::UNetworkMetricsSamplingListener> Listener(PendingSamples[SampleIndex].Listener.Get());
	const TStrongObjectPtr<UNetworkMetricsSampleAsyncResult> Result(PendingSamples[SampleIndex].Result.Get());

	// The listener's outer is the database, even once the driver is gone.
	UNetworkMetricsDatabase* Database = Listener ? Cast<UNetworkMetricsDatabase>(Listener->GetOuter()) : nullptr;

	FString FinalError = Error;
	FNetworkMetricsSampleResult Value;
	if (FinalError.IsEmpty() && !Listener)
	{
		FinalError = TEXT("The sample's listener was destroyed before the sample finished.");
	}

	if (FinalError.IsEmpty())
	{
		const UE::Net::Private::FNetworkMetricsPendingSample& Sample = PendingSamples[SampleIndex];
		const UWorld* World = Sample.World.Get();

		Value.NumFrames = Listener->GetNumFrames();
		Value.ElapsedSeconds = World ? World->GetRealTimeSeconds() - Sample.StartTimeSeconds : 0.0;

		if (Value.NumFrames == 0)
		{
			FinalError = TEXT("The net driver processed no frames during the sample, so there's nothing to report.");
		}
		else if (Database == nullptr)
		{
			FinalError = TEXT("The net driver's metrics database is gone.");
		}
		else
		{
			Value.Metrics.Reserve(Sample.MetricNames.Num());
			for (const FName MetricName : Sample.MetricNames)
			{
				// The values the listener was reported, since some drivers reset per-frame counters after their flush.
				if (const TOptional<UE::Net::FNetworkMetricValueVariant> MetricValue = Listener->GetLastReportedValue(MetricName))
				{
					Value.Metrics.Add(MakeMetricValue(MetricName, *MetricValue));
				}
				else
				{
					FinalError = FString::Printf(TEXT("Metric %s wasn't reported on the window's last frame."), *MetricName.ToString());
					break;
				}
			}

			const TArray<TInstancedStruct<FNetworkMetricsMutator>>& Mutators = Listener->GetMutators();
			Value.Mutators.Reserve(Mutators.Num());
			for (const TInstancedStruct<FNetworkMetricsMutator>& Mutator : Mutators)
			{
				Value.Mutators.Add(MakeMetricValue(Mutator.Get().GetName(), Mutator.Get().GetValue()));
			}

			Value.NumStatPeriodUpdatesInWindow = static_cast<int32>(GetNumStatPeriodUpdates(Database) - Sample.StartNumStatPeriodUpdates);
		}
	}

	if (Database)
	{
		// Releases the listener, and with it the driver's stats collection if it was the last runtime listener.
		Database->UnregisterListener(Listener.Get());
	}

	// Mutator functions are game code, so look the sample up again rather than trust the index.
	SampleIndex = FindPendingSample(SampleId);
	if (SampleIndex != INDEX_NONE)
	{
		PendingSamples.RemoveAt(SampleIndex);
	}
	UpdatePendingSampleBindings();

	if (Result)
	{
		// Broadcasts synchronously, so callbacks may start or finish other samples.
		if (FinalError.IsEmpty())
		{
			Result->SetValue(Value);
		}
		else
		{
			Result->SetError(FinalError);
		}
	}
}

void UNetworkReplicationSubsystem::UpdatePendingSampleBindings()
{
	if (!PendingSamples.IsEmpty())
	{
		if (!WorldTickEndHandle.IsValid())
		{
			WorldTickEndHandle = FWorldDelegates::OnWorldTickEnd.AddUObject(this, &UNetworkReplicationSubsystem::HandleWorldTickEnd);
		}
		if (!CoreTickerHandle.IsValid())
		{
			CoreTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UNetworkReplicationSubsystem::HandleCoreTick));
		}
	}
	else
	{
		UnbindPendingSampleTicks();
	}
}

void UNetworkReplicationSubsystem::UnbindPendingSampleTicks()
{
	if (WorldTickEndHandle.IsValid())
	{
		FWorldDelegates::OnWorldTickEnd.Remove(WorldTickEndHandle);
		WorldTickEndHandle.Reset();
	}
	if (CoreTickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(CoreTickerHandle);
		CoreTickerHandle.Reset();
	}
}

void UNetworkReplicationSubsystem::BindWorldDelegates()
{
	if (!WorldCleanupHandle.IsValid())
	{
		WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(this, &UNetworkReplicationSubsystem::HandleWorldCleanup);
	}
}

UE::Net::Private::FNetworkMetricsPendingSample* UNetworkReplicationSubsystem::FinishSampleIfEnded(int32 SampleId)
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	const int32 SampleIndex = FindPendingSample(SampleId);
	if (SampleIndex == INDEX_NONE || PendingSamples[SampleIndex].bFinishing)
	{
		return nullptr;
	}

	UE::Net::Private::FNetworkMetricsPendingSample& Sample = PendingSamples[SampleIndex];
	const UWorld* World = Sample.World.Get();
	UNetDriver* Driver = Sample.NetDriver.Get();
	const UNetworkMetricsDatabase* Database = Driver ? Driver->GetMetrics().Get() : nullptr;

	// A paused beacon clears its driver's world but stays active, so only a different world counts as a moved driver.
	const UWorld* DriverWorld = Driver ? Driver->GetWorld() : nullptr;
	if (Driver == nullptr || !IsActiveNetDriver(World, Driver) || (DriverWorld != nullptr && DriverWorld != World))
	{
		FinishSample(SampleId, TEXT("The net driver shut down or was replaced before the sample finished."));
		return nullptr;
	}

	if (Database == nullptr || !Database->IsListenerOwned(Sample.Listener))
	{
		FinishSample(SampleId, TEXT("The sample's listener was unregistered, or the metrics database was reset, before the sample finished."));
		return nullptr;
	}

	if (Sample.Result == nullptr || Sample.Result->IsCanceled())
	{
		FinishSample(SampleId, UE::AsyncFunctionResult::CancelError);
		return nullptr;
	}

	return &Sample;
}

TArray<int32> UNetworkReplicationSubsystem::GetPendingSampleIds() const
{
	TArray<int32> SampleIds;
	SampleIds.Reserve(PendingSamples.Num());
	for (const UE::Net::Private::FNetworkMetricsPendingSample& Sample : PendingSamples)
	{
		SampleIds.Add(Sample.Id);
	}
	return SampleIds;
}

TArray<int32> UNetworkReplicationSubsystem::GetPendingSampleIdsInWorld(const UWorld* World) const
{
	TArray<int32> SampleIds;
	for (const UE::Net::Private::FNetworkMetricsPendingSample& Sample : PendingSamples)
	{
		if (Sample.World.Get() == World)
		{
			SampleIds.Add(Sample.Id);
		}
	}
	return SampleIds;
}

void UNetworkReplicationSubsystem::HandleWorldTickEnd(UWorld* World, ELevelTick TickType, float DeltaSeconds)
{
	using namespace UE::Net::Private::NetworkReplicationSubsystem;

	// Samples started by a completion callback during this batch wait for the next tick.
	for (const int32 SampleId : GetPendingSampleIdsInWorld(World))
	{
		// Also skips samples an earlier completion callback finished.
		UE::Net::Private::FNetworkMetricsPendingSample* Sample = FinishSampleIfEnded(SampleId);
		if (Sample == nullptr)
		{
			continue;
		}

		if (!Sample->bWindowStarted)
		{
			// FinishSampleIfEnded just checked that the driver is alive.
			UNetDriver* Driver = Sample->NetDriver.Get();
			const int64 NumStatPeriodUpdates = GetNumStatPeriodUpdates(Driver->GetMetrics());

			if (Sample->bAwaitingStatPeriodUpdate)
			{
				// The driver updates its stats in TickFlush, before this tick end, so an update this tick is already seen here.
				if (NumStatPeriodUpdates == Sample->RequestNumStatPeriodUpdates)
				{
					const double TimeoutSeconds = Driver->StatPeriod + StatPeriodUpdateTimeoutMarginSeconds;
					if (FPlatformTime::Seconds() - Sample->RequestPlatformSeconds > TimeoutSeconds)
					{
						FinishSample(SampleId, FString::Printf(TEXT("Net driver %s didn't update its StatPeriod metrics within %.1f s of the request, so the sample couldn't start."),
							*Driver->NetDriverName.ToString(), TimeoutSeconds));
					}
					continue;
				}
				Sample->bAwaitingStatPeriodUpdate = false;
			}

			// The world's clock only advances once per tick, so part of the first tick after the request, possibly all of it, comes
			// from before the request. The window starts at that tick's end instead, with the frames and metrics measured from there.
			Sample->Listener->RestartWindow();
			Sample->StartTimeSeconds = World->GetRealTimeSeconds();
			Sample->StartNumStatPeriodUpdates = NumStatPeriodUpdates;
			Sample->bWindowStarted = true;
		}
		else if (World->GetRealTimeSeconds() - Sample->StartTimeSeconds >= Sample->DurationSeconds)
		{
			FinishSample(SampleId, FString());
		}
	}
}

bool UNetworkReplicationSubsystem::HandleCoreTick(float DeltaSeconds)
{
	// Ends samples whose world has stopped ticking. Only the world's own tick end completes a window, since its clock measures it.
	for (const int32 SampleId : GetPendingSampleIds())
	{
		FinishSampleIfEnded(SampleId);
	}

	return true;
}

void UNetworkReplicationSubsystem::HandleWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	for (const int32 SampleId : GetPendingSampleIdsInWorld(World))
	{
		FinishSample(SampleId, TEXT("The world was cleaned up before the sample finished."));
	}
}

