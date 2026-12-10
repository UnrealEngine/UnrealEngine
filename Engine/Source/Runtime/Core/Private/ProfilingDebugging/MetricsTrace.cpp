// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProfilingDebugging/MetricsTrace.h"

#if UE_TRACE_METRICS_ENABLED

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProperties.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Memory/LinearAllocator.h"
#include "Misc/App.h"
#include "Misc/AssertionMacros.h"
#include "Misc/StringBuilder.h"
#include "Trace/Trace.inl"

DEFINE_LOG_CATEGORY_STATIC(LogMetricsTrace, Log, All);

UE_TRACE_MINIMAL_CHANNEL_DEFINE(TraceMetricsChannel,
	"Point-in-time collections of process-level metrics (memory, pools, device).",
	false)

UE_TRACE_MINIMAL_EVENT_BEGIN(Metrics, BeginCollection, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Id)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Reason)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(Metrics, EndCollection, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Id)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycle)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(Metrics, Metric, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, CollectionId)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::AnsiString, Name)
	UE_TRACE_MINIMAL_EVENT_FIELD(int64, Value)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Unit) // EMetricUnit
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(Metrics, MetricText, NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, CollectionId)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::AnsiString, Name)
	UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Value)
UE_TRACE_MINIMAL_EVENT_END()

namespace UE::Trace
{

namespace Private
{

struct FMetricsContributorEntry
{
	FName Reason;
	FMetricsContributor Contributor;
};

static void OutputCoreMetrics(const FMetricsCollectionContext& Context);

static TArray<FMetricsContributorEntry>& GetMetricsContributors()
{
	static TArray<FMetricsContributorEntry> Contributors = []()
		{
			TArray<FMetricsContributorEntry> InitialContributors;
			InitialContributors.Add({ NAME_None, FMetricsContributor::CreateStatic(&OutputCoreMetrics) });
			return InitialContributors;
		}();
	return Contributors;
}

static bool bIsCollecting = false;
static uint32 NextCollectionId = 1;

static void OutputCoreMetrics(const FMetricsCollectionContext& Context)
{
	const FPlatformMemoryStats MemoryStats = FPlatformMemory::GetStats();
	Context.OutputMetric("Process.UsedPhysical", int64(MemoryStats.UsedPhysical), EMetricUnit::Bytes);
	Context.OutputMetric("Process.PeakUsedPhysical", int64(MemoryStats.PeakUsedPhysical), EMetricUnit::Bytes);
	Context.OutputMetric("Process.AvailablePhysical", int64(MemoryStats.AvailablePhysical), EMetricUnit::Bytes);
	Context.OutputMetric("Process.UsedVirtual", int64(MemoryStats.UsedVirtual), EMetricUnit::Bytes);
	Context.OutputMetric("Process.PeakUsedVirtual", int64(MemoryStats.PeakUsedVirtual), EMetricUnit::Bytes);
	Context.OutputMetric("Process.AvailableVirtual", int64(MemoryStats.AvailableVirtual), EMetricUnit::Bytes);
	Context.OutputMetric("Process.MemoryPressure", int64(MemoryStats.GetMemoryPressureStatus()), EMetricUnit::Enum);

	Context.OutputMetric("Device.TotalPhysical", int64(MemoryStats.TotalPhysical), EMetricUnit::Bytes);
	Context.OutputMetric("Device.TotalVirtual", int64(MemoryStats.TotalVirtual), EMetricUnit::Bytes);
	Context.OutputMetric("Device.TotalPhysicalGB", int64(MemoryStats.TotalPhysicalGB), EMetricUnit::Count);
	Context.OutputMetricText("Device.MemorySizeBucket", LexToString(FPlatformMemory::GetMemorySizeBucket()));
	Context.OutputMetric("Device.NumCores", int64(FPlatformMisc::NumberOfCores()), EMetricUnit::Count);
	Context.OutputMetric("Device.NumCoresIncludingHyperthreads", int64(FPlatformMisc::NumberOfCoresIncludingHyperthreads()), EMetricUnit::Count);

	for (const FGenericPlatformMemoryStats::FPlatformSpecificStat& Stat : MemoryStats.GetPlatformSpecificStats())
	{
		TAnsiStringBuilder<128> StatName;
		StatName << "Platform." << StringCast<ANSICHAR>(Stat.Name).Get();
		Context.OutputMetric(StatName.ToView(), int64(Stat.Value), EMetricUnit::Bytes);
	}

	Context.OutputMetric("Allocator.PersistentCommitted", int64(GetPersistentLinearAllocator().GetAllocatedMemorySize()), EMetricUnit::Bytes);
	Context.OutputMetric("Allocator.PersistentReserve", int64(GPersistentLinearAllocatorExtends.Size), EMetricUnit::Bytes);
	Context.OutputMetric("Allocator.OOMBackupPool", int64(FPlatformMemory::GetBackMemoryPoolSize()), EMetricUnit::Bytes);

	Context.OutputMetric("FName.EntryBytes", FName::GetNameEntryMemorySize(), EMetricUnit::Bytes);
	Context.OutputMetric("FName.EntryAvailableBytes", FName::GetNameEntryMemoryEstimatedAvailable(), EMetricUnit::Bytes);
	Context.OutputMetric("FName.TableBytes", FName::GetNameTableMemorySize(), EMetricUnit::Bytes);
	Context.OutputMetric("FName.NumAnsi", int64(FName::GetNumAnsiNames()), EMetricUnit::Count);
	Context.OutputMetric("FName.NumWide", int64(FName::GetNumWideNames()), EMetricUnit::Count);

	Context.OutputMetricText("Identity.Platform", FString(FPlatformProperties::IniPlatformName()));
	Context.OutputMetricText("Identity.BuildVersion", FApp::GetBuildVersion());
	Context.OutputMetricText("Identity.BuildConfiguration", LexToString(FApp::GetBuildConfiguration()));
	Context.OutputMetricText("Identity.CPU", FPlatformMisc::GetCPUBrand());
	Context.OutputMetricText("Identity.OS", FPlatformMisc::GetOSVersion());
	Context.OutputMetricText("Identity.DeviceModel", FPlatformMisc::GetDeviceMakeAndModel());
}

static FAutoConsoleCommand CCmdCollectMetrics(
	TEXT("trace.CollectMetrics"),
	TEXT("Traces one collection of process-level metrics on TraceMetricsChannel. Optional arg: the collection reason (default: Manual)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			const FName Reason = Args.Num() > 0 ? FName(*Args[0]) : FName(TEXT("Manual"));

			const uint32 CollectionId = FMetricsTrace::Collect(Reason, EMetricsCollectFlags::EnableChannel);
			if (CollectionId == 0)
			{
				UE_LOGF(LogMetricsTrace, Error, "Failed to trace a metrics collection: TraceMetricsChannel could not be enabled.");
				return;
			}
			UE_LOGF(LogMetricsTrace, Log, "Traced metrics collection %u (%ls).", CollectionId, *Reason.ToString());
		}));

} // namespace Private

