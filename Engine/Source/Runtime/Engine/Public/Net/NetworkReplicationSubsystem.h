// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Delegates/IDelegateInstance.h"
#include "Engine/EngineTypes.h"
#include "Engine/NetDriver.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Misc/Variant.h"
#include "Net/NetworkMetricsConfig.h"
#include "Net/NetworkMetricsDatabase.h"
#include "StructUtils/InstancedStruct.h"
#include "Subsystems/EngineSubsystem.h"
#include "Templates/SubclassOf.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "ToolsetCore/ToolsetRegistration.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "NetworkReplicationSubsystem.generated.h"

#define UE_API ENGINE_API

class AActor;
class APlayerController;
class UNetworkMetricsSampleAsyncResult;
class UReplicationSystem;
class UWorld;
struct FNetworkMetricsMutator;

namespace UE::Net::Private::NetworkReplicationSubsystemTests
{
	struct FSubsystemTestAccessor;
}

/** A net driver in the current session. This is only a snapshot of the info at the time it was requested. */
USTRUCT(MinimalAPI)
struct FNetDriverInfo
{
	GENERATED_BODY()

	/** World of the engine world context that holds the driver. Null while the context has no world, such as for a pending connection's driver at startup. */
	UPROPERTY(meta = (PythonReadOnly))
	TWeakObjectPtr<UWorld> World;

	/** Name the driver was created with, e.g. GameNetDriver. */
	UPROPERTY(meta = (PythonReadOnly))
	FName NetDriverName;

	/** Net driver definition the driver was created from. */
	UPROPERTY(meta = (PythonReadOnly))
	FName NetDriverDefinition;

	/** Type of the world, e.g. PIE or Game. */
	UPROPERTY(meta = (PythonReadOnly))
	TEnumAsByte<EWorldType::Type> WorldType = EWorldType::None;

	/** PIE instance of the world context, or INDEX_NONE outside PIE. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 PIEInstance = INDEX_NONE;

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsServer = false;

	/** Whether the driver replicates with Iris. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bUsesIris = false;

	/**
	 * Replay (demo) drivers don't accept runtime listeners or sampling. They can process listeners and update metrics
	 * off the game thread (client replay recording with demo.ClientRecordAsyncEndOfFrame), and UNetworkMetricsDatabase only locks in
	 * builds with UE_SUPPORT_PARALLEL_IRIS, so their metrics and listeners can only be read in those builds.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsReplayDriver = false;

	/** Client connections on a server, 1 or 0 on a client depending on whether it has a server connection. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumConnections = 0;

	/** Whether the metrics updated every StatPeriod (InRate, OutRate, Ping, ...) are being collected, from any source. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bCollectingNetStats = false;

	/**
	 * Whether this driver updates the StatPeriod metrics at all (only GameNetDriver does by default). Says nothing about whether
	 * they're being collected; see bCollectingNetStats.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bUpdatesStatPeriodMetrics = false;
};

/** The value of a metric or a mutator. */
USTRUCT(MinimalAPI)
struct FNetworkMetricValue
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName Name;

	/**
	 * Int64 or Float, matching the metric's type in the metrics database. In Python, read it with value.get_value().
	 * Over MCP an Int64 is written as an exact JSON integer, but a client that parses JSON numbers as doubles reads values above 2^53 inexactly.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FVariant Value;
};

/** What SampleMetrics measured over its window. */
USTRUCT(MinimalAPI)
struct FNetworkMetricsSampleResult
{
	GENERATED_BODY()

	/** The requested metrics' values on the window's last frame, in the requested order. These are readings, not aggregates. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNetworkMetricValue> Metrics;

	/** One value per requested mutator, in the requested order, named by the mutator and aggregated over the whole window. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNetworkMetricValue> Mutators;

	/** The window's actual length on the world's real-time clock. */
	UPROPERTY(meta = (PythonReadOnly))
	double ElapsedSeconds = 0.0;

	/** Number of frames the driver processed metrics on during the window. Fewer than expected means the driver stopped processing them for a while. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumFrames = 0;

	/** How many times the StatPeriod metrics (InRate, Ping, ...) were updated during the window. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumStatPeriodUpdatesInWindow = 0;
};

/** A metrics listener registered with a driver's metrics database. */
USTRUCT(MinimalAPI)
struct FNetworkMetricsListenerInfo
{
	GENERATED_BODY()

