// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Iris/IrisConfig.h"
#include "Misc/Optional.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Misc/TVariant.h"
#include "NetworkMetricsDatabase.generated.h"

#define UE_API ENGINE_API

struct FNetworkMetricConfig;
struct FNetworkMetricsMutator;

template<typename BaseStructT>
struct [[nodiscard]] TInstancedStruct;

namespace UE::Net
{

enum class ENetworkMetricEnableModeFlags : uint32;

/** The value of a metric or a mutator. */
using FNetworkMetricValueVariant = TVariant<float, int64>;

template<class MetricType>
struct FNetworkMetric
{
	FName Name;
	MetricType Value;
};

struct FNetworkMetricSnapshot
{
	TArray<FNetworkMetric<int64>> MetricInts;
	TArray<FNetworkMetric<float>> MetricFloats;

	void Reset()
	{
		MetricInts.Reset();
		MetricFloats.Reset();
	}
};

} // namespace UE::Net

UCLASS(MinimalAPI)
class UNetworkMetricsDatabase : public UObject
{
	GENERATED_BODY()

public:
	/* Add a floating point metric. */
	UE_API void CreateFloat(const FName MetricName, float DefaultValue);
	/* Add an integer metric. */
	UE_API void CreateInt(const FName MetricName, int64 DefaultValue);
	/* Set the value of an existing floating point metric. */
	UE_API bool SetFloat(const FName MetricName, float Value);
	/* Set the value of a floating point metric if it's smaller than the existing value. */
	UE_API bool SetMinFloat(const FName MetricName, float Value);
	/* Set the value of a floating point metric if it's bigger than the existing value. */
	UE_API bool SetMaxFloat(const FName MetricName, float Value);
	/** Get the value of an existing floating point metric. */
	UE_API float GetFloat(const FName MetricName);
	/* Set the value of an existing integer metric. */
	UE_API bool SetInt(const FName MetricName, int64 Value);
	/* Set the value of an integer metric if it's smaller than the existing value. */
	UE_API bool SetMinInt(const FName MetricName, int64 Value);
	/* Set the value of an integer metric if it's bigger than the existing value. */
	UE_API bool SetMaxInt(const FName MetricName, int64 Value);
	/* Increment the value of an existing integer metric. */
	UE_API bool IncrementInt(const FName MetricName, int64 Value);
	/** Get the value of an existing integer metric. */
	UE_API int64 GetInt(const FName MetricName);
	/* Returns true if a metric has been created in the database. */
	UE_API bool Contains(const FName MetricName) const;

	/** Get the names of every metric in the database. */
	UE_API void GetMetricNames(TArray<FName>& OutNames) const;

	/**
	 * Get the value of any metric: float for floating point metrics, int64 for integer metrics. Unset if the metric doesn't exist.
	 * Like the other getters, this only locks when UE_SUPPORT_PARALLEL_IRIS is set, so it isn't safe against writers on other threads otherwise.
	 */
	UE_API TOptional<UE::Net::FNetworkMetricValueVariant> GetValue(const FName MetricName) const;

	/*
	 * Call all registered listeners.
	 * A listener's Report() can change registrations and register mutators while this runs. Only the listeners
	 * registered when it starts, and only the mutators they have then, are processed; anything added waits for the next call. A listener
	 * is processed as long as it's registered when reached, even if it was unregistered and registered again in between.
	 * Mutator functions must not change registrations. A nested call does nothing.
	 */
	UE_API void ProcessListeners();
	/* Remove all registered metrics and listeners, releasing owned listeners. */
	UE_API void Reset();
	/* Remove all registered listeners, releasing owned listeners. */
	UE_API void ResetListeners();

	/* Register a listener to be called for a given metric. Returns false if the registration was refused. */
	UE_API bool Register(const FName MetricName, TWeakObjectPtr<UNetworkMetricsBaseListener> Reporter);

