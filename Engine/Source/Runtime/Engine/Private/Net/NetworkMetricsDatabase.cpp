// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/NetworkMetricsDatabase.h"
#include "Net/NetworkMetricsConfig.h"
#include "Net/NetworkMetricsMutators.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EngineLogs.h"
#include "EngineStats.h"
#include "Iris/IrisConfig.h"
#include "Logging/LogMacros.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/StrongObjectPtr.h"

#if USE_SERVER_PERF_COUNTERS
#include "PerfCountersModule.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(NetworkMetricsDatabase)

DEFINE_LOG_CATEGORY_STATIC(LogNetworkMetrics, Error, All);

namespace UE::Net::Private
{

/** Returns true if one of the listener's mutators is named Name. Call it without holding NetworkMetricLock, so a mutator that breaks the data-only contract and calls back into the database can't deadlock. */
static bool HasMutatorNamed(const UNetworkMetricsBaseListener& Listener, const FName Name)
{
	// Indexed and bounded by the starting count, so a GetName() that wrongly registers a mutator can't invalidate the loop.
	const int32 NumMutators = Listener.GetMutators().Num();
	for (int32 Index = 0; Index < NumMutators; ++Index)
	{
		const FNetworkMetricsMutator* Mutator = Listener.GetMutators()[Index].GetPtr();
		if (ensure(Mutator) && Mutator->GetName() == Name)
		{
			return true;
		}
	}

	return false;
}

/**
 * Append where a listener's metrics come from, e.g. "server GameNetDriver in /Game/Maps/UEDPIE_0_Map.Map", or
 * "client PendingNetDriver in PIE instance 1" for a PIE client's pending driver, which has no world yet.
 * The world's path name and NetDriverName are what NetworkReplicationSubsystem's ListNetDrivers reports, so tools can match the two.
 * Ini listeners have the driver as outer, and listeners the database owns have the database, which knows its driver through GetOwner().
 */
static void AppendListenerSource(FStringBuilderBase& Out, const UNetworkMetricsBaseListener& Listener)
{
	const UObject* Source = Listener.GetOuter();
	if (const UNetworkMetricsDatabase* Database = Cast<UNetworkMetricsDatabase>(Source))
	{
		if (const UObject* DatabaseOwner = Database->GetOwner())
		{
			Source = DatabaseOwner;
		}
	}

	if (const UNetDriver* Driver = Cast<UNetDriver>(Source))
	{
		Out << (Driver->IsServer() ? TEXT("server ") : TEXT("client ")) << Driver->NetDriverName;
		if (const UWorld* World = Driver->GetWorld())
		{
			Out << TEXT(" in ");
			World->GetPathName(nullptr, Out);
		}
		else if (const FWorldContext* PendingContext = GEngine ? GEngine->GetWorldContextFromPendingNetGameNetDriver(Driver) : nullptr)
		{
			// A pending driver gets its world once the map loads, so until then tell PIE clients that are connecting at once apart by instance.
			if (PendingContext->PIEInstance != INDEX_NONE)
			{
				Out << TEXT(" in PIE instance ") << PendingContext->PIEInstance;
			}
		}

		return;
	}

	Out << GetNameSafe(Source);
}

} // namespace UE::Net::Private

void UNetworkMetricsDatabase::CreateFloat(const FName MetricName, float DefaultValue)
{
	UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
	if (ensureMsgf(!MetricTypes.Contains(MetricName), TEXT("Metric %s already exists in the database."), *MetricName.ToString()))
	{
		UE::Net::FNetworkMetric<float> Metric;
		Metric.Name = MetricName;
		Metric.Value = DefaultValue;
		MetricFloats.Add(MetricName, Metric);
		MetricTypes.Add(MetricName, EMetricType::Float);
	}
}

void UNetworkMetricsDatabase::CreateInt(const FName MetricName, int64 DefaultValue)
{
	UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
	if (ensureMsgf(!MetricTypes.Contains(MetricName), TEXT("Metric %s already exists in the database."), *MetricName.ToString()))
	{
		UE::Net::FNetworkMetric<int64> Metric;
		Metric.Name = MetricName;
		Metric.Value = DefaultValue;
		MetricInts.Add(MetricName, Metric);
		MetricTypes.Add(MetricName, EMetricType::Integer);
	}
}

bool UNetworkMetricsDatabase::SetFloat(const FName MetricName, float Value)
{
	UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
	UE::Net::FNetworkMetric<float>* Metric = MetricFloats.Find(MetricName);
	if (Metric)
	{
		Metric->Value = Value;
		return true;
	}
	else
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::SetFloat Cannot find float metric %ls.", *MetricName.ToString());
		return false;
	}
}