	/** The listener. RemoveMetricsListener takes it to remove a runtime listener. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UNetworkMetricsBaseListener> Listener;

	UPROPERTY(meta = (PythonReadOnly))
	TSubclassOf<UNetworkMetricsBaseListener> Class;

	/** Seconds between the listener's reports. 0 reports every frame. */
	UPROPERTY(meta = (PythonReadOnly))
	double IntervalSeconds = 0.0;

	/** Whether the listener was added at runtime, for example by AddMetricsListeners, and so can be removed. Ini and Stats listeners can't. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsRuntime = false;

	/** The listener's metrics, then its mutators, one config per metric or mutator. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNetworkMetricConfig> Configs;
};

/** The network profiler's state. This is only a snapshot of the info at the time it was requested. */
USTRUCT(MinimalAPI)
struct FNetworkProfilerState
{
	GENERATED_BODY()

	/** Whether this build has the network profiler. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsAvailable = false;

	/** Whether NETPROFILE tracking is on or requested. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsTrackingEnabled = false;

	/** Absolute path of the .nprof file being written, or empty when none is open. */
	UPROPERTY(meta = (PythonReadOnly))
	FString SessionFileName;
};

/** A connection of a net driver. This is only a snapshot of the info at the time it was requested. */
USTRUCT(MinimalAPI)
struct FNetConnectionInfo
{
	GENERATED_BODY()

	/** Id of the connection within its driver, as printed by net.PrintNetConnections. A child connection has its parent's id. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 ConnectionId = 0;

	/** Whether this is a child connection, such as a split screen player. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsChildConnection = false;

	/** Whether this is a client's connection to its server. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsServerConnection = false;

	/** Closed, Pending or Open. Invalid for any other state. */
	UPROPERTY(meta = (PythonReadOnly))
	FString State;

	/** Remote address with port, empty for connection types without one. */
	UPROPERTY(meta = (PythonReadOnly))
	FString RemoteAddress;

	UPROPERTY(meta = (PythonReadOnly))
	TWeakObjectPtr<AActor> ViewTarget;

	UPROPERTY(meta = (PythonReadOnly))
	TWeakObjectPtr<APlayerController> PlayerController;

	UPROPERTY(meta = (PythonReadOnly))
	FString PlayerId;

	/** Same text as FullDescription in net.PrintNetConnections. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Description;
};

/** An object replicated by an Iris replication system. This is only a snapshot of the info at the time it was requested. */
USTRUCT(MinimalAPI)
struct FReplicatedObjectInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FString NetRefHandle;

	/** Null when the instance is gone. */
	UPROPERTY(meta = (PythonReadOnly))
	TWeakObjectPtr<UObject> Object;

	/** Name of the replication protocol, normally that of the class. */
	UPROPERTY(meta = (PythonReadOnly))
	FString ProtocolName;

	/** NetRefHandle of the root object owning this object, empty for a root object. */
	UPROPERTY(meta = (PythonReadOnly))
	FString RootObjectNetRefHandle;

	/** All subobjects of a root object, direct children of a subobject. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumSubObjects = 0;

	/** Filter status for the connection the list was requested for, same text as Net.Iris.PrintRelevantObjectsToConnection WithFilter. Empty unless requested. */
	UPROPERTY(meta = (PythonReadOnly))
	FString FilterInfo;
};

/** State of a replicated object for one connection. */
USTRUCT(MinimalAPI)
struct FReplicatedObjectConnectionInfo
{
	GENERATED_BODY()

	/** Connection id, as in FNetConnectionInfo. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 ConnectionId = 0;

	/** Whether the object is in scope for the connection after filtering. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsRelevant = false;

	/** Same value as the Priority of the Prioritizer line of Net.Iris.PrintNetInfoOfObject. For a subobject it's the priority of its root object. */
	UPROPERTY(meta = (PythonReadOnly))
	float Priority = 0.0f;

	/** Same text as the ReplicationWriter line of Net.Iris.PrintNetInfoOfObject. */
	UPROPERTY(meta = (PythonReadOnly))
	FString ReplicationWriterInfo;