	/* Register a mutator with a listener. Returns false if the registration was refused. */
	UE_API bool RegisterMutator(TWeakObjectPtr<UNetworkMetricsBaseListener> Listener, const TInstancedStruct<FNetworkMetricsMutator>& Mutator);

	/**
	 * Stop reporting a metric to a listener. The listener stays registered for its other metrics, and for its mutators.
	 * A listener left with no metrics and no mutators is removed, and released if the database owns it.
	 */
	UE_API void Unregister(const FName MetricName, TWeakObjectPtr<UNetworkMetricsBaseListener> Listener);

	/**
	 * Remove a listener and all of its metrics. Its mutators stay on the listener object, but are no longer processed.
	 * Releases the listener if the database owns it.
	 */
	UE_API void UnregisterListener(TWeakObjectPtr<UNetworkMetricsBaseListener> Listener);

	/** Get every registered listener that's still alive, with the names of the metrics registered to it. */
	UE_API void GetRegisteredListeners(TArray<TPair<UNetworkMetricsBaseListener*, TArray<FName>>>& OutListeners) const;

	/**
	 * Create listeners owned by this database, one per distinct Class in Configs, and register each row with ApplyConfig().
	 * The database keeps an owned listener alive while it's registered, and releases it once it isn't: after UnregisterListener(),
	 * ResetListeners(), Reset(), or an Unregister() that removed its last metric when it has no mutators.
	 * A name collision is refused with an ensure, so native callers must validate rows first.
	 * Can be called from listener callbacks; the new listeners are first processed by the next ProcessListeners().
	 * The database is the new listeners' outer, so holding one keeps only the database alive, not whatever owns the database.
	 *
	 * @param Configs one new listener per distinct Class in the array
	 * @param IntervalSeconds reporting interval the new listeners will use
	 * @param EnabledModes the EnableModes that apply to the caller. A row whose EnableMode isn't included fails the call.
	 * @return the new listeners, or an empty array with nothing registered or owned if any row failed. They're weak, since the
	 *         database can release them at any time.
	 */
	UE_API TArray<TWeakObjectPtr<UNetworkMetricsBaseListener>> AddOwnedListeners(TConstArrayView<FNetworkMetricConfig> Configs, double IntervalSeconds,
		UE::Net::ENetworkMetricEnableModeFlags EnabledModes);

	/**
	 * Register a config row's metric and mutator with a listener: a refused mutator doesn't undo the metric.
	 * Returns true only if every part of the row was registered. Registers nothing if EnabledModes doesn't include the row's EnableMode,
	 * or if MetricName is unknown.
	 */
	UE_API bool ApplyConfig(UNetworkMetricsBaseListener* Listener, const FNetworkMetricConfig& Config, UE::Net::ENetworkMetricEnableModeFlags EnabledModes);

	/** Returns true if the listener was created by AddOwnedListeners() and hasn't been released. Game thread only. */
	UE_API bool IsListenerOwned(const UNetworkMetricsBaseListener* Listener) const;

	/** Returns true if the database owns any listeners. Game thread only. */
	bool HasOwnedListeners() const
	{
		return !OwnedListeners.IsEmpty();
	}

	/** Listeners created by AddOwnedListeners() that haven't been released. Game thread only. */
	TConstArrayView<TObjectPtr<UNetworkMetricsBaseListener>> GetOwnedListeners() const
	{
		return OwnedListeners;
	}

	/** Returns true while ProcessListeners() is running, including during mutator callbacks and listener Report() calls. Game thread only. */
	bool IsProcessingListeners() const
	{
		return bProcessingListeners;
	}

	/** Set the object whose metrics this database holds, such as a net driver. Listeners use it to say where their metrics come from. */
	void SetOwner(UObject* InOwner)
	{
		Owner = InOwner;
	}

	/** The object set with SetOwner(), or null if it's gone or was never set. */
	UObject* GetOwner() const
	{
		return Owner.Get();
	}

private:
	/** Process a registered listener's first NumMutators mutators, then report to it if its interval has passed. */
	void ProcessListener(UNetworkMetricsBaseListener& Listener, const TWeakObjectPtr<UNetworkMetricsBaseListener>& ListenerKey, int32 NumMutators,
		double CurrentTimeSeconds, UE::Net::FNetworkMetricSnapshot& MutatorSnapshot, UE::Net::FNetworkMetricSnapshot& ReportSnapshot);