bool UNetworkMetricsDatabase::SetMinFloat(const FName MetricName, float Value)
{
	UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
	UE::Net::FNetworkMetric<float>* Metric = MetricFloats.Find(MetricName);
	if (Metric)
	{
		Metric->Value = FMath::Min<float>(Value, Metric->Value);
		return true;
	}
	else
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::SetMinFloat Cannot find float metric %ls.", *MetricName.ToString());
		return false;
	}
}

bool UNetworkMetricsDatabase::SetMaxFloat(const FName MetricName, float Value)
{
	UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
	UE::Net::FNetworkMetric<float>* Metric = MetricFloats.Find(MetricName);
	if (Metric)
	{
		Metric->Value = FMath::Max<float>(Value, Metric->Value);
		return true;
	}
	else
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::SetMaxFloat Cannot find float metric %ls.", *MetricName.ToString());
		return false;
	}
}

float UNetworkMetricsDatabase::GetFloat(const FName MetricName)
{
	UE_IRIS_PARALLEL_EXPR(UE::TReadScopeLock LockGuard(NetworkMetricLock));
	UE::Net::FNetworkMetric<float>* Metric = MetricFloats.Find(MetricName);
	if (Metric)
	{
		return Metric->Value;
	}
	else
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::GetFloat Cannot find float metric %ls.", *MetricName.ToString());
		return 0.0f;
	}
}

bool UNetworkMetricsDatabase::SetInt(const FName MetricName, int64 Value)
{
	UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
	UE::Net::FNetworkMetric<int64>* Metric = MetricInts.Find(MetricName);
	if (Metric)
	{
		Metric->Value = Value;
		return true;
	}
	else
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::SetInt Cannot find integer metric %ls.", *MetricName.ToString());
		return false;
	}
}

bool UNetworkMetricsDatabase::SetMinInt(const FName MetricName, int64 Value)
{
	UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
	UE::Net::FNetworkMetric<int64>* Metric = MetricInts.Find(MetricName);
	if (Metric)
	{
		Metric->Value = FMath::Min<int64>(Value, Metric->Value);
		return true;
	}
	else
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::SetMinInt Cannot find integer metric %ls.", *MetricName.ToString());
		return false;
	}
}

bool UNetworkMetricsDatabase::SetMaxInt(const FName MetricName, int64 Value)
{
	UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
	UE::Net::FNetworkMetric<int64>* Metric = MetricInts.Find(MetricName);
	if (Metric)
	{
		Metric->Value = FMath::Max<int64>(Value, Metric->Value);
		return true;
	}
	else
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::SetMaxInt Cannot find integer metric %ls.", *MetricName.ToString());
		return false;
	}
}

bool UNetworkMetricsDatabase::IncrementInt(const FName MetricName, int64 Value)
{
	UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
	UE::Net::FNetworkMetric<int64>* Metric = MetricInts.Find(MetricName);
	if (Metric)
	{
		Metric->Value += Value;
		return true;
	}
	else
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::IncrementInt Cannot find integer metric %ls.", *MetricName.ToString());
		return false;
	}
}

int64 UNetworkMetricsDatabase::GetInt(const FName MetricName)
{
	UE_IRIS_PARALLEL_EXPR(UE::TReadScopeLock LockGuard(NetworkMetricLock));
	UE::Net::FNetworkMetric<int64>* Metric = MetricInts.Find(MetricName);
	if (Metric)
	{
		return Metric->Value;
	}
	else
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::GetInt Cannot find integer metric %ls.", *MetricName.ToString());
		return 0;
	}
}

bool UNetworkMetricsDatabase::Contains(const FName MetricName) const
{
	UE_IRIS_PARALLEL_EXPR(UE::TReadScopeLock LockGuard(NetworkMetricLock));
	return MetricTypes.Contains(MetricName);
}

void UNetworkMetricsDatabase::GetMetricNames(TArray<FName>& OutNames) const
{
	UE_IRIS_PARALLEL_EXPR(UE::TReadScopeLock LockGuard(NetworkMetricLock));
	MetricTypes.GetKeys(OutNames);
}