	/** Same text as the FilterInfo line of Net.Iris.PrintNetInfoOfObject. For a subobject it's the filter status of its root object. */
	UPROPERTY(meta = (PythonReadOnly))
	FString FilterInfo;
};

/** Replication state of one object in an Iris replication system. This is only a snapshot of the info at the time it was requested. */
USTRUCT(MinimalAPI)
struct FReplicatedObjectNetInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FReplicatedObjectInfo Object;

	/** Whether the object has a world location, which spatial filtering and prioritization need. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bHasWorldLocation = false;

	UPROPERTY(meta = (PythonReadOnly))
	FVector WorldLocation = FVector::ZeroVector;

	UPROPERTY(meta = (PythonReadOnly))
	float NetCullDistance = 0.0f;

	/** One entry per connection of a server driver, empty on a client. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FReplicatedObjectConnectionInfo> Connections;
};

namespace UE::Net::Private
{

/**
 * Implementation detail of SampleMetrics; not for direct use.
 * The listener behind one SampleMetrics call. The database processes its mutators every frame, and they're only reset when the
 * window starts, so they aggregate over the whole window. Its interval is 0, so Report() runs on every frame the driver processes metrics on.
 */
UCLASS(MinimalAPI, Transient)
class UNetworkMetricsSamplingListener : public UNetworkMetricsBaseListener
{
	GENERATED_BODY()

public:
	virtual void Report(const UE::Net::FNetworkMetricSnapshot& Snapshot) override
	{
		++NumFrames;

		// Read during the driver's flush, before any driver resets its per-frame counters.
		LastSnapshot = Snapshot;
	}

	/** A metric's value on the last frame the listener was reported to, or unset if it hasn't been reported that metric. */
	TOptional<UE::Net::FNetworkMetricValueVariant> GetLastReportedValue(FName MetricName) const
	{
		if (const UE::Net::FNetworkMetric<int64>* IntMetric = LastSnapshot.MetricInts.FindByPredicate([MetricName](const UE::Net::FNetworkMetric<int64>& Metric) { return Metric.Name == MetricName; }))
		{
			return UE::Net::FNetworkMetricValueVariant(TInPlaceType<int64>(), IntMetric->Value);
		}

		if (const UE::Net::FNetworkMetric<float>* FloatMetric = LastSnapshot.MetricFloats.FindByPredicate([MetricName](const UE::Net::FNetworkMetric<float>& Metric) { return Metric.Name == MetricName; }))
		{
			return UE::Net::FNetworkMetricValueVariant(TInPlaceType<float>(), FloatMetric->Value);
		}

		return {};
	}

	int32 GetNumFrames() const
	{
		return NumFrames;
	}

	/** Clears the frames and mutator values measured so far, when the sample's window starts. */
	void RestartWindow()
	{
		NumFrames = 0;
		LastSnapshot.Reset();
		ResetMutators();
	}

private:
	int32 NumFrames = 0;

	UE::Net::FNetworkMetricSnapshot LastSnapshot;
};

/** Implementation detail of SampleMetrics; not for direct use. A SampleMetrics call that hasn't finished. */
USTRUCT()
struct FNetworkMetricsPendingSample
{
	GENERATED_BODY()

	int32 Id = 0;

	/** Compared by object, so a replacement driver with the same name can't make the sample look valid. */
	TWeakObjectPtr<UNetDriver> NetDriver;

	TWeakObjectPtr<UWorld> World;

	/** Held strongly, so its mutators can still be read after the database releases it. */
	UPROPERTY()
	TObjectPtr<UNetworkMetricsSamplingListener> Listener;

	UPROPERTY()
	TObjectPtr<UNetworkMetricsSampleAsyncResult> Result;

	TArray<FName> MetricNames;

	double StartTimeSeconds = 0.0;

	/**
	 * Set at the tick end where the window starts: the first tick end of the sample's world after the request, or, while
	 * bAwaitingStatPeriodUpdate, the first one after the driver next updates its StatPeriod metrics.
	 */
	bool bWindowStarted = false;