	/** Returns true if the listener is registered. */
	bool IsListenerRegistered(const TWeakObjectPtr<UNetworkMetricsBaseListener>& Listener) const;

	/* Return true if the report interval time for a listener has elapsed, and update its last reported time if it has. */
	bool HasReportIntervalPassed(double CurrentTimeSeconds, UNetworkMetricsBaseListener* Listener);

	enum class EMetricType { Integer, Float };

	/** Add a metric's current value to a snapshot. The caller must hold NetworkMetricLock. */
	void AddMetricToSnapshot(UE::Net::FNetworkMetricSnapshot& Snapshot, const FName MetricName, const EMetricType MetricType) const;

	TMap<FName, EMetricType> MetricTypes;

	TMap<FName, UE::Net::FNetworkMetric<int64>> MetricInts;
	TMap<FName, UE::Net::FNetworkMetric<float>> MetricFloats;

	using FNameAndType = TPair<FName, EMetricType>;

	/* The time, in seconds, metrics were reported to a listener. */
	TMap<TWeakObjectPtr<UNetworkMetricsBaseListener>, double> LastReportListener;

	// Map of listeners to metrics registered with them. A listener may have an entry with an empty set if it has no metrics but some mutators registered. */
	TMap<TWeakObjectPtr<UNetworkMetricsBaseListener>, TSet<FNameAndType>> ListenersToMetrics;

	/** True while ProcessListeners() runs. */
	bool bProcessingListeners = false;

	/** Listeners created by AddOwnedListeners() that are still registered. Only changed on the game thread, outside NetworkMetricLock. */
	UPROPERTY()
	TArray<TObjectPtr<UNetworkMetricsBaseListener>> OwnedListeners;

	/** The object whose metrics this database holds, such as a net driver. Held weakly, so a listener, which keeps its database alive through its outer, doesn't keep the owner alive. */
	TWeakObjectPtr<UObject> Owner;

#if UE_SUPPORT_PARALLEL_IRIS
	mutable FTransactionallySafeRWLock NetworkMetricLock;
#endif // UE_SUPPORT_PARALLEL_IRIS
};

/** 
 * An abstract class for metrics listeners that are registered with FNetworkMetricsDatabase.
 * 
 * Listeners are the recommended method for reading the current value of metrics from FNetworkMetricsDatabase.
 * 
 * Begin by creating a sub-class of UNetworkMetricsBaseListener that overrides the Report() function. This function will be called 
 * by FNetworkMetricsDatabase::ProcessListeners() once a frame and will be provided an array of metrics that are registered 
 * with FNetworkMetricsDatabase::Register():
 *
 * UCLASS()
 * class UNetworkMetricsMyListener : public UNetworkMetricsBaseListener
 * {
 *		GENERATED_BODY()
 * public:
 *		virtual ~UNetworkMetricsMyListener() = default;
 * 
 *		void Report(const TArray<UE::Net::FNetworkMetricSnapshot>& Stats)
 *		{
 *			for (const UE::Net::FNetworkMetric<int64>& Metric : Snapshot.MetricInts)
 *			{
 *				// Do something with integer metrics...
 *			}
 *
 *			for (const UE::Net::FNetworkMetric<float>& Metric : Snapshot.MetricFloats)
 *			{
 *				// Do something with floating point metrics...
 *			}
 *		}
 * };
 *
 * Listeners can either be registered explicitly using FNetworkMetricsDatabase::Register() or through the engine configuration files. A configuration 
 * file is the prefered way to register a listener because it allows metrics reporting to be configured without rebuilding the application.
 *
 * This is an example configuration from an ini file (e.g. DefaultEngine.ini) that registers metrics with the example listener above:
 * 
 * [/Script/Engine.NetworkMetricsConfig]
 * +Listeners=(MetricName=ExampleMetric1, ClassName=/Script/Engine.NetworkMetricsMyListener)
 * 
 * All sub-classes of UNetworkMetricsBaseListener can set a time interval between calls to Report(). This is a useful method for limiting the rate
 * at which metrics need to be recorded (e.g. you may only want to report metrics to an external analytics services every 60 seconds). This time interval
 * can be set by calling UNetworkMetricsBaseListener::SetInterval() or in a configuration file by setting the IntervalSeconds property on the
 * listener sub-class.
 * 
 * This is an example configuration from an ini file (e.g. DefaultEngine.ini) that sets the interval between calling UNetworkMetricsMyListener::Report()
 * to 1 second:
 * 
 * [/Script/Engine.NetworkMetricsMyListener]
 * IntervalSeconds=1
 *
 * Some net driver metrics, such as InRate and Ping, only update while the driver collects net stats, and listeners from the ini
 * config don't turn collection on. Until something does, they report 0 or stale values; see UNetDriver::IsCollectingNetStats().
 */