TOptional<UE::Net::FNetworkMetricValueVariant> UNetworkMetricsDatabase::GetValue(const FName MetricName) const
{
	using UE::Net::FNetworkMetricValueVariant;

	UE_IRIS_PARALLEL_EXPR(UE::TReadScopeLock LockGuard(NetworkMetricLock));
	if (const UE::Net::FNetworkMetric<int64>* IntMetric = MetricInts.Find(MetricName))
	{
		return FNetworkMetricValueVariant(TInPlaceType<int64>(), IntMetric->Value);
	}

	if (const UE::Net::FNetworkMetric<float>* FloatMetric = MetricFloats.Find(MetricName))
	{
		return FNetworkMetricValueVariant(TInPlaceType<float>(), FloatMetric->Value);
	}

	return {};
}

bool UNetworkMetricsDatabase::IsListenerRegistered(const TWeakObjectPtr<UNetworkMetricsBaseListener>& Listener) const
{
	UE_IRIS_PARALLEL_EXPR(UE::TReadScopeLock LockGuard(NetworkMetricLock));
	return ListenersToMetrics.Contains(Listener);
}

void UNetworkMetricsDatabase::AddMetricToSnapshot(UE::Net::FNetworkMetricSnapshot& Snapshot, const FName MetricName, const EMetricType MetricType) const
{
	if (MetricType == EMetricType::Integer)
	{
		const UE::Net::FNetworkMetric<int64>* Metric = MetricInts.Find(MetricName);
		if (ensureMsgf(Metric, TEXT("Unable to find metric %s when reporting to listeners."), *MetricName.ToString()))
		{
			Snapshot.MetricInts.Add(*Metric);
		}
	}
	else if (MetricType == EMetricType::Float)
	{
		const UE::Net::FNetworkMetric<float>* Metric = MetricFloats.Find(MetricName);
		if (ensureMsgf(Metric, TEXT("Unable to find metric %s when reporting to listeners."), *MetricName.ToString()))
		{
			Snapshot.MetricFloats.Add(*Metric);
		}
	}
}

void UNetworkMetricsDatabase::ProcessListeners()
{
	// A nested call would process every mutator a second time this frame.
	if (bProcessingListeners)
	{
		return;
	}

	TGuardValue<bool> ProcessingListenersGuard(bProcessingListeners, true);

	const double CurrentTimeSeconds = FPlatformTime::Seconds();

	struct FListenerToProcess
	{
		TWeakObjectPtr<UNetworkMetricsBaseListener> Listener;
		int32 NumMutators = 0;
	};

	// Listener callbacks can change ListenersToMetrics and append mutators, so work from the listeners and mutator counts as they are now.
	TArray<FListenerToProcess, TInlineAllocator<32>> ListenersToProcess;
	UE::Net::FNetworkMetricSnapshot MutatorSnapshot;
	UE::Net::FNetworkMetricSnapshot ReportSnapshot;
	{
		UE_IRIS_PARALLEL_EXPR(UE::TReadScopeLock LockGuard(NetworkMetricLock));
		ListenersToProcess.Reserve(ListenersToMetrics.Num());
		for (const TPair<TWeakObjectPtr<UNetworkMetricsBaseListener>, TSet<FNameAndType>>& Elem : ListenersToMetrics)
		{
			const UNetworkMetricsBaseListener* Listener = Elem.Key.Get();
			if (ensure(Listener))
			{
				ListenersToProcess.Add({ Elem.Key, Listener->Mutators.Num() });
			}
		}

		ReportSnapshot.MetricFloats.Reserve(MetricFloats.Num());
		ReportSnapshot.MetricInts.Reserve(MetricInts.Num());
	}

	for (const FListenerToProcess& ListenerToProcess : ListenersToProcess)
	{
		// Held strongly, since a callback can drop the last other reference to it.
		const TStrongObjectPtr<UNetworkMetricsBaseListener> Listener = ListenerToProcess.Listener.Pin();

		// An earlier listener's callbacks may have unregistered it.
		if (Listener && IsListenerRegistered(ListenerToProcess.Listener))
		{
			ProcessListener(*Listener, ListenerToProcess.Listener, ListenerToProcess.NumMutators, CurrentTimeSeconds, MutatorSnapshot, ReportSnapshot);
		}
	}
}

