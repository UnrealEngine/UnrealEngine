// Copyright Epic Games, Inc. All Rights Reserved.

#include "Statistics.h"

#include "Algo/MaxElement.h"
#include "AnalyticsEventAttribute.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IO/IoStatus.h"
#include "IO/IoStoreOnDemand.h"
#include "IasHostGroup.h"
#include "Internationalization/Internationalization.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CoreDelegates.h"
#include "Templates/Requires.h"

LLM_DEFINE_TAG(Ias);

#if IAS_WITH_STATISTICS

#define UE_ENABLE_ONSCREEN_STATISTICS !UE_BUILD_SHIPPING

namespace UE::IoStore
{

float GIasStatisticsLogInterval = 30.f;
static FAutoConsoleVariableRef CVar_StatisticsLogInterval(
	TEXT("ias.StatisticsLogInterval"),
	GIasStatisticsLogInterval,
	TEXT("Enables and sets interval for periodic logging of statistics"));

bool GIasReportHttpAnalyticsEnabled = true;
static FAutoConsoleVariableRef CVar_ReportHttpAnalytics(
	TEXT("ias.ReportHttpAnalytics"),
	GIasReportHttpAnalyticsEnabled,
	TEXT("Enables reporting statics on our http traffic to the analytics system"));

bool GIasReportCacheAnalyticsEnabled = true;
static FAutoConsoleVariableRef CVar_ReportCacheAnalytics(
	TEXT("ias.ReportCacheAnalytics"),
	GIasReportCacheAnalyticsEnabled,
	TEXT("Enables reporting statics on our file cache usage to the analytics system"));

#if UE_ENABLE_ONSCREEN_STATISTICS

bool GIasDisplayOnScreenStatistics = false;
static FAutoConsoleVariableRef CVar_DisplayOnScreenStatistics(
	TEXT("ias.DisplayOnScreenStatistics"),
	GIasDisplayOnScreenStatistics,
	TEXT("Enables display of Ias on screen statistics"));

#endif // UE_ENABLE_ONSCREEN_STATISTICS

////////////////////////////////////////////////////////////////////////////////
static int32 BytesToApproxMB(uint64 Bytes) { return int32(Bytes >> 20); }
static int32 BytesToApproxKB(uint64 Bytes) { return int32(Bytes >> 10); }

/**
 * Code taken from SummarizeTraceCommandlet.cpp pending discussion on moving it
 * somewhere for general use.
 * Currently not thread safe!
 */
class FIncrementalVariance
{
public:
	FIncrementalVariance()
		: Count(0)
		, Mean(0.0)
		, VarianceAccumulator(0.0)
	{

	}

	uint64 GetCount() const
	{
		return Count;
	}

	double GetMean() const
	{
		return Mean;
	}

	/**
	* Compute the variance given Welford's accumulator and the overall count
	*
	* @return The variance in sample units squared
	*/
	double GetVariance() const
	{
		double Result = 0.0;

		if (Count > 1)
		{
			// Welford's final step, dependent on sample count
			Result = VarianceAccumulator / double(Count - 1);
		}

		return Result;
	}

	/**
	* Compute the standard deviation given Welford's accumulator and the overall count
	*
	* @return The standard deviation in sample units
	*/
	double GetDeviation() const
	{
		double Result = 0.0;

		if (Count > 1)
		{
			// Welford's final step, dependent on sample count
			double DeviationSqrd = VarianceAccumulator / double(Count - 1);

			// stddev is sqrt of variance, to restore to units (vs. units squared)
			Result = sqrt(DeviationSqrd);
		}

		return Result;
	}

	/**
	* Perform an increment of work for Welford's variance, from which we can compute variation and standard deviation
	*
	* @param InSample	The new sample value to operate on
	*/
	void Increment(const double InSample)
	{
		Count++;
		const double OldMean = Mean;
		Mean += ((InSample - Mean) / double(Count));
		VarianceAccumulator += ((InSample - Mean) * (InSample - OldMean));
	}

	/**
	* Merge with another IncrementalVariance series in progress
	*
	* @param Other	The other variance incremented from another mutually exclusive population of analogous data.
	*/
	void Merge(const FIncrementalVariance& Other)
	{
		// empty other, nothing to do
		if (Other.Count == 0)
		{
			return;
		}

		// empty this, just copy other
		if (Count == 0)
		{
			Count = Other.Count;
			Mean = Other.Mean;
			VarianceAccumulator = Other.VarianceAccumulator;
			return;
		}

		const double TotalPopulation = static_cast<double>(Count + Other.Count);
		const double MeanDifference = Mean - Other.Mean;
		const double A = (double(Count - 1) * GetVariance()) + (double(Other.Count - 1) * Other.GetVariance());
		const double B = (MeanDifference) * (MeanDifference) * (double(Count) * double(Other.Count) / TotalPopulation);
		const double MergedVariance = (A + B) / (TotalPopulation - 1);

		const uint64 NewCount = Count + Other.Count;
		const double NewMean = ((Mean * double(Count)) + (Other.Mean * double(Other.Count))) / double(NewCount);
		const double NewVarianceAccumulator = MergedVariance * double(NewCount - 1);

		Count = NewCount;
		Mean = NewMean;
		VarianceAccumulator = NewVarianceAccumulator;
	}