UCLASS(MinimalAPI, abstract, Config=Engine)
class UNetworkMetricsBaseListener : public UObject
{
	GENERATED_BODY()

public:
	UE_API UNetworkMetricsBaseListener();
	UE_API virtual ~UNetworkMetricsBaseListener();

	/* Set the interval, in seconds, between calling Report(). */
	void SetInterval(double Seconds)
	{
		if (ensureMsgf(Seconds >= 0, TEXT("SetInterval() called with a negative time interval.")))
		{
			IntervalSeconds = Seconds;
		}
	}

	/* Get the interval, in seconds, between calling Report(). */
	double GetInterval() const
	{
		return IntervalSeconds;
	}

	/** The mutators registered with this listener. Only UNetworkMetricsDatabase::RegisterMutator() adds to them, and nothing removes them. */
	const TArray<TInstancedStruct<FNetworkMetricsMutator>>& GetMutators() const
	{
		return Mutators;
	}

	/**
	 * Called from UNetworkMetricsDatabase::ProcessListeners() once the report interval has passed.
	 * Implementations can change database registrations, including this listener's, and add or remove driver listeners.
	 */
	virtual void Report(const UE::Net::FNetworkMetricSnapshot& Snapshot) {};

protected:
	/** Reset every mutator's accumulated data, typically after reporting. */
	UE_API void ResetMutators();

private:
	friend class UNetworkMetricsDatabase;

	UPROPERTY(Config, meta = (PythonReadOnly))
	double IntervalSeconds;

	/** List of optional mutators for this listener. Configure them via UNetworkMetricsConfig. */
	UPROPERTY()
	TArray<TInstancedStruct<FNetworkMetricsMutator>> Mutators;
};

/** 
 * A metrics listener that prints stats to a log statement at a fixed frequency to the LogNetworkMetrics log category.
 * Each line names the net driver and world the metrics come from, so lines from different worlds/PIE instances can be told apart.
 * Rates, packet loss and ping print 0 or stale values while net stats aren't collected; see UNetDriver::IsCollectingNetStats().
 *
 * To use UNetworkMetricsLog in a configuration file, the class must be used when registering a listener:
 * 
 * [/Script/Engine.NetworkMetricsConfig]
 * +Listeners=(MetricName=ExampleMetric, ClassName=/Script/Engine.NetworkMetricsLog)
 *
 * Additionally, the following log category must be set:
 *
 * [Core.Log]
 * LogNetworkMetrics=Log
 */
UCLASS(MinimalAPI)
class UNetworkMetricsLog : public UNetworkMetricsBaseListener
{
	GENERATED_BODY()

public:
	virtual ~UNetworkMetricsLog() = default;

	UE_API virtual void Report(const UE::Net::FNetworkMetricSnapshot& Snapshot) override;
};