void UNetworkMetricsDatabase::ProcessListener(UNetworkMetricsBaseListener& Listener, const TWeakObjectPtr<UNetworkMetricsBaseListener>& ListenerKey, int32 NumMutators,
	double CurrentTimeSeconds, UE::Net::FNetworkMetricSnapshot& MutatorSnapshot, UE::Net::FNetworkMetricSnapshot& ReportSnapshot)
{
	// Everything that reads the listener's registration happens before any mutator function runs.
	const bool bShouldReport = HasReportIntervalPassed(CurrentTimeSeconds, &Listener);

	ReportSnapshot.Reset();
	if (bShouldReport)
	{
		UE_IRIS_PARALLEL_EXPR(UE::TReadScopeLock LockGuard(NetworkMetricLock));
		for (const FNameAndType& NameAndType : ListenersToMetrics.FindChecked(ListenerKey))
		{
			AddMetricToSnapshot(ReportSnapshot, NameAndType.Key, NameAndType.Value);
		}
	}

	// Mutators are only appended, so indices below NumMutators stay valid and each mutator's memory stays put even if the array is
	// reallocated. Look each one up by index rather than holding an array element across a call.
	for (int32 Index = 0; Index < NumMutators; ++Index)
	{
		FNetworkMetricsMutator* Mutator = Listener.Mutators[Index].GetMutablePtr();
		if (!ensure(Mutator))
		{
			continue;
		}

		// Process this frame's snapshot every frame, so the reported value takes this frame's data into account.
		MutatorSnapshot.Reset();
		const TArrayView<const FName> MetricNames = Mutator->GetAllMetricNames();
		{
			UE_IRIS_PARALLEL_EXPR(UE::TReadScopeLock LockGuard(NetworkMetricLock));
			for (const FName MetricName : MetricNames)
			{
				if (const EMetricType* MetricType = MetricTypes.Find(MetricName))
				{
					AddMetricToSnapshot(MutatorSnapshot, MetricName, *MetricType);
				}
			}
		}

		Mutator->ProcessFrame(MutatorSnapshot);

		if (bShouldReport)
		{
			const UE::Net::FNetworkMetricValueVariant MutatorVariant = Mutator->GetValue();
			const FName MutatorName = Mutator->GetName();
			if (MutatorVariant.IsType<int64>())
			{
				UE::Net::FNetworkMetric<int64> MutatorInt;
				MutatorInt.Name = MutatorName;
				MutatorInt.Value = MutatorVariant.Get<int64>();
				ReportSnapshot.MetricInts.Add(MutatorInt);
			}
			else if (MutatorVariant.IsType<float>())
			{
				UE::Net::FNetworkMetric<float> MutatorFloat;
				MutatorFloat.Name = MutatorName;
				MutatorFloat.Value = MutatorVariant.Get<float>();
				ReportSnapshot.MetricFloats.Add(MutatorFloat);
			}
			else
			{
				ensureMsgf(false, TEXT("Mutator %s returned value of unknown type."), *MutatorName.ToString());
			}
		}
	}

	if (bShouldReport && ensureMsgf(IsListenerRegistered(ListenerKey), TEXT("UNetworkMetricsDatabase: a mutator of listener %s unregistered it. Mutator functions must not change registrations."), *Listener.GetName()))
	{
		Listener.Report(ReportSnapshot);
	}
}

void UNetworkMetricsDatabase::Reset()
{
	{
		UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
		MetricInts.Reset();
		MetricFloats.Reset();
		MetricTypes.Reset();
	}
	
	ResetListeners();
}

void UNetworkMetricsDatabase::ResetListeners()
{
	{
		UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
		LastReportListener.Reset();
		ListenersToMetrics.Reset();
	}

	OwnedListeners.Reset();
}

bool UNetworkMetricsDatabase::Register(const FName MetricName, TWeakObjectPtr<UNetworkMetricsBaseListener> Reporter)
{
	const UNetworkMetricsBaseListener* ReporterObject = Reporter.Get();
	if (!ensure(ReporterObject))
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::Register: Cannot register metric %ls with invalid listener.", *MetricName.ToString());
		return false;
	}

	// Make sure the metric name doesn't collide with a mutator name that's already registered to the listener.
	if (UE::Net::Private::HasMutatorNamed(*ReporterObject, MetricName))
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::Register: Cannot register metric %ls whose name collides with a registered mutator for listener %ls.", *MetricName.ToString(), *ReporterObject->GetClass()->GetName());
		ensureMsgf(false, TEXT("UNetworkMetricsDatabase::Register: Cannot register metric %s whose name collides with a registered mutator for listener %s."), *MetricName.ToString(), *ReporterObject->GetClass()->GetName());
		return false;
	}

	UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
	const EMetricType* MetricType = MetricTypes.Find(MetricName);

	if (ensureMsgf(MetricType, TEXT("Cannot find metric %s to register listener."), *MetricName.ToString()))
	{
		TSet<FNameAndType>& ListenerMetrics = ListenersToMetrics.FindOrAdd(Reporter);
		ListenerMetrics.Add(FNameAndType(MetricName, *MetricType));
		LastReportListener.Add(Reporter, 0.0);
		return true;
	}

	return false;
}