	/**
	 * Set at the request if the driver's stored StatPeriod metrics (InRate, Ping, ...) were stale or initial zeros, because it hadn't
	 * updated them since stats collection last started (UNetDriver::HasNetStatsUpdatedSinceCollectionStarted). The window then waits
	 * for the next update, so the mutators never aggregate the stale values.
	 */
	bool bAwaitingStatPeriodUpdate = false;

	/** NumStatPeriodUpdates at the request, so the update the window waits for can be detected. */
	int64 RequestNumStatPeriodUpdates = 0;

	/** FPlatformTime::Seconds() at the request. The driver's StatPeriod runs on that clock, not the world's. */
	double RequestPlatformSeconds = 0.0;

	double DurationSeconds = 0.0;
	int64 StartNumStatPeriodUpdates = 0;

	/** Set by FinishSample, so a completion callback that re-enters can't finish it twice. */
	bool bFinishing = false;
};

} // namespace UE::Net::Private

/**
 * Networking tools also exposed to script and AI: lists net drivers and their connections, reads and samples their network metrics,
 * adds and removes metrics listeners, and reads the Iris replication state of objects, from Python and MCP.
 *
 * Created by default only in editor builds. In cooked games and dedicated servers it's off unless net.ReplicationSubsystem.Enabled=1.
 * Set it under [ConsoleVariables] in the project's DefaultEngine.ini to keep it on for a project that tests networking in cooked
 * builds, or launch with -dpcvars=net.ReplicationSubsystem.Enabled=1 for one run with no recook. Never available in Shipping builds.
 *
 * Metrics access:
 * Start with ListNetDrivers, then pass a driver's World and NetDriverName to the other tools. Read current values with GetMetrics, or
 * aggregate them over a time window with SampleMetrics. The StatPeriod metrics (InRate, Ping, ...) only update while stats are
 * collected on the driver, which a SampleMetrics call or a listener from AddMetricsListeners turns on while it runs.
 */
UCLASS(MinimalAPI)
class UNetworkReplicationSubsystem : public UEngineSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	// USubsystem
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// IToolsetProvider
	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}
	virtual UObject* ResolveToolDispatchTarget() const override;