uint32 FMetricsTrace::Collect(FName Reason, EMetricsCollectFlags Flags)
{
	using namespace Private;

	check(IsInGameThread());
	if (bIsCollecting)
	{
		return 0;
	}

	const bool bShouldToggleChannel = EnumHasAnyFlags(Flags, EMetricsCollectFlags::EnableChannel) && !TraceMetricsChannel.IsEnabled() && TraceMetricsChannel.Toggle(true);
	if (!bool(TraceMetricsChannel))
	{
		return 0;
	}

	const uint32 CollectionId = NextCollectionId++;
	const FString ReasonString = Reason.ToString();

	UE_TRACE_MINIMAL_LOG(Metrics, BeginCollection, TraceMetricsChannel)
		<< BeginCollection.Id(CollectionId)
		<< BeginCollection.Cycle(FPlatformTime::Cycles64())
		<< BeginCollection.Reason(*ReasonString, ReasonString.Len());

	bIsCollecting = true;
	const FMetricsCollectionContext Context(Reason, CollectionId);
	for (const FMetricsContributorEntry& Entry : GetMetricsContributors())
	{
		if (Entry.Reason.IsNone() || Entry.Reason == Reason)
		{
			Entry.Contributor.ExecuteIfBound(Context);
		}
	}
	bIsCollecting = false;

	UE_TRACE_MINIMAL_LOG(Metrics, EndCollection, TraceMetricsChannel)
		<< EndCollection.Id(CollectionId)
		<< EndCollection.Cycle(FPlatformTime::Cycles64());

	if (bShouldToggleChannel)
	{
		TraceMetricsChannel.Toggle(false);
	}

	return CollectionId;
}

FDelegateHandle FMetricsTrace::AddContributor(FName Reason, FMetricsContributor Contributor)
{
	using namespace Private;

	check(IsInGameThread());
	// Contributors run while the list is iterated.
	check(!bIsCollecting);

	const FDelegateHandle Handle = Contributor.GetHandle();
	GetMetricsContributors().Add({ Reason, MoveTemp(Contributor) });
	return Handle;
}

void FMetricsTrace::RemoveContributor(FDelegateHandle Handle)
{
	using namespace Private;

	check(IsInGameThread());
	check(!bIsCollecting);

	GetMetricsContributors().RemoveAll([Handle](const FMetricsContributorEntry& Entry)
		{
			return Entry.Contributor.GetHandle() == Handle;
		});
}

void FMetricsCollectionContext::OutputMetric(FAnsiStringView Name, int64 Value, EMetricUnit Unit) const
{
	UE_TRACE_MINIMAL_LOG(Metrics, Metric, TraceMetricsChannel)
		<< Metric.CollectionId(CollectionId)
		<< Metric.Name(Name.GetData(), Name.Len())
		<< Metric.Value(Value)
		<< Metric.Unit(uint8(Unit));
}

void FMetricsCollectionContext::OutputMetricText(FAnsiStringView Name, FStringView Value) const
{
	if (Value.IsEmpty())
	{
		return;
	}

	UE_TRACE_MINIMAL_LOG(Metrics, MetricText, TraceMetricsChannel)
		<< MetricText.CollectionId(CollectionId)
		<< MetricText.Name(Name.GetData(), Name.Len())
		<< MetricText.Value(Value.GetData(), Value.Len());
}

} // namespace UE::Trace

#endif // UE_TRACE_METRICS_ENABLED