bool UNetworkMetricsDatabase::RegisterMutator(TWeakObjectPtr<UNetworkMetricsBaseListener> Listener, const TInstancedStruct<FNetworkMetricsMutator>& Mutator)
{
	// Call into the mutators before taking the lock, so one that wrongly calls back into the database can't deadlock.
	const FName MutatorName = Mutator.Get().GetName();

	UNetworkMetricsBaseListener* ListenerObject = Listener.Get();
	if (!ensure(ListenerObject))
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::RegisterMutator: Cannot register mutator %ls with invalid listener.", *MutatorName.ToString());
		return false;
	}

	for (const FName MutatorMetricName : Mutator.Get().GetAllMetricNames())
	{
		if (!Contains(MutatorMetricName))
		{
			UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::RegisterMutator: Cannot register mutator %ls with an unknown metric '%ls'.", *MutatorName.ToString(), *MutatorMetricName.ToString());
			return false;
		}
	}

	// Make sure the mutator name doesn't collide with a mutator name that's already registered to the listener.
	if (UE::Net::Private::HasMutatorNamed(*ListenerObject, MutatorName))
	{
		UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::RegisterMutator: Cannot register mutator %ls whose name collides with an existing mutator for listener %ls.", *MutatorName.ToString(), *ListenerObject->GetClass()->GetName());
		ensureMsgf(false, TEXT("UNetworkMetricsDatabase::RegisterMutator: Cannot register mutator %s whose name collides with an existing mutator for listener %s."), *MutatorName.ToString(), *ListenerObject->GetClass()->GetName());
		return false;
	}

	TInstancedStruct<FNetworkMetricsMutator> MutatorCopy = Mutator;

	{
		UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
		// Make sure the mutator name doesn't collide with a metric name that's already registered to the listener.
		if (const TSet<FNameAndType>* ListenerMetrics = ListenersToMetrics.Find(Listener))
		{
			for (const FNameAndType& NameAndType : *ListenerMetrics)
			{
				if (MutatorName == NameAndType.Key)
				{
					UE_LOGF(LogNetworkMetrics, Warning, "UNetworkMetricsDatabase::RegisterMutator: Cannot register mutator %ls whose name collides with a registered metric for listener %ls.", *MutatorName.ToString(), *ListenerObject->GetClass()->GetName());
					ensureMsgf(false, TEXT("UNetworkMetricsDatabase::RegisterMutator: Cannot register mutator %s whose name collides with a registered metric for listener %s."), *MutatorName.ToString(), *ListenerObject->GetClass()->GetName());
					return false;
				}
			}
		}
		else
		{
			// Add entries to the listener maps so this listener is processed even if it doesn't have any metrics directly registered.
			ListenersToMetrics.Add(Listener);
			LastReportListener.Add(Listener, 0.0);
		}
	}

	ListenerObject->Mutators.Add(MoveTemp(MutatorCopy));
	return true;
}

void UNetworkMetricsDatabase::Unregister(const FName MetricName, TWeakObjectPtr<UNetworkMetricsBaseListener> Listener)
{
	bool bRemovedListener = false;
	{
		UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
		TSet<FNameAndType>* ListenerMetrics = ListenersToMetrics.Find(Listener);
		if (ListenerMetrics == nullptr)
		{
			return;
		}

		const EMetricType* MetricType = MetricTypes.Find(MetricName);
		if (MetricType == nullptr)
		{
			return;
		}

		ListenerMetrics->Remove(FNameAndType(MetricName, *MetricType));

		const UNetworkMetricsBaseListener* ListenerObject = Listener.Get();
		if (ListenerMetrics->IsEmpty() && (ListenerObject == nullptr || ListenerObject->GetMutators().IsEmpty()))
		{
			ListenersToMetrics.Remove(Listener);
			LastReportListener.Remove(Listener);
			bRemovedListener = true;
		}
	}

	if (bRemovedListener)
	{
		OwnedListeners.Remove(Listener.Get());
	}
}

void UNetworkMetricsDatabase::UnregisterListener(TWeakObjectPtr<UNetworkMetricsBaseListener> Listener)
{
	{
		UE_IRIS_PARALLEL_EXPR(UE::TWriteScopeLock LockGuard(NetworkMetricLock));
		ListenersToMetrics.Remove(Listener);
		LastReportListener.Remove(Listener);
	}

	OwnedListeners.Remove(Listener.Get());
}