	/**
	 * Lists every net driver in every engine world context, including beacon and replay drivers. A driver whose context has no world
	 * yet is listed with a null World, and the other functions can't use it until its world exists.
	 * In cooked builds these tools exist only with net.ReplicationSubsystem.Enabled=1; see the class comment.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "Networking")
	UE_API TArray<FNetDriverInfo> ListNetDrivers() const;

	/** Returns the network profiler's state. The profiler is process-wide, so this takes no world or driver. NETPROFILE starts and stops recording. */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "Networking")
	UE_API FNetworkProfilerState GetNetworkProfilerState() const;

	/**
	 * Lists every metric in a driver's metrics database with its latest stored value, sorted by name.
	 * A value can be an initial zero or left over from earlier collection: StatPeriod metrics only update while bCollectingNetStats
	 * is set, and the NumStatPeriodUpdates metric counts their updates.
	 * Commonly used metrics:
	 *   InPacketsPerFrame, OutPacketsPerFrame, InLostPacketsFoundPerFrame, OutLostPacketsFoundPerFrame: counts for the driver's last
	 *     frame, updated every frame. Off in builds without STATS (e.g. Test clients) unless bCollectingNetStats is set.
	 *   InRate, OutRate: bytes per second. InPackets, OutPackets: packets per second. Averaged over the last StatPeriod.
	 *   InPacketsLost, OutPacketsLost: loss over the last StatPeriod, as a truncated integer percentage.
	 *   Ping: milliseconds, on clients only.
	 *   StatPeriod metrics update once per StatPeriod (1 s by default), only while bCollectingNetStats is set, and only on drivers
	 *   with bUpdatesStatPeriodMetrics.
	 * @param World World from ListNetDrivers.
	 * @param NetDriverName Driver name from ListNetDrivers. None means GameNetDriver.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "Networking")
	UE_API TArray<FNetworkMetricValue> ListMetrics(UWorld* World, FName NetDriverName) const;

	/**
	 * Reads the latest stored values of some of a driver's metrics, in the requested order. Fails if any name is unknown.
	 * See ListMetrics for the common metrics' units and how often they update.
	 * @param World World from ListNetDrivers.
	 * @param NetDriverName Driver name from ListNetDrivers. None means GameNetDriver.
	 * @param MetricNames Metrics to read, from ListMetrics.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "Networking")
	UE_API TArray<FNetworkMetricValue> GetMetrics(UWorld* World, FName NetDriverName, const TArray<FName>& MetricNames) const;

	/**
	 * Returns one default instance of every loaded mutator type, sorted by type name, to copy and configure for AddMetricsListeners or
	 * SampleMetrics. Over MCP each one carries its _structType and every config field. Only loaded types are listed, and the
	 * abstract base type isn't.
	 * A mutator aggregates one or more metrics over the frames it's processed on (an average, a ratio, ...) and reports one value under
	 * its name. Copy a template, keeping its _structType, and edit its fields. Set NameOverride when two mutators' names collide.
	 * For packet loss, use InPacketLoss on the receiving driver and OutPacketLoss on the sending one.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "Networking")
	UE_API TArray<TInstancedStruct<FNetworkMetricsMutator>> GetMetricsMutatorTemplates() const;

	/**
	 * Adds metrics listeners to a driver, one per distinct listener class in Configs, each reporting every IntervalSeconds.
	 * Fails as a whole, adding nothing, if any row is invalid. Unlike ini config, a row whose EnableMode excludes this driver is an
	 * error rather than skipped. Stats are collected on the driver while it has runtime listeners.
	 * If the driver wasn't already collecting stats, its StatPeriod metrics (InRate, OutRate, Ping, ...) keep their stored value, an
	 * initial zero or one left over from earlier collection, until its first StatPeriod update, up to one StatPeriod (1 s by
	 * default) later. The listeners report that stale value until then, and their mutators aggregate it. The NumStatPeriodUpdates
	 * metric counts the updates.
	 * A NetworkMetricsLog listener prints at Log verbosity to the LogNetworkMetrics category, which defaults to Error, so it prints nothing
	 * until the category is raised, e.g. with Engine.LogSubsystem.SetVerbosity or the console command "Log LogNetworkMetrics Log".
	 * @param World World from ListNetDrivers.
	 * @param NetDriverName Driver name from ListNetDrivers. None means GameNetDriver.
	 * @param Configs Rows that each give a metric, a mutator or both, and a loaded, concrete listener class such as NetworkMetricsLog.
	 *        NetworkMetricsLog prints nothing until LogNetworkMetrics is raised to Log verbosity.
	 * @param IntervalSeconds Seconds between reports. 0 reports every frame.
	 * @return The new listeners, to pass to RemoveMetricsListener.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Write"), Category = "Networking")
	UE_API TArray<UNetworkMetricsBaseListener*> AddMetricsListeners(UWorld* World, FName NetDriverName, const TArray<FNetworkMetricConfig>& Configs, float IntervalSeconds);

	/**
	 * Removes a runtime listener, such as one added by AddMetricsListeners. Ini and Stats listeners, and sampling listeners, can't be removed.
	 * @param Listener Listener from AddMetricsListeners, or one ListMetricsListeners reports with bIsRuntime.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Write"), Category = "Networking")
	UE_API void RemoveMetricsListener(UNetworkMetricsBaseListener* Listener);

	/**
	 * Lists every listener registered with a driver's metrics database (ini, Stats and runtime listeners), except the listeners
	 * behind SampleMetrics calls.
	 * On a replay driver, mutator rows are left out, since its listeners can be processed off the game thread.
	 * @param World World from ListNetDrivers.
	 * @param NetDriverName Driver name from ListNetDrivers. None means GameNetDriver.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "Networking")
	UE_API TArray<FNetworkMetricsListenerInfo> ListMetricsListeners(UWorld* World, FName NetDriverName) const;

	/**
	 * Samples a driver's metrics for DurationSeconds of the world's real time, then completes with the metrics' final values and each
	 * mutator's value aggregated over the window. The window starts at the world's first tick end after the call, since the world's
	 * clock only advances once per tick. Concurrent samples don't affect each other. Stats are collected on the driver
	 * while it's sampled.
	 * The StatPeriod metrics (InRate, OutRate, Ping, ...) keep their stored value, an initial zero or one left over from earlier
	 * collection, until the driver's first StatPeriod update after collection starts. So on a driver with bUpdatesStatPeriodMetrics
	 * that hasn't updated them since collection last started, from any source, the window instead starts at the first tick end after
	 * the next update, which comes up to one StatPeriod (1 s by default) after the call. The call then takes that much longer than
	 * DurationSeconds, and ElapsedSeconds still measures only the window.
	 * Completes with an error if the driver shuts down or is replaced, the world is cleaned up, the call is cancelled over MCP, or the
	 * driver processed no frames. Cancelling a Python await doesn't stop the sample; it still runs to the end.
	 * Never returns null. Every failure is reported through the result.
	 * @param World World from ListNetDrivers.
	 * @param NetDriverName Driver name from ListNetDrivers. None means GameNetDriver.
	 * @param MetricNames Metrics to read at the end of the window, from ListMetrics.
	 * @param Mutators Mutators to aggregate over the window: copies of templates from GetMetricsMutatorTemplates, with their fields
	 *        edited. Each needs a name unique within the call; set NameOverride to tell two of the same type apart. For packet loss,
	 *        sample InPacketLoss on the receiving driver and OutPacketLoss on the sending one.
	 * @param DurationSeconds Length of the window.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Write"), Category = "Networking")
	UE_API UNetworkMetricsSampleAsyncResult* SampleMetrics(UWorld* World, FName NetDriverName, const TArray<FName>& MetricNames,
		const TArray<TInstancedStruct<FNetworkMetricsMutator>>& Mutators, float DurationSeconds);

	/**
	 * Lists a driver's connections: the client connections and their children on a server, the server connection on a client.
	 * @param World World from ListNetDrivers.
	 * @param NetDriverName Driver name from ListNetDrivers. None means GameNetDriver.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "Networking")
	UE_API TArray<FNetConnectionInfo> ListNetConnections(UWorld* World, FName NetDriverName) const;

	/**
	 * Lists the root objects registered for replication on a driver that replicates with Iris (bUsesIris), regardless of filtering.
	 * Fails while the driver's replication system runs its send update.
	 * @param World World from ListNetDrivers.
	 * @param NetDriverName Driver name from ListNetDrivers. None means GameNetDriver.
	 * @param NameFilter Case-insensitive substring of the object or protocol name. Empty lists every root object, which can be tens of thousands.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "Networking")
	UE_API TArray<FReplicatedObjectInfo> ListReplicatedRootObjects(UWorld* World, FName NetDriverName, const FString& NameFilter = TEXT("")) const;

	/**
	 * Lists the root objects relevant to one connection of a server driver that replicates with Iris.
	 * Fails while the driver's replication system runs its send update, and for a connection that hasn't been through a filtering update yet.
	 * @param World World from ListNetDrivers.
	 * @param NetDriverName Driver name from ListNetDrivers. None means GameNetDriver.
	 * @param ConnectionId Connection id from ListNetConnections.
	 * @param NameFilter Case-insensitive substring of the object or protocol name. Empty lists every relevant root object.
	 * @param bIncludeFilterInfo Fills FilterInfo of each object, which costs a filter query per object.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "Networking")
	UE_API TArray<FReplicatedObjectInfo> ListRelevantRootObjects(UWorld* World, FName NetDriverName, int32 ConnectionId,
		const FString& NameFilter = TEXT(""), bool bIncludeFilterInfo = false) const;

	/**
	 * Returns the replication state of one root object or subobject on a driver that replicates with Iris, with its relevancy, priority,
	 * writer and filter status for every connection on a server. Fails if the object isn't replicated by the driver, and while the
	 * driver's replication system runs its send update.
	 * @param World World from ListNetDrivers.
	 * @param NetDriverName Driver name from ListNetDrivers. None means GameNetDriver.
	 * @param Object Replicated actor, component or subobject in World.
	 */
	UFUNCTION(meta = (PythonCallable, AIRuntimeCallable, AIAccessMode = "Read"), Category = "Networking")
	UE_API FReplicatedObjectNetInfo GetReplicatedObjectNetInfo(UWorld* World, FName NetDriverName, UObject* Object) const;