/**
 * A metrics listener that reports an array of metrics to CSV.
 * 
 * The function SetCategory() is expected to be called before the listener is registered with
 * FNetworkMetricsDatabase::Register(). This function will associate the instance of UNetworkMetricsCSV
 * with a category of values in CSV.
 * 
 * To use UNetworkMetricsCSV in a configuration file, a sub-class of UNetworkMetricsCSV must be 
 * created that calls SetCategory() from the constructor to provide the CSV category to use.
 * 
 * UCLASS()
 * class UNetworkMetricsCSV_ExampleCategory : public UNetworkMetricsCSV
 * {
 *		GENERATED_BODY()
 * public:
 *		virtual ~UNetworkMetricsCSV_ExampleCategory() = default;
 * 
 *		UNetworkMetricsCSV_ExampleCategory() : UNetworkMetricsCSV()
 *		{
 *			SetCategory("ExampleCategory");
 *		}
 * };
 * 
 * This sub-class can then be used in the configuration file when registering a listener:
 * 
 *	[/Script/Engine.NetworkMetricsConfig]
 *	+Listeners=(MetricName=ExampleMetric, ClassName=/Script/Engine.NetworkMetricsCSV_ExampleCategory)
 * 
 * If the base UNetworkMetricsCSV class is used in the configuration file, CSV stats will be recorded to the default 'Networking' category.
 */
UCLASS(MinimalAPI)
class UNetworkMetricsCSV : public UNetworkMetricsBaseListener
{
	GENERATED_BODY()

public:
	UE_API UNetworkMetricsCSV();
	virtual ~UNetworkMetricsCSV() = default;

	/* Set the CSV category. */
	UE_API void SetCategory(const FString& CategoryName);

	UE_API virtual void Report(const UE::Net::FNetworkMetricSnapshot& Snapshot) override;

private:
	int32 CategoryIndex;
};

/** A metrics listener that writes a metric to the 'Replication' CSV category. */
UCLASS(MinimalAPI)
class UNetworkMetricsCSV_Replication : public UNetworkMetricsCSV
{
	GENERATED_BODY()

public:
	UNetworkMetricsCSV_Replication()
	{
		SetCategory("Replication");
	}

	virtual ~UNetworkMetricsCSV_Replication() = default;
};

/**
 * A metrics listener that reports an array of metrics to PerfCounters.
 * 
 * To use UNetworkMetricsPerfCounters in a configuration file, the class must be used when registering a listener:
 * 
 *	[/Script/Engine.NetworkMetricsConfig]
 *	+Listeners=(MetricName=ExampleMetric, ClassName=/Script/Engine.NetworkMetricsPerfCounters)
 */
UCLASS(MinimalAPI)
class UNetworkMetricsPerfCounters : public UNetworkMetricsBaseListener
{
	GENERATED_BODY()

public:
	virtual ~UNetworkMetricsPerfCounters() = default;

	UE_API virtual void Report(const UE::Net::FNetworkMetricSnapshot& Snapshot) override;
};

/**
 * A metrics listener that reports a metric to a single Stat. 
 * 
 * The function SetStatName() is expected to be called before the listener is registered with
 * FNetworkMetricsDatabase::Register(). This function will associate the instance of UNetworkMetricStats
 * with a specific Stat.
 * 
 * Since each instance of this class is associated with a single Stat it can only be registered
 * as a listener to a single metric in FNetworkMetricsDatabase.
 * 
 * UNetworkMetricsStats is not intended to be used from configuration files!
 */
UCLASS(MinimalAPI)
class UNetworkMetricsStats : public UNetworkMetricsBaseListener
{
	GENERATED_BODY()

public:
	UE_API UNetworkMetricsStats();
	virtual ~UNetworkMetricsStats() = default;

	/** Set the name of the pre-defined Stat (normally defined with DEFINE_STAT()). */
	void SetStatName(const FName Name)
	{
		StatName = Name;
	}

	UE_API virtual void Report(const UE::Net::FNetworkMetricSnapshot& Snapshot) override;

private:
	FName StatName;
};

#undef UE_API