void UNetworkMetricsDatabase::GetRegisteredListeners(TArray<TPair<UNetworkMetricsBaseListener*, TArray<FName>>>& OutListeners) const
{
	OutListeners.Reset();

	UE_IRIS_PARALLEL_EXPR(UE::TReadScopeLock LockGuard(NetworkMetricLock));
	OutListeners.Reserve(ListenersToMetrics.Num());

	for (const TPair<TWeakObjectPtr<UNetworkMetricsBaseListener>, TSet<FNameAndType>>& Elem : ListenersToMetrics)
	{
		if (UNetworkMetricsBaseListener* Listener = Elem.Key.Get())
		{
			TArray<FName> MetricNames;
			MetricNames.Reserve(Elem.Value.Num());
			for (const FNameAndType& NameAndType : Elem.Value)
			{
				MetricNames.Add(NameAndType.Key);
			}

			OutListeners.Emplace(Listener, MoveTemp(MetricNames));
		}
	}
}

TArray<TWeakObjectPtr<UNetworkMetricsBaseListener>> UNetworkMetricsDatabase::AddOwnedListeners(TConstArrayView<FNetworkMetricConfig> Configs,
	double IntervalSeconds, UE::Net::ENetworkMetricEnableModeFlags EnabledModes)
{
	const FString DatabaseName = GetName();

	if (!FMath::IsFinite(IntervalSeconds) || IntervalSeconds < 0.0)
	{
		UE_LOGF(LogNet, Warning, "%ls: AddOwnedListeners: Invalid interval %f.", *DatabaseName, IntervalSeconds);
		return {};
	}

	if (Configs.IsEmpty())
	{
		UE_LOGF(LogNet, Warning, "%ls: AddOwnedListeners: No configs provided.", *DatabaseName);
		return {};
	}

	for (const FNetworkMetricConfig& MetricConfig : Configs)
	{
		if (!UE::Net::HasNetworkMetricEnableMode(EnabledModes, MetricConfig.EnableMode))
		{
			UE_LOGF(LogNet, Warning, "%ls: AddOwnedListeners: A row's EnableMode isn't enabled for this caller (MetricName=%ls, Class=%ls).", *DatabaseName,
				*MetricConfig.MetricName.ToString(), *MetricConfig.Class.ToString());
			return {};
		}
	}

	// Held strongly until they're owned, so nothing can collect them in between.
	TArray<TStrongObjectPtr<UNetworkMetricsBaseListener>> NewListeners;
	TMap<const UClass*, UNetworkMetricsBaseListener*> ListenersByClass;
	bool bSucceeded = true;

	for (const FNetworkMetricConfig& MetricConfig : Configs)
	{
		UClass* ListenerClass = MetricConfig.Class.Get();
		if (ListenerClass == nullptr || !ListenerClass->IsChildOf<UNetworkMetricsBaseListener>() || ListenerClass->HasAnyClassFlags(CLASS_Abstract))
		{
			UE_LOGF(LogNet, Warning, "%ls: AddOwnedListeners: %ls isn't a loaded, concrete metrics listener class.", *DatabaseName, *MetricConfig.Class.ToString());
			bSucceeded = false;
			break;
		}

		UNetworkMetricsBaseListener* Listener = ListenersByClass.FindRef(ListenerClass);
		if (Listener == nullptr)
		{
			Listener = NewObject<UNetworkMetricsBaseListener>(this, ListenerClass);
			Listener->SetInterval(IntervalSeconds);
			ListenersByClass.Add(ListenerClass, Listener);
			NewListeners.Emplace(Listener);
		}

		if (!ApplyConfig(Listener, MetricConfig, EnabledModes))
		{
			UE_LOGF(LogNet, Warning, "%ls: AddOwnedListeners: Couldn't apply config (MetricName=%ls, Mutator=%ls, Class=%ls).", *DatabaseName,
				*MetricConfig.MetricName.ToString(), MetricConfig.Mutator.IsValid() ? *MetricConfig.Mutator.Get().GetName().ToString() : TEXT("None"), *MetricConfig.Class.ToString());
			bSucceeded = false;
			break;
		}
	}

	if (!bSucceeded)
	{
		for (const TStrongObjectPtr<UNetworkMetricsBaseListener>& Listener : NewListeners)
		{
			UnregisterListener(Listener.Get());
		}

		return {};
	}

	TArray<TWeakObjectPtr<UNetworkMetricsBaseListener>> Result;
	Result.Reserve(NewListeners.Num());
	for (const TStrongObjectPtr<UNetworkMetricsBaseListener>& Listener : NewListeners)
	{
		// Every row registered something, so each new listener is registered.
		ensure(IsListenerRegistered(Listener.Get()));
		OwnedListeners.Add(Listener.Get());
		Result.Add(Listener.Get());
	}

	return Result;
}