private:
	friend struct UE::Net::Private::NetworkReplicationSubsystemTests::FSubsystemTestAccessor;

	/** Which listener classes a request's rows may use. */
	enum class ERequestListenerClasses : uint8
	{
		/** Concrete listener classes other than Stats and sampling listeners, for AddMetricsListeners. */
		Runtime,
		/** Only UE::Net::Private::UNetworkMetricsSamplingListener, for SampleMetrics. */
		Sampling,
	};

	/** Finds an active driver by world and name, or sets OutError and returns null. */
	UNetDriver* ResolveNetDriver(UWorld* World, FName NetDriverName, FString& OutError) const;

	/** ResolveNetDriver for the synchronous tools: raises a script error and returns null if there's no such driver. */
	UNetDriver* ResolveNetDriverOrRaiseError(UWorld* World, FName NetDriverName) const;

	/**
	 * For the read tools: resolves the driver and returns its metrics database, or raises a script error and returns null if there's
	 * no such driver, its metrics can't be read safely, or it has no database. OutDriver is set whenever the driver resolves.
	 */
	const UNetworkMetricsDatabase* ResolveReadableMetricsOrRaiseError(UWorld* World, FName NetDriverName, UNetDriver*& OutDriver) const;

	/** Resolves the driver and returns its Iris replication system, or raises a script error and returns null if there's no such driver or it doesn't replicate with Iris. */
	const UReplicationSystem* ResolveReplicationSystemOrRaiseError(UWorld* World, FName NetDriverName) const;

	/**
	 * Checks that a request's rows can be added to the driver, before anything is allocated, and resets each row's mutator so names
	 * cached from earlier use are regenerated. The rows must be the caller's own copies. Sets OutError and returns false on the first problem.
	 */
	bool ValidateRequest(UNetDriver& Driver, TArray<FNetworkMetricConfig>& InOutRows, ERequestListenerClasses ListenerClasses, FString& OutError) const;

	/** Returns the index of a pending sample, or INDEX_NONE. */
	int32 FindPendingSample(int32 SampleId) const;

	/** The IDs of every pending sample, in the order they were requested. Taken before callbacks that may start or finish samples. */
	TArray<int32> GetPendingSampleIds() const;

	/** The IDs of World's pending samples, in the order they were requested. */
	TArray<int32> GetPendingSampleIdsInWorld(const UWorld* World) const;

	/** Ends a sample: reads its result if Error is empty, unregisters its listener and completes its result. Does nothing if it's already ending. */
	void FinishSample(int32 SampleId, const FString& Error);

	/** Binds OnWorldTickEnd and the core ticker while any sample is pending, and unbinds them otherwise. */
	void UpdatePendingSampleBindings();

	/** Unbinds OnWorldTickEnd and the core ticker, if they're bound. */
	void UnbindPendingSampleTicks();

	/** Binds OnWorldCleanup if it isn't already. */
	void BindWorldDelegates();

	/**
	 * Finishes a sample with an error if its driver shut down or was replaced, its listener was unregistered, or it was cancelled.
	 * Returns the sample if it's still running, or null if it has ended, now or before. The pointer is invalidated when PendingSamples changes.
	 */
	UE::Net::Private::FNetworkMetricsPendingSample* FinishSampleIfEnded(int32 SampleId);

	/** Finishes the ticking world's samples that are due or have ended. */
	void HandleWorldTickEnd(UWorld* World, ELevelTick TickType, float DeltaSeconds);

	/** Finishes samples that have ended, every engine frame, so they finish even while their world isn't ticking. */
	bool HandleCoreTick(float DeltaSeconds);

	/** Finishes the world's samples with an error. SampleMetrics refuses new ones while the world is being cleaned up. */
	void HandleWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);

	UPROPERTY()
	TArray<UE::Net::Private::FNetworkMetricsPendingSample> PendingSamples;

	int32 NextSampleId = 1;

	FDelegateHandle WorldTickEndHandle;
	FDelegateHandle WorldCleanupHandle;
	FTSTicker::FDelegateHandle CoreTickerHandle;

	/** Set by Deinitialize. New samples are refused from then on. */
	bool bTearingDown = false;

	TOptional<UE::Toolset::FToolsetRegistration> ToolsetRegistration;
};

#undef UE_API