	/**
	* Reset state back to initialized.
	*/
	void Reset()
	{
		Count = 0;
		Mean = 0.0;
		VarianceAccumulator = 0.0;
	}

private:
	uint64 Count;
	double Mean;
	double VarianceAccumulator;
};

class FDeltaTracking
{
public:
	int64 Get(FStringView Name, int64 Value)
	{
		if (int64* PrevValue = IntTotals.FindByHash(GetTypeHash(Name), Name))
		{
			const int64 Delta = Value - *PrevValue;
			*PrevValue = Value;

			return Delta;
		}
		else
		{
			IntTotals.Add(FString(Name), Value);
			return Value;
		}
	}

	uint32 Get(FStringView Name, uint32 Value)
	{
		return static_cast<uint32>(Get(Name, static_cast<int64>(Value)));
	}

	double Get(FStringView Name, double Value)
	{
		if (double* PrevValue = RealTotals.FindByHash(GetTypeHash(Name), Name))
		{
			const double Delta = Value - *PrevValue;
			*PrevValue = Value;

			return Delta;
		}
		else
		{
			RealTotals.Add(FString(Name), 0.0);
			return Value;
		}
	}

private:

	TMap<FString, int64> IntTotals;
	TMap<FString, double> RealTotals;

} static GDeltaTracking;

////////////////////////////////////////////////////////////////////////////////
// TRACE STATS

#if COUNTERSTRACE_ENABLED
	using FCounterInt		= FCountersTrace::FCounterInt;
	using FCounterAtomicInt = FCountersTrace::FCounterAtomicInt;
#else
	template <typename Type>
	struct TCounterInt
	{
		TCounterInt(...)  {}
		void Set(int64 i) { V = i; }
		void Add(int64 d) { V += d; }
		int64 Get() const { return V;}
		Type V = 0;
	};
	using FCounterInt		= TCounterInt<int64>;
	using FCounterAtomicInt = TCounterInt<std::atomic<int64>>;
#endif 

// iorequest stats
FCounterInt				GIoRequestCount(TEXT("Ias/IoRequestCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GIoRequestReadCount(TEXT("Ias/IoRequestReadCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GIoRequestReadBytes(TEXT("Ias/IoRequestReadBytes"), TraceCounterDisplayHint_Memory);
FCounterInt				GIoRequestCancelCount(TEXT("Ias/IoRequestCancelCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GIoRequestErrorCount(TEXT("Ias/IoRequestErrorCount"), TraceCounterDisplayHint_None);
// cache stats
FCounterAtomicInt		GCacheErrorCount(TEXT("Ias/CacheErrorCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GCacheDecodeErrorCount(TEXT("Ias/CacheDecodeErrorCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GCacheGetCount(TEXT("Ias/CacheGetCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GCachePutCount(TEXT("Ias/CachePutCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GCachePutExistingCount(TEXT("Ias/CachePutExistingCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GCachePutRejectCount(TEXT("Ias/CachePutRejectCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GCacheCachedBytes(TEXT("Ias/CacheCachedBytes"), TraceCounterDisplayHint_Memory);
FCounterAtomicInt		GCacheWrittenBytes(TEXT("Ias/CacheWrittenBytes"), TraceCounterDisplayHint_Memory);
int64					GCacheMaxBytes = 0;
FCounterAtomicInt		GCachePendingBytes(TEXT("Ias/CachePendingBytes"), TraceCounterDisplayHint_Memory);
FCounterAtomicInt		GCacheReadBytes(TEXT("Ias/CacheReadBytes"), TraceCounterDisplayHint_Memory);
FCounterAtomicInt		GCacheRejectBytes(TEXT("Ias/CachePutRejectBytes"), TraceCounterDisplayHint_Memory);
// http stats
bool					GHttpDistributedEndpointResolved = false;
FCounterInt				GHttpConnectCount(TEXT("Ias/HttpConnectCount"), TraceCounterDisplayHint_None);
FCounterInt				GHttpDisconnectCount(TEXT("Ias/HttpDisconnectCount"), TraceCounterDisplayHint_None);
FCounterInt				GHttpGetCount(TEXT("Ias/HttpGetCount"), TraceCounterDisplayHint_None);
FCounterInt				GHttpErrorCount(TEXT("Ias/HttpErrorCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GHttpDecodeErrorCount(TEXT("Ias/HttpDecodeErrorCount"), TraceCounterDisplayHint_None);
FCounterInt				GHttpRetryCount(TEXT("Ias/HttpRetryCount"), TraceCounterDisplayHint_None);
FCounterInt				GHttpCancelCount(TEXT("Ias/HttpCancelCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GHttpPendingCount(TEXT("Ias/HttpPendingCount"), TraceCounterDisplayHint_None);
FCounterInt				GHttpInflightCount(TEXT("Ias/HttpInflightCount"), TraceCounterDisplayHint_None);
FCounterInt				GHttpDownloadedBytes(TEXT("Ias/HttpDownloadedBytes"), TraceCounterDisplayHint_Memory);
FCounterInt				GHttpBandwidthMpbs(TEXT("Ias/HttpBandwidthMbps"), TraceCounterDisplayHint_None);
FCounterInt				GHttpDurationMs(TEXT("Ias/HttpDurationMs"), TraceCounterDisplayHint_None);
FCounterInt				GHttpDurationMsAvg(TEXT("Ias/HttpDurationMsAvg"), TraceCounterDisplayHint_None);
FCounterInt				GHttpDurationMsMax(TEXT("Ias/HttpDurationMsMax"), TraceCounterDisplayHint_None);
int64					GHttpDurationMsSum = 0;
constexpr int64			GHttpHistoryCount = 16;
int64					GHttpHistoryDuration[GHttpHistoryCount] = {};
int64					GHttpHistoryBytes[GHttpHistoryCount] = {};
int64					GHttpHistoryTotalDuration = 0;
int64					GHttpHistoryTotalBytes = 0;
int64 					GHttpHistoryIndex = 0;
static uint32			GHttpCdnCacheHit = 0;
static uint32			GHttpCdnCacheMiss = 0;
static uint32			GHttpCdnCacheUnknown = 0;

////////////////////////////////////////////////////////////////////////////////
// CSV STATS
CSV_DEFINE_CATEGORY(Ias, true);
// iorequest per frame stats
CSV_DEFINE_STAT(Ias, FrameIoRequestCount);
CSV_DEFINE_STAT(Ias, FrameIoRequestReadCount);
CSV_DEFINE_STAT(Ias, FrameIoRequestReadMB);
CSV_DEFINE_STAT(Ias, FrameIoRequestCancelCount);
CSV_DEFINE_STAT(Ias, FrameIoRequestErrorCount);
// cache stat totals
CSV_DEFINE_STAT(Ias, CacheGetCount);
CSV_DEFINE_STAT(Ias, CacheErrorCount);
CSV_DEFINE_STAT(Ias, CachePutCount);
CSV_DEFINE_STAT(Ias, CachePutExistingCount);
CSV_DEFINE_STAT(Ias, CachePutRejectCount);
CSV_DEFINE_STAT(Ias, CacheCachedMB);
CSV_DEFINE_STAT(Ias, CacheWrittenMB);
CSV_DEFINE_STAT(Ias, CacheReadMB);
CSV_DEFINE_STAT(Ias, CacheRejectedMB);
// http stat totals
CSV_DEFINE_STAT(Ias, HttpGetCount);
CSV_DEFINE_STAT(Ias, HttpRetryCount);
CSV_DEFINE_STAT(Ias, HttpCancelCount);
CSV_DEFINE_STAT(Ias, HttpErrorCount);
CSV_DEFINE_STAT(Ias, HttpPendingCount);
CSV_DEFINE_STAT(Ias, HttpDownloadedMB);
CSV_DEFINE_STAT(Ias, HttpBandwidthMpbs);
CSV_DEFINE_STAT(Ias, HttpDurationMsAvg);
CSV_DEFINE_STAT(Ias, HttpDurationMsMax);

////////////////////////////////////////////////////////////////////////////////
// TRACE STATS IAD
FIncrementalVariance	GInstallCacheHitRatio;
FCounterAtomicInt		GTotalInstallCount(TEXT("Iad/InstallCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GTotalInstallErrorCount(TEXT("Iad/InstallErrorCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GTotalMissingChunkInstallErrorCount(TEXT("Iad/MissingChunkInstallErrorCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GTotalWriteErrorInstallErrorCount(TEXT("Iad/WriteErrorInstallErrorCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GInflightInstallCount(TEXT("Iad/InflightInstallCount"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GTotalDownloadedChunkCount(TEXT("Iad/DownloadedChunks"), TraceCounterDisplayHint_None);
FCounterAtomicInt		GTotalDownloadedChunkBytes(TEXT("Iad/DownloadedBytes"), TraceCounterDisplayHint_Memory);
FCounterAtomicInt		GTotalInstallDurationMs(TEXT("Iad/TotalInstallDurationMs"), TraceCounterDisplayHint_None);
//FCounterAtomicFloat	GAvgInstallCacheHitRatio(TEXT("Iad/AvgInstallCacheHitRatio"), TraceCounterDisplayHint_None);

////////////////////////////////////////////////////////////////////////////////
static FOnDemandIoBackendStats* GStatistics = nullptr;
static FDelegateHandle GStatisticsEndFrameDelegateHandle;
static FDelegateHandle GStatisticsOnScreenDelegateHandle;

FOnDemandIoBackendStats::FOnDemandIoBackendStats(FBackendStatus& InStatus)
	: BackendStatus(InStatus)
{
	static constexpr float OneOver1024 = 1.0f / 1024.0f;

	check(GStatistics == nullptr);
	GStatistics = this;
	GStatisticsEndFrameDelegateHandle = FCoreDelegates::OnEndFrame.AddLambda([this]()
	{
		// cache stat totals
		int32 CGetCount = int32(GCacheGetCount.Get());
		int32 CErrorCount = int32(GCacheErrorCount.Get());
		int32 CPutCount = int32(GCachePutCount.Get());
		int32 CPutExistingCount = int32(GCachePutExistingCount.Get());
		int32 CPutRejectCount = int32(GCachePutRejectCount.Get());
		float CCachedKiB = (float)GCacheCachedBytes.Get() * OneOver1024;
		float CWrittenKiB = (float)GCacheWrittenBytes.Get() * OneOver1024;
		float CReadKiB = (float)GCacheReadBytes.Get() * OneOver1024;
		float CRejectedKiB = (float)GCacheRejectBytes.Get() * OneOver1024;
		CSV_CUSTOM_STAT_DEFINED(CacheGetCount, CGetCount, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(CacheErrorCount, CErrorCount, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(CachePutCount, CPutCount, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(CachePutExistingCount, CPutExistingCount, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(CachePutRejectCount, CPutRejectCount, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(CacheCachedMB, CCachedKiB * OneOver1024, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(CacheWrittenMB, CWrittenKiB * OneOver1024, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(CacheReadMB, CReadKiB * OneOver1024, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(CacheRejectedMB, CRejectedKiB * OneOver1024, ECsvCustomStatOp::Set);

		// http stat totals
		int32 HGetCount = int32(GHttpGetCount.Get());
		int32 HRetryCount = int32(GHttpRetryCount.Get());
		int32 HCancelCount = int32(GHttpCancelCount.Get());
		int32 HErrorCount = int32(GHttpErrorCount.Get());
		int32 HPendingCount = int32(GHttpPendingCount.Get());
		float HDownloadedKiB = (float)GHttpDownloadedBytes.Get() * OneOver1024;
		int32 HBandwidthMpbs = int32(GHttpBandwidthMpbs.Get());
		int32 HDurationMsAvg = int32(GHttpDurationMsAvg.Get());
		int32 HDurationMsMax = int32(GHttpDurationMsMax.Get());
		CSV_CUSTOM_STAT_DEFINED(HttpGetCount, HGetCount, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(HttpCancelCount, HCancelCount, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(HttpErrorCount, HErrorCount, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(HttpPendingCount, HPendingCount, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(HttpDownloadedMB, HDownloadedKiB * OneOver1024, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(HttpBandwidthMpbs, HBandwidthMpbs, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(HttpDurationMsAvg, HDurationMsAvg, ECsvCustomStatOp::Set);
		CSV_CUSTOM_STAT_DEFINED(HttpDurationMsMax, HDurationMsMax, ECsvCustomStatOp::Set);

		if (GIasStatisticsLogInterval > 0.f)
		{
			static double LastLogTime = 0.0;
			if (double Time = FPlatformTime::Seconds(); Time - LastLogTime > (double)GIasStatisticsLogInterval)
			{
				if (BackendStatus.IsCacheEnabled())
				{
					UE_LOG(LogIas, Log, TEXT("CacheStats: CachedKiB=%d, WrittenKiB=%d, ReadKiB=%d, RejectedKiB=%d, Get=%d, Error=%d, Put=%d, PutReject=%d, PutExisting=%d"),
						(int32)CCachedKiB, (int32)CWrittenKiB, (int32)CReadKiB, (int32)CRejectedKiB, CGetCount, CErrorCount, CPutCount, CPutRejectCount, CPutExistingCount);
				}
				else
				{
					UE_LOG(LogIas, Log, TEXT("CacheStats: Disabled"));
				}

				UE_LOG(LogIas, Log, TEXT("HttpStats: DownloadedKiB=%d, Get=%d, Retry=%d, Cancel=%d, Error=%d, CurPending=%d, CurDurationMsAvg=%d, CurDurationMsMax=%d"),
					(int32)HDownloadedKiB, HGetCount, HRetryCount, HCancelCount, HErrorCount, HPendingCount, HDurationMsAvg, HDurationMsMax);

				{
					const uint64 TotalInstallCount		= GTotalInstallCount.Get();
					const uint64 TotalInstallDurationMs	= GTotalInstallDurationMs.Get();
					const uint64 TotalDownloadedBytes	= GTotalDownloadedChunkBytes.Get();
					uint64 AvgInstallDurationMs			= 0;
					double ThroughputKbitPerSec			= 0.0;

					if (TotalInstallCount > 0)
					{
						AvgInstallDurationMs	= TotalInstallDurationMs / TotalInstallCount;
						ThroughputKbitPerSec	= (double(TotalDownloadedBytes * 8)  / (double(TotalInstallDurationMs) / 1000.0)) / 1000.0;
					}

					UE_LOG(LogIoStoreOnDemand, Log, TEXT("IadStats: InstallCount=%llu, Downloaded=%d KiB, Throughput=%d kbit/s, AvgInstallDuration=%d ms, AvgCacheHitRatio=%d %%"),
						TotalInstallCount, int32(TotalDownloadedBytes / 1024), int32(ThroughputKbitPerSec), AvgInstallDurationMs, int32(GInstallCacheHitRatio.GetMean() * 100.0));
				}
				LastLogTime = Time;
			}
		}
	});

#if UE_ENABLE_ONSCREEN_STATISTICS
	GStatisticsOnScreenDelegateHandle = FCoreDelegates::OnGetOnScreenMessages.AddLambda(
		[this] (FCoreDelegates::FSeverityMessageMap& Out)
		{
			if (!GIasDisplayOnScreenStatistics)
			{
				return;
			}

			{
				TStringBuilder<256> BackendStatusText;
				BackendStatusText << TEXT("IAS Backend Status: ");
				BackendStatus.ToString(BackendStatusText);

				Out.Add(FCoreDelegates::EOnScreenMessageSeverity::Info, FText::FromStringView(BackendStatusText.ToView()));
			}

			FHostGroupManager::Get().ForEachHostGroup([&Out](const FIASHostGroup& HostGroup)
			{
				FCoreDelegates::EOnScreenMessageSeverity Verbosity = FCoreDelegates::EOnScreenMessageSeverity::Info;
				TStringBuilder<256> Text;
				Text << TEXT("IAS HostGroup [") << HostGroup.GetName() << TEXT("] ");

				if (HostGroup.IsConnected())
				{
					Text << HostGroup.GetPrimaryHostUrl();
					Text << TEXT(" (") << HostGroup.GetPrimaryHostIndex() << TEXT("/") << HostGroup.GetHostUrls().Num() << TEXT(")");
				}
				else if (HostGroup.IsResolved())
				{
					Text << TEXT("Resolving...");
				}
				else
				{
					Text << TEXT("Disconnected");
					Verbosity = FCoreDelegates::EOnScreenMessageSeverity::Error;
				}

				Out.Add(Verbosity, FText::FromStringView(Text.ToView()));
			});

			TStringBuilder<256> CachingText;
			if (BackendStatus.IsCacheEnabled())
			{
				CachingText << TEXT("Cached: ") << FText::AsMemory(GCacheCachedBytes.Get()).ToString();
				CachingText << TEXT(" | Rejected: ") << FText::AsMemory(GCacheRejectBytes.Get()).ToString();
				CachingText << TEXT(" | Read: ") << FText::AsMemory(GCacheReadBytes.Get()).ToString();
				CachingText << TEXT(" (") << GCacheGetCount.Get() << TEXT(")");
			}
			else
			{
				CachingText = TEXTVIEW("Caching Disabled");
			}

			TStringBuilder<256> Builder;
			Builder.Appendf(
				TEXT("IAS Backend Stats:   %s | Downloaded: %s (%d) Avg %d ms | Retries: %d | Pending: %d"),
				CachingText.ToString(),
				*FText::AsMemory(GHttpDownloadedBytes.Get()).ToString(),
				GHttpGetCount.Get(),
				GHttpDurationMsAvg.Get(),
				GHttpRetryCount.Get(),
				GHttpPendingCount.Get()
			);

			Out.Add(FCoreDelegates::EOnScreenMessageSeverity::Info, FText::FromStringView(Builder.ToView()));

			{
				Builder.Reset();
				Builder << TEXT("IAS CDN: Hit/Miss/NoHdr: ");

				Builder << GHttpCdnCacheHit;
				Builder << TEXT("/") << GHttpCdnCacheMiss;
				Builder << TEXT("/") << GHttpCdnCacheUnknown;

				if (uint32 Total = GHttpCdnCacheHit + GHttpCdnCacheMiss + GHttpCdnCacheUnknown; Total)
				{
					auto AsPercent = [Total] (uint32 Value) { return (Value * 100 + (Total >> 1)) / Total; };
					Builder << TEXT(" - ") << AsPercent(GHttpCdnCacheHit);
					Builder << TEXT("%/") << AsPercent(GHttpCdnCacheMiss);
					Builder << TEXT("%/") << AsPercent(GHttpCdnCacheUnknown);
					Builder << TEXT("%");
				}

				Out.Add(FCoreDelegates::EOnScreenMessageSeverity::Info, FText::FromStringView(Builder.ToView()));
			}

			if (GHttpDecodeErrorCount.Get() > 0 || GCacheDecodeErrorCount.Get() > 0 || GHttpErrorCount.Get() > 0)
			{
				Builder.Reset();
				Builder.Appendf(TEXT("IAS Errors: Cache Decode: %d | Http Decode: %d | Http: %d"),
					GCacheDecodeErrorCount.Get(),
					GHttpDecodeErrorCount.Get(),
					GHttpErrorCount.Get()
				);

				Out.Add(FCoreDelegates::EOnScreenMessageSeverity::Error, FText::FromStringView(Builder.ToView()));
			}
		});
#endif // UE_ENABLE_ONSCREEN_STATISTICS
}

FOnDemandIoBackendStats::~FOnDemandIoBackendStats()
{
	FCoreDelegates::OnEndFrame.Remove(GStatisticsEndFrameDelegateHandle);
	FCoreDelegates::OnGetOnScreenMessages.Remove(GStatisticsOnScreenDelegateHandle);
	GStatistics = nullptr;
}

FOnDemandIoBackendStats* FOnDemandIoBackendStats::Get()
{
	return GStatistics;
}

void FOnDemandIoBackendStats::ReportGeneralAnalytics(TArray<FAnalyticsEventAttribute>& OutAnalyticsArray) const
{
	// Note that this analytics section is not optional, if we are reporting analytics then we report this section
	// first. This means we can use the values here to determine if an analytics payload contains ondemand data or
	// not since with the current system we are unable to specify our own analytics payload.

	AppendAnalyticsEventAttributeArray(OutAnalyticsArray
		, TEXT("IasHttpDistributedEndpointResolved"), GHttpDistributedEndpointResolved
		, TEXT("IasHttpHasEverConnected"), GHttpConnectCount.Get() > 0 // Report if the system has ever actually managed to make a connection
	);
}

void FOnDemandIoBackendStats::ReportEndPointAnalytics(TArray<FAnalyticsEventAttribute>& OutAnalyticsArray) const
{
	// We use this macro with counters that are used elsewhere meaning we can't just reset them
	// each time we send an analytics payload. The macro will track the running total and only
	// pass on the delta to the analytics array since the last time this method was called.
#define TRACK_DELTA(Name, Value) TEXT(Name), GDeltaTracking.Get(TEXTVIEW(Name), Value)

	if (GIasReportHttpAnalyticsEnabled)
	{
		const int64 ByteCount = GDeltaTracking.Get(TEXTVIEW("IasHttpDownloadedBytes"), GHttpDownloadedBytes.Get());
		const int64 GetCount = GDeltaTracking.Get(TEXTVIEW("IasHttpGetCount"), GHttpGetCount.Get());

		const double DataRateBPS = GHttpDurationMsSum > 0 ? static_cast<double>(ByteCount) / (static_cast<double>(GHttpDurationMsSum) / 1000.0) : 0.0;
		const double DurationMean = GetCount ? static_cast<double>(GHttpDurationMsSum) / static_cast<double>(GetCount) : 0.0;

		AppendAnalyticsEventAttributeArray(OutAnalyticsArray
			,TRACK_DELTA("IasHttpErrorCount", GHttpErrorCount.Get())
			,TRACK_DELTA("IasHttpDecodeErrors", GHttpDecodeErrorCount.Get())
			,TRACK_DELTA("IasHttpRetryCount", GHttpRetryCount.Get())
			,TEXT("IasHttpGetCount"), GetCount
			,TEXT("IasHttpDownloadedBytes"), ByteCount
			,TEXT("IasHttpDurationMean"), DurationMean
			,TEXT("IasHttpDurationSum"), GHttpDurationMsSum
			,TEXT("IasHttpDataRateMean"), DataRateBPS
		);
	}

	if (GIasReportCacheAnalyticsEnabled)
	{
		const int64 CacheTotalCount = GCacheGetCount.Get() + GCachePutCount.Get();
		const float CacheUsagePercent = GCacheMaxBytes > 0 ? 100.f * (float(GCacheCachedBytes.Get()) / float(GCacheMaxBytes)) : 0.f;

		AppendAnalyticsEventAttributeArray(OutAnalyticsArray

			,TEXT("IasCacheEnabled"), BackendStatus.IsCacheEnabled()

			,TRACK_DELTA("IasCacheTotalCount", CacheTotalCount)
			,TRACK_DELTA("IasCacheErrorCount", GCacheErrorCount.Get())
			,TRACK_DELTA("IasCacheDecodeErrors", GCacheDecodeErrorCount.Get())
			,TRACK_DELTA("IasCacheGetCount", GCacheGetCount.Get())
			,TRACK_DELTA("IasCachePutCount", GCachePutCount.Get())

			,TEXT("IasCacheCachedBytes"), GCacheCachedBytes.Get()
			,TEXT("IasCacheMaxBytes"), GCacheMaxBytes
			,TEXT("IasCacheUsagePercent"), CacheUsagePercent

			,TRACK_DELTA("IasCacheWriteBytes", GCacheWrittenBytes.Get())
			,TRACK_DELTA("IasCacheReadBytes", GCacheReadBytes.Get())
			,TRACK_DELTA("IasCacheRejectBytes", GCacheRejectBytes.Get())
		);

		// These values we can just reset as they are only being used with analytics
		GHttpDurationMsSum = 0;
	}

#undef TRACK_DELTA
}


class FAnalyticsRecording : public IAnalyticsRecording
{
public:
	FAnalyticsRecording() = delete;

	FAnalyticsRecording(const FBackendStatus& InBackendStatus)
		: BackendStatus(InBackendStatus)
	{

	}

	virtual ~FAnalyticsRecording() = default;

private:

	void StopRecording() override
	{
		if (!bRecording)
		{
			return;
		}
	
		Http.ErrorCount.Stop();
		Http.DecodeErrorCount.Stop();
		Http.RetryCount.Stop();
		Http.GetCount.Stop();
		Http.DownloadedBytes.Stop();
		Http.TotalDuration.Stop();
		
		Cache.ErrorCount.Stop();
		Cache.DecodeErrorCount.Stop();
		Cache.GetCount.Stop();
		Cache.PutCount.Stop();

		Cache.WrittenBytes.Stop();
		Cache.ReadBytes.Stop();
		Cache.RejectBytes.Stop();

		bRecording = false;
	}

	void Report(TArray<FAnalyticsEventAttribute>& OutAnalyticsArray) const override
	{
		// Report if the system has ever actually managed to make a connection
		AppendAnalyticsEventAttributeArray(OutAnalyticsArray
			,TEXT("IasHttpDistributedEndpointResolved"), GHttpDistributedEndpointResolved
			,TEXT("IasHttpHasEverConnected"), GHttpConnectCount.Get() > 0
		);

		if (GIasReportHttpAnalyticsEnabled)
		{
			const double DataRateBPS = Http.TotalDuration.GetValue() > 0 ? static_cast<double>(Http.DownloadedBytes.GetValue()) / (static_cast<double>(Http.TotalDuration.GetValue()) / 1000.0) : 0.0;
			const double DurationMean = Http.GetCount.GetValue() ? static_cast<double>(Http.TotalDuration.GetValue()) / static_cast<double>(Http.GetCount.GetValue()) : 0.0;

			AppendAnalyticsEventAttributeArray(OutAnalyticsArray
				, TEXT("IasHttpErrorCount"), Http.ErrorCount.GetValue()
				, TEXT("IasHttpDecodeErrorCount"), Http.DecodeErrorCount.GetValue()
				, TEXT("IasHttpRetryCount"), Http.RetryCount.GetValue()
				, TEXT("IasHttpGetCount"), Http.GetCount.GetValue()
				, TEXT("IasHttpDownloadedBytes"), Http.DownloadedBytes.GetValue()
				, TEXT("IasHttpDurationMean"), DurationMean
				, TEXT("IasHttpDurationSum"), Http.TotalDuration.GetValue()
				, TEXT("IasHttpDataRateMean"), DataRateBPS
			);
		}

		if (GIasReportCacheAnalyticsEnabled)
		{
			const float CacheUsagePercent = GCacheMaxBytes > 0 ? 100.f * (float(GCacheCachedBytes.Get()) / float(GCacheMaxBytes)) : 0.f;

			AppendAnalyticsEventAttributeArray(OutAnalyticsArray

				, TEXT("IasCacheEnabled"), this->BackendStatus.IsCacheEnabled()
				, TEXT("IasCacheMaxBytes"), GCacheMaxBytes
				, TEXT("IasCacheCachedBytes"), GCacheCachedBytes.Get()
				, TEXT("IasCacheUsagePercent"), CacheUsagePercent

				, TEXT("IasCacheErrorCount"), Cache.ErrorCount.GetValue()
				, TEXT("IasCacheDecodeErrorCount"), Cache.DecodeErrorCount.GetValue()
				, TEXT("IasCacheGetCount"), Cache.GetCount.GetValue()
				, TEXT("IasCachePutCount"), Cache.PutCount.GetValue()

				, TEXT("IasCacheWriteBytes"), Cache.WrittenBytes.GetValue()
				, TEXT("IasCacheReadBytes"), Cache.ReadBytes.GetValue()
				, TEXT("IasCacheRejectBytes"), Cache.RejectBytes.GetValue()
			);
		}
	}

private:

	/** This wrapper class allows us to treat raw integer types and FCounter types  as the same thing */
	//template<typename CounterType, CounterType& Counter, int32 INDEX = -1>
	template<typename CounterType, const CounterType& Counter, int32 INDEX = -1>
	struct FTrackedValue
	{
		FTrackedValue()
		{
			Value = GetCurrentValue();
		}

		void Stop()
		{
			Value = GetCurrentValue() - Value;
			bRecording = false;
		}

		int64 GetValue() const
		{
			if (bRecording)
			{
				return GetCurrentValue() - Value;
			}
			else
			{
				return Value;
			}
		}

	private:

		template <
			typename U = CounterType
			UE_REQUIRES(!std::is_integral_v<U>)
		>
		int64 GetCurrentValue() const
		{
			return Counter.Get();
		}

		template <
			typename U = CounterType
			UE_REQUIRES(std::is_integral_v<U>)
		>
		int64 GetCurrentValue() const
		{
			return Counter;
		}

		int64 Value;
		bool bRecording = true;
	};

	/** Http Stats */
	struct FHttpStats
	{
		FTrackedValue<FCounterInt, GHttpErrorCount>				ErrorCount;
		FTrackedValue<FCounterAtomicInt, GHttpDecodeErrorCount> DecodeErrorCount;
		FTrackedValue<FCounterInt, GHttpRetryCount>				RetryCount;
		FTrackedValue<FCounterInt, GHttpGetCount>				GetCount;
		FTrackedValue<FCounterInt, GHttpDownloadedBytes>		DownloadedBytes;
		FTrackedValue<int64, GHttpDurationMsSum>				TotalDuration;
		
	} Http;

	/** Cache Stats */
	struct FCacheStats
	{
		FTrackedValue<FCounterAtomicInt, GCacheErrorCount>			ErrorCount;
		FTrackedValue<FCounterAtomicInt, GCacheDecodeErrorCount>	DecodeErrorCount;
		FTrackedValue<FCounterAtomicInt, GCacheGetCount>			GetCount;
		FTrackedValue<FCounterAtomicInt, GCachePutCount>			PutCount;

		FTrackedValue<FCounterAtomicInt, GCacheWrittenBytes>		WrittenBytes;
		FTrackedValue<FCounterAtomicInt, GCacheReadBytes>			ReadBytes;
		FTrackedValue<FCounterAtomicInt, GCacheRejectBytes>			RejectBytes;
	} Cache;

	const FBackendStatus& BackendStatus;
	bool bRecording = true;
};

TUniquePtr<IAnalyticsRecording> FOnDemandIoBackendStats::StartAnalyticsRecording() const
{
	TUniquePtr<FAnalyticsRecording> Recording = MakeUnique<FAnalyticsRecording>(BackendStatus);
	return Recording;
}

void FOnDemandIoBackendStats::OnIoRequestEnqueue()
{
	GIoRequestCount.Add(1);
	CSV_CUSTOM_STAT_DEFINED(FrameIoRequestCount, int32(GIoRequestCount.Get()), ECsvCustomStatOp::Set);
}

void FOnDemandIoBackendStats::OnIoRequestComplete(uint64 Size, uint64 Duration)
{
	GIoRequestReadCount.Add(1);
	GIoRequestReadBytes.Add(Size);

	CSV_CUSTOM_STAT_DEFINED(FrameIoRequestReadCount, int32(GIoRequestReadCount.Get()), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT_DEFINED(FrameIoRequestReadMB, BytesToApproxMB(GIoRequestReadBytes.Get()), ECsvCustomStatOp::Set);
}

void FOnDemandIoBackendStats::OnIoRequestCancel()
{
	GIoRequestCancelCount.Add(1);
	CSV_CUSTOM_STAT_DEFINED(FrameIoRequestCancelCount, int32(GIoRequestCancelCount.Get()), ECsvCustomStatOp::Set);
}

void FOnDemandIoBackendStats::OnIoRequestError()
{
	GIoRequestErrorCount.Add(1);
	CSV_CUSTOM_STAT_DEFINED(FrameIoRequestErrorCount, int32(GIoRequestErrorCount.Get()), ECsvCustomStatOp::Set);
}

void FOnDemandIoBackendStats::OnCacheError()
{
	GCacheErrorCount.Add(1);
}

void FOnDemandIoBackendStats::OnCacheDecodeError()
{
	GCacheDecodeErrorCount.Add(1);
}

void FOnDemandIoBackendStats::OnCacheGet(uint64 DataSize)
{
	GCacheGetCount.Add(1);
	GCacheReadBytes.Add(DataSize);
}

void FOnDemandIoBackendStats::OnCachePut()
{
	GCachePutCount.Add(1);
}

void FOnDemandIoBackendStats::OnCachePutExisting(uint64 /*DataSize*/)
{
	GCachePutExistingCount.Add(1);
}

void FOnDemandIoBackendStats::OnCachePutReject(uint64 DataSize)
{
	GCachePutRejectCount.Add(1);
	GCacheRejectBytes.Add(DataSize);
}

void FOnDemandIoBackendStats::OnCachePendingBytes(uint64 TotalSize)
{
	GCachePendingBytes.Set(TotalSize);
}

void FOnDemandIoBackendStats::OnCachePersistedBytes(uint64 TotalSize)
{
	GCacheCachedBytes.Set(TotalSize);
}

void FOnDemandIoBackendStats::OnCacheWriteBytes(uint64 WriteSize)
{
	GCacheWrittenBytes.Add(WriteSize);
}

void FOnDemandIoBackendStats::OnCacheSetMaxBytes(uint64 TotalSize)
{
	GCacheMaxBytes = TotalSize;
}

void FOnDemandIoBackendStats::OnHttpDistributedEndpointResolved()
{
	GHttpDistributedEndpointResolved = true;
}

void FOnDemandIoBackendStats::OnHttpConnected()
{
	GHttpConnectCount.Add(1);
}

void FOnDemandIoBackendStats::OnHttpDisconnected()
{
	GHttpDisconnectCount.Add(1);
}

void FOnDemandIoBackendStats::OnHttpEnqueue()
{
	GHttpPendingCount.Add(1);
}

void FOnDemandIoBackendStats::OnHttpDequeue()
{
	GHttpInflightCount.Add(1);
}

void FOnDemandIoBackendStats::OnHttpGet(uint64 SizeBytes, uint64 DurationMs)
{
	GHttpPendingCount.Add(-1);
	GHttpInflightCount.Add(-1);
	GHttpGetCount.Add(1);
	GHttpDownloadedBytes.Add(SizeBytes);
	GHttpDurationMsSum += DurationMs;
	GHttpDurationMs.Set(DurationMs);

	int64 OldDuration = GHttpHistoryDuration[GHttpHistoryIndex];
	int64 NewDuration = (int64)DurationMs;
	
	GHttpHistoryTotalDuration -= OldDuration;
	GHttpHistoryTotalDuration += NewDuration;
	GHttpHistoryDuration[GHttpHistoryIndex] = NewDuration;

	GHttpHistoryTotalBytes -= GHttpHistoryBytes[GHttpHistoryIndex];
	GHttpHistoryTotalBytes += SizeBytes;
	GHttpHistoryBytes[GHttpHistoryIndex] = SizeBytes;

	GHttpBandwidthMpbs.Set((GHttpHistoryTotalBytes*8)/(GHttpHistoryTotalDuration+1)/1000);
	GHttpDurationMsAvg.Set(GHttpHistoryTotalDuration/GHttpHistoryCount);

	if (NewDuration > GHttpDurationMsMax.Get())
	{
		GHttpDurationMsMax.Set(NewDuration);
	}
	else if (OldDuration == GHttpDurationMsMax.Get())
	{
		GHttpDurationMsMax.Set(*Algo::MaxElement(GHttpHistoryDuration));
	}

	GHttpHistoryIndex = (GHttpHistoryIndex + 1) % GHttpHistoryCount;
}

void FOnDemandIoBackendStats::OnHttpCancel()
{
	GHttpInflightCount.Add(-1);
	GHttpPendingCount.Add(-1);
	GHttpCancelCount.Add(1);
}

void FOnDemandIoBackendStats::OnHttpRetry()
{
	GHttpRetryCount.Add(1);
}

void FOnDemandIoBackendStats::OnHttpError()
{
	GHttpPendingCount.Add(-1);
	GHttpInflightCount.Add(-1);
	GHttpErrorCount.Add(1);
}

void FOnDemandIoBackendStats::OnHttpDecodeError()
{
	GHttpDecodeErrorCount.Add(1);
}

void FOnDemandIoBackendStats::OnHttpCdnCacheReply(int32 Reply)
{
	switch (Reply)
	{
	case -1:	GHttpCdnCacheUnknown += 1;	break;	
	case 0:		GHttpCdnCacheMiss += 1;		break;
	default:	GHttpCdnCacheHit += 1;		break;
	}
}

////////////////////////////////////////////////////////////////////////////////
void FOnDemandContentInstallerStats::OnRequestEnqueued()
{
	GInflightInstallCount.Add(1);
}

void FOnDemandContentInstallerStats::OnRequestCompleted(
		uint64 RequestedChunkCount,
		uint64 RequestedBytes,
		uint64 DownloadedChunkCount,
		uint64 DownloadedBytes,
		double CacheHitRatio,
		uint64 DurationCycles,
		EIoErrorCode ErrorCode) 
{
	if (RequestedChunkCount == 0)
	{
		return;
	}

	GInflightInstallCount.Add(-1);
	if (ErrorCode != EIoErrorCode::Ok)
	{
		if (ErrorCode == EIoErrorCode::UnknownChunkID || ErrorCode == EIoErrorCode::NotFound)
		{
			GTotalMissingChunkInstallErrorCount.Add(1);
		}
		else if (ErrorCode == EIoErrorCode::WriteError)
		{
			GTotalWriteErrorInstallErrorCount.Add(1);
		}
		GTotalInstallErrorCount.Add(1);
	}
	GTotalInstallCount.Add(1);
	GTotalDownloadedChunkCount.Add(DownloadedChunkCount);
	GTotalDownloadedChunkBytes.Add(DownloadedBytes);
	GTotalInstallDurationMs.Add(uint64(FPlatformTime::ToMilliseconds64(DurationCycles)));
	GInstallCacheHitRatio.Increment(CacheHitRatio);
	//GAvgInstallCacheHitRatio.Set(GInstallCacheHitRatio.GetMean());
}

} // namespace UE::IoStore

#undef UE_ENABLE_ONSCREEN_STATISTICS

#endif // IAS_WITH_STATISTICS