bool UNetworkMetricsDatabase::ApplyConfig(UNetworkMetricsBaseListener* Listener, const FNetworkMetricConfig& Config, UE::Net::ENetworkMetricEnableModeFlags EnabledModes)
{
	if (!UE::Net::HasNetworkMetricEnableMode(EnabledModes, Config.EnableMode))
	{
		return false;
	}

	const bool bHasMetric = Config.MetricName != NAME_None;
	const bool bHasMutator = Config.Mutator.IsValid();
	bool bAppliedAll = bHasMetric || bHasMutator;

	if (bHasMetric)
	{
		if (!Contains(Config.MetricName))
		{
			UE_LOGF(LogNet, Warning, "%ls: Cannot register metric listener %ls to an unknown metric '%ls'.", *GetNameSafe(Listener ? Listener->GetOuter() : nullptr), *Config.Class.ToString(), *Config.MetricName.ToString());
			return false;
		}

		bAppliedAll &= Register(Config.MetricName, Listener);

		UE_LOGF(LogNet, Verbose, "Registering network metrics listener %ls for metric %ls", *Config.Class.ToString(), *Config.MetricName.ToString());
	}

	if (bHasMutator)
	{
		bAppliedAll &= RegisterMutator(Listener, Config.Mutator);

		UE_LOGF(LogNet, Verbose, "%ls: registering network metrics mutator %ls with listener %ls", *GetNameSafe(Listener ? Listener->GetOuter() : nullptr), *Config.Mutator.Get().GetName().ToString(), *Config.Class.ToString());
	}

	return bAppliedAll;
}

bool UNetworkMetricsDatabase::IsListenerOwned(const UNetworkMetricsBaseListener* Listener) const
{
	return Listener != nullptr && OwnedListeners.Contains(Listener);
}

bool UNetworkMetricsDatabase::HasReportIntervalPassed(double CurrentTimeSeconds, UNetworkMetricsBaseListener* Listener)
{
	if (ensureMsgf(Listener->GetInterval() >= 0, TEXT("Listener has a negative reporting time interval.")))
	{
		double* LastReportSeconds = LastReportListener.Find(Listener);

		if (ensure(LastReportSeconds))
		{
			double DurationSeconds = CurrentTimeSeconds - *LastReportSeconds;

			if (DurationSeconds >= Listener->GetInterval())
			{
				*LastReportSeconds = CurrentTimeSeconds;
				return true;
			}
		}
	}

	return false;
}

UNetworkMetricsBaseListener::UNetworkMetricsBaseListener() :
	UObject(),
	IntervalSeconds(0)
{

}

UNetworkMetricsBaseListener::~UNetworkMetricsBaseListener() = default;

void UNetworkMetricsBaseListener::ResetMutators()
{
	// Indexed and bounded by the starting count, so a Reset() that wrongly registers a mutator can't invalidate the loop.
	const int32 NumMutators = Mutators.Num();
	for (int32 Index = 0; Index < NumMutators; ++Index)
	{
		FNetworkMetricsMutator* Mutator = Mutators[Index].GetMutablePtr();
		if (ensure(Mutator))
		{
			Mutator->Reset();
		}
	}
}

void UNetworkMetricsLog::Report(const UE::Net::FNetworkMetricSnapshot& Snapshot)
{
	// LogNetworkMetrics defaults to Error, so skip building a line nothing would print.
	if (UE_LOG_ACTIVE(LogNetworkMetrics, Log) && (!Snapshot.MetricInts.IsEmpty() || !Snapshot.MetricFloats.IsEmpty()))
	{
		TStringBuilder<512> Line;
		Line << TEXT("Network Metrics: ");
		UE::Net::Private::AppendListenerSource(Line, *this);
		Line << TEXT(": ");

		for (const UE::Net::FNetworkMetric<int64>& Metric : Snapshot.MetricInts)
		{
			Line << Metric.Name;
			Line.Appendf(TEXT("=%lld "), Metric.Value);
		}

		for (const UE::Net::FNetworkMetric<float>& Metric : Snapshot.MetricFloats)
		{
			Line << Metric.Name;
			Line.Appendf(TEXT("=%2.2f "), Metric.Value);
		}

		UE_LOGF(LogNetworkMetrics, Log, "%ls", *Line);
	}

	ResetMutators();
}

UNetworkMetricsCSV::UNetworkMetricsCSV() :
	CategoryIndex(-1)
{
	// The default CSV category for networking metrics.
	SetCategory("Networking");
}

void UNetworkMetricsCSV::SetCategory(const FString& CategoryName)
{
#if CSV_PROFILER_STATS
	int32 Index = FCsvProfiler::GetCategoryIndex(CategoryName);
	if (ensureMsgf(Index != 1, TEXT("Unable to find CSV category %s"), *CategoryName))
	{
		CategoryIndex = Index;
	}
#endif
}

void UNetworkMetricsCSV::Report(const UE::Net::FNetworkMetricSnapshot& Snapshot)
{
#if CSV_PROFILER_STATS
	if (ensureMsgf(CategoryIndex != -1, TEXT("SetCategory() must be called before being registered as a listener.")))
	{
		for (const UE::Net::FNetworkMetric<int64>& Metric : Snapshot.MetricInts)
		{
			if (ensureMsgf(IntFitsIn<int32>(Metric.Value), TEXT("Integer metric %s truncated when reporting to CSV."), *Metric.Name.ToString()))
			{
				FCsvProfiler::RecordCustomStat(Metric.Name, CategoryIndex, static_cast<int32>(Metric.Value), ECsvCustomStatOp::Set);
			}
		}

		for (const UE::Net::FNetworkMetric<float>& Metric : Snapshot.MetricFloats)
		{
			FCsvProfiler::RecordCustomStat(Metric.Name, CategoryIndex, Metric.Value, ECsvCustomStatOp::Set);
		}
	}
#endif
}

void UNetworkMetricsPerfCounters::Report(const UE::Net::FNetworkMetricSnapshot& Snapshot)
{
#if USE_SERVER_PERF_COUNTERS
	IPerfCounters* PerfCounters = IPerfCountersModule::Get().GetPerformanceCounters();

	if (PerfCounters)
	{
		for (const UE::Net::FNetworkMetric<int64>& Metric : Snapshot.MetricInts)
		{
			if (ensureMsgf(IntFitsIn<int32>(Metric.Value), TEXT("Integer metric %s truncated when reporting to PerfCounters."), *Metric.Name.ToString()))
			{
				PerfCounters->Set(Metric.Name.ToString(), static_cast<uint32>(Metric.Value));
			}
		}

		for (const UE::Net::FNetworkMetric<float>& Metric : Snapshot.MetricFloats)
		{
			PerfCounters->Set(Metric.Name.ToString(), Metric.Value);
		}
	}
	else
	{
		// Only servers that call IPerfCountersModule::CreatePerformanceCounters() have them, but BaseEngine.ini
		// registers PerfCounters listeners on every game net driver, so this is the normal state in the editor.
		// Only a line that was printed counts, so raising LogNet's verbosity later still shows it.
		static bool bLoggedMissingPerfCounters = false;
		if (!bLoggedMissingPerfCounters && UE_LOG_ACTIVE(LogNet, Log))
		{
			TStringBuilder<256> Source;
			UE::Net::Private::AppendListenerSource(Source, *this);
			UE_LOGF(LogNet, Log, "UNetworkMetricsPerfCounters for %ls: No performance counters exist (IPerfCountersModule::CreatePerformanceCounters() wasn't called), so its metrics aren't reported. Logged once.",
				*Source);
			bLoggedMissingPerfCounters = true;
		}
	}
#endif
}

UNetworkMetricsStats::UNetworkMetricsStats()
{

}

void UNetworkMetricsStats::Report(const UE::Net::FNetworkMetricSnapshot& Snapshot)
{
#if STATS
	if (!FThreadStats::IsCollectingData())
	{
		return;
	}

	const int32 TotalMetrics = Snapshot.MetricFloats.Num() + Snapshot.MetricInts.Num();

	// An instance of UNetworkMetricStats is bound to a specific Stat value defined with the DEFINE_STAT macro 
	// so there should only be one metric provided to this function.
	if (ensureMsgf(TotalMetrics <= 1, TEXT("UNetworkMetricsStats should only be registered to listen to one metric.")))
	{
		if (LIKELY(TotalMetrics == 1))
		{
			for (const UE::Net::FNetworkMetric<int64>& Metric : Snapshot.MetricInts)
			{
				SET_DWORD_STAT_FName(StatName, Metric.Value);
			}

			for (const UE::Net::FNetworkMetric<float>& Metric : Snapshot.MetricFloats)
			{
				SET_FLOAT_STAT_FName(StatName, Metric.Value);
			}
		}
	}
#endif
}
