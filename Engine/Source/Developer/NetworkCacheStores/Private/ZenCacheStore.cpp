// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/AnyOf.h"
#include "Algo/Compare.h"
#include "Async/UniqueLock.h"
#include "BatchView.h"
#include "Containers/AnsiString.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataChunk.h"
#include "DerivedDataConfig.h"
#include "DerivedDataHttpRequestQueue.h"
#include "DerivedDataPrivate.h"
#include "DerivedDataRequest.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataSerialization.h"
#include "Experimental/ZenServerInterface.h"
#include "Experimental/ZenStatistics.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Http/HttpClient.h"
#include "Http/HttpHostBuilder.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Optional.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryPackage.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/LargeMemoryWriter.h"
#include "String/LexFromString.h"
#include "Tasks/TimedTaskEvent.h"
#include "Templates/Function.h"
#include "ZenAsyncCbPackageReceiver.h"
#include "ZenBackendUtils.h"
#include "ZenCbPackageReceiver.h"
#include "ZenSerialization.h"

TRACE_DECLARE_ATOMIC_INT_COUNTER(ZenDDC_Get, TEXT("ZenDDC Get"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(ZenDDC_GetHit, TEXT("ZenDDC Get Hit"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(ZenDDC_Put, TEXT("ZenDDC Put"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(ZenDDC_PutHit, TEXT("ZenDDC Put Hit"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(ZenDDC_BytesReceived, TEXT("ZenDDC Bytes Received"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(ZenDDC_BytesSent, TEXT("ZenDDC Bytes Sent"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(ZenDDC_CacheRecordRequestCountInFlight, TEXT("ZenDDC CacheRecord Request Count"));
TRACE_DECLARE_ATOMIC_INT_COUNTER(ZenDDC_ChunkRequestCountInFlight, TEXT("ZenDDC Chunk Request Count"));

static TAutoConsoleVariable<bool> CVarZenCacheLimitSandboxProcessLifetime(
	TEXT("zen.cache.limitsandboxprocesslifetime"),
	true,
	TEXT("When true, Zen server process for sandbox cache instances will be shut down when the process which started it exits. When false, process will persist.\n")
	TEXT("Default: true"),
	ECVF_ReadOnly);

namespace UE::DerivedData
{
// Defined in HttpCacheStore.cpp
FString ParseConfigParamWithOverrides(FStringView NodeName, FStringView Config, const TCHAR* ParamName, FStringView ExistingValue, bool bIsSecret);

template<typename T>
void ForEachBatch(const int32 BatchSize, const int32 TotalCount, T&& Fn)
{
	check(BatchSize > 0);

	if (TotalCount > 0)
	{
		const int32 BatchCount = FMath::DivideAndRoundUp(TotalCount, BatchSize);
		const int32 Last = TotalCount - 1;

		for (int32 BatchIndex = 0; BatchIndex < BatchCount; BatchIndex++)
		{
			const int32 BatchFirstIndex	= BatchIndex * BatchSize;
			const int32 BatchLastIndex	= FMath::Min(BatchFirstIndex + BatchSize - 1, Last);

			Fn(BatchFirstIndex, BatchLastIndex);
		}
	}
}

struct FZenCacheStoreParams
{
	FString Name;
	FString Host;
	FString Namespace;
	FString Sandbox;
	int32 MaxBatchPutKB = 1024;
	int32 RecordBatchSize = 8;
	int32 ChunksBatchSize = 8;
	float ReadyWaitMs = 5000.0f;
	float ReadyWaitBuildMachineMs = 120000.0f;
	float DeactivateAtMs = -1.0f;
	float PerformanceEvaluationIntervalMs = 30000.0f;
	TOptional<float> InitialPerformanceEvaluationIntervalMs;
	TOptional<bool> bLocal;
	TOptional<bool> bRemote;
	bool bFlush = false;
	bool bReadOnly = false;
	bool bWriteOnly = false;
	bool bBypassProxy = true;
	bool bNamespacedRpcEndpoint = false;
	bool bReadyWaitRetry = false;
	bool bReadyWaitRetryBuildMachine = true;
	bool bStopStore = false;

	void Parse(FStringView NodeName, FStringView Config);
};

class FZenPerformanceEvaluationTracker
{
public:
	void AddLatency(FMonotonicTimeSpan Latency)
	{
		if (Latency.IsInfinity() || Latency.IsZero())
		{
			return;
		}
		TUniqueLock Lock(Mutex);
		++DataPointCount;
		MinimumLatency = FMath::Min(MinimumLatency, Latency);
	}

	void MeasureAndReset(uint64& OutDataPointCount, FMonotonicTimeSpan& OutMinimumLatency)
	{
		TUniqueLock Lock(Mutex);
		OutDataPointCount = DataPointCount;
		OutMinimumLatency = MinimumLatency;
		DataPointCount = 0;
		MinimumLatency = FMonotonicTimeSpan::Infinity();
	}
private:
	FMutex Mutex;
	uint64 DataPointCount = 0;
	FMonotonicTimeSpan MinimumLatency = FMonotonicTimeSpan::Infinity();
};

/**
 * Backend for a HTTP based caching service (Zen)
 */
class FZenCacheStore final : public ICacheStore
{
public:
	
	/**
	 * Creates the cache store client, checks health status and attempts to acquire an access token.
	 *
	 * @param ServiceUrl	Base url to the service including scheme.
	 * @param Namespace		Namespace to use.
	 */
	FZenCacheStore(
		const FZenCacheStoreParams& InParams,
		ICacheStoreOwner& Owner);

	FZenCacheStore(
		UE::Zen::FServiceSettings&& Settings,
		const FZenCacheStoreParams& InParams,
		ICacheStoreOwner& Owner);

	~FZenCacheStore() final;

	inline const FSharedString& GetName() const { return NodeName; }

	/**
	 * Checks if cache service is usable (reachable and accessible).
	 * @return true if usable
	 */
	inline bool IsUsable() const { return bIsUsable; }

	/**
	 * Checks if cache service is on the local machine.
	 * @return true if it is local
	 */
	inline bool IsLocalConnection() const { return bIsLocalConnection; }

	// ICacheStore

	void Put(
		TConstArrayView<FCachePutRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheStorePutComplete&& OnComplete = FOnCacheStorePutComplete()) final;

	void Get(
		TConstArrayView<FCacheGetRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheStoreGetComplete&& OnComplete) final;

	void PutValue(
		TConstArrayView<FCachePutValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheStorePutValueComplete&& OnComplete = FOnCacheStorePutValueComplete()) final;

	void GetValue(
		TConstArrayView<FCacheGetValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheStoreGetValueComplete&& OnComplete = FOnCacheStoreGetValueComplete()) final;

	void GetChunks(
		TConstArrayView<FCacheGetChunkRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheStoreGetChunkComplete&& OnComplete) final;

	ICacheStoreOwner& GetOwner() const final { return StoreOwner; }
	FCacheStoreIndex GetIndex() const final { return StoreIndex; }

	const Zen::FZenServiceInstance& GetServiceInstance() const { return ZenService.GetInstance(); }

	class FPutOp;
	class FGetOp;
	class FPutValueOp;
	class FGetValueOp;
	class FGetChunksOp;

	template <typename T, typename... ArgTypes>
	static TRefCountPtr<T> MakeAsyncOp(ArgTypes&&... Args)
	{
		// TODO: This should in-place construct from a pre-allocated memory pool
		return TRefCountPtr<T>(new T(Forward<ArgTypes>(Args)...));
	}

private:
	bool ReadyWait(const FZenCacheStoreParams& Params);
	void Initialize(const FZenCacheStoreParams& Params);

	bool IsServiceReady();

	static FCompositeBuffer SaveRpcPackage(const FCbPackage& Package);
	void CreateRpcRequest(IRequestOwner& Owner, FHttpRequestQueue::FOnRequest&& OnRequest);
	using FOnRpcComplete = TUniqueFunction<void(const THttpUniquePtr<IHttpResponse>& HttpResponse, const FCbPackage& Response, FStringView ResponseText)>;
	void EnqueueAsyncRpc(IRequestOwner& Owner, FCbObject RequestObject, FOnRpcComplete&& OnComplete);
	void EnqueueAsyncRpc(IRequestOwner& Owner, const FCbPackage& RequestPackage, FOnRpcComplete&& OnComplete);

	void SchedulePerformanceEvaluation();
	void ExecutePerformanceEvaluation();
	void ConditionalEvaluatePerformance();
	void ConditionalUpdateStorageSize();
	void UpdateStatus();

private:
	template <typename RequestType>
	struct TRequestWithStats;

	template <typename OutContainerType, typename InContainerType>
	static void StartRequests(OutContainerType& Out, const InContainerType& In);

	[[nodiscard]] bool ValidateAndPrepareReceivedValue(
		FStringView Name,
		const FCacheKey& Key,
		const FValueId& Id,
		const FValue& Value,
		ECachePolicy Policy,
		FValue& OutValue,
		FRequestStats& Stats) const;

	void SetRequestUri(IHttpRequest& Request, FAnsiStringView Path);

	/**
	 * Writes the Namespace field into the Params object of an RPC request. Skipped for the namespaced endpoint, where
	 * the namespace is part of the URI and ZenServer rejects a payload namespace that differs from it.
	 */
	void WriteRpcNamespace(FCbWriter& Writer) const;

	enum class EHealth
	{
		Unknown,
		Ok,
		Error,
	};

	using FOnHealthComplete = TUniqueFunction<void(const THttpUniquePtr<IHttpResponse>& HttpResponse, EHealth Health)>;
	class FHealthReceiver;
	class FAsyncHealthReceiver;

	class FRequestAsyncCbPackageReceiver;

	FSharedString NodeName;
	FString Namespace;
	UE::Zen::FScopeZenService ZenService;
	ICacheStoreOwner& StoreOwner;
	ICacheStoreStats* StoreStats = nullptr;
	FCacheStoreIndex StoreIndex;
	THttpUniquePtr<IHttpConnectionPool> ConnectionPool;
	FHttpRequestQueue RequestQueue;
	bool bIsUsable = false;
	bool bIsLocalConnection = false;
	bool bTryEvaluatePerformance = false;
	bool bNamespacedRpcEndpoint = false;
	std::atomic<bool> bDeactivatedForPerformance = false;
	std::atomic<bool> bHasMetPerformanceCriteria = false;
	int32 MaxBatchPutKB = 1024;
	int32 CacheRecordBatchSize = 8;
	int32 CacheChunksBatchSize = 8;
	FAnsiString RpcUri;
	std::atomic<int64> LastPerformanceEvaluationTicks;
	TOptional<Tasks::FTimedTaskEvent> PerformanceEvaluationDelay;
	bool bPerformanceEvaluationShutdown = false;
	FMutex PerformanceEvaluationMutex;
	std::atomic<int64> LastStorageSizeUpdateTicks;
	float DeactivateAtMs = -1.0f;
	FMonotonicTimeSpan PerformanceEvaluationInterval;
	FMonotonicTimeSpan InitialPerformanceEvaluationInterval;
	ECacheStoreFlags OperationalFlags;
	FRequestOwner PerformanceEvaluationRequestOwner;
	FZenPerformanceEvaluationTracker PerformanceEvaluationTracker;
};

template <typename RequestType>
struct FZenCacheStore::TRequestWithStats
{
	RequestType Request;
	mutable FRequestStats Stats;

	explicit TRequestWithStats(const RequestType& InRequest)
		: Request(InRequest)
	{
	}

	/** Ends the request and returns its stats to report with its response. */
	[[nodiscard]] FRequestStats EndRequest(FZenCacheStore& Outer) const
	{
		Outer.PerformanceEvaluationTracker.AddLatency(Stats.Latency);
		return MoveTemp(Stats);
	}
};

template <typename OutContainerType, typename InContainerType>
void FZenCacheStore::StartRequests(OutContainerType& Out, const InContainerType& In)
{
	Out.Reserve(In.Num());
	for (const auto& Request : In)
	{
		Out.Emplace(Request);
	}
}

void FZenCacheStore::SetRequestUri(IHttpRequest& Request, FAnsiStringView Path)
{
	using namespace Zen;

	check(Path.Len() && Path[0] == '/');

	const FZenServiceEndpoint& Endpoint = ZenService.GetInstance().GetEndpoint();

	TAnsiStringBuilder<128> Uri;
	Uri << Endpoint.GetURL();
	Uri << Path;
	Request.SetUri(Uri);

	if (Endpoint.GetSocketType() != FZenServiceEndpoint::ESocketType::Unix)
	{
		return;
	}

	FStringView UnixSocketPath = Endpoint.GetName();
	const auto& AsAnsi = StringCast<ANSICHAR>(UnixSocketPath.GetData(), UnixSocketPath.Len());
	Request.SetUnixSocketPath(AsAnsi);
}

void FZenCacheStore::WriteRpcNamespace(FCbWriter& Writer) const
{
	if (!bNamespacedRpcEndpoint)
	{
		Writer.AddString(ANSITEXTVIEW("Namespace"), Namespace);
	}
}

bool FZenCacheStore::ValidateAndPrepareReceivedValue(
		FStringView Name,
		const FCacheKey& Key,
		const FValueId& Id,
		const FValue& Value,
		ECachePolicy Policy,
		FValue& OutValue,
		FRequestStats& Stats) const
{
	if (!EnumHasAnyFlags(Policy, ECachePolicy::Query))
	{
		// Ensure any data accompanying the value is removed.
		OutValue = Value.RemoveData();
		return true;
	}

	if (EnumHasAnyFlags(Policy, ECachePolicy::SkipData))
	{
		// Ensure any data accompanying the value is removed.
		OutValue = Value.RemoveData();
		return true;
	}

	if (!Value.HasData())
	{
		UE_LOGF(LogDerivedDataCache, Verbose,
			"%ls: Cache miss with missing value %ls with hash %ls for %ls from '%.*ls'",
			*GetName(), *WriteToString<16>(Id), *WriteToString<48>(Value.GetRawHash()), *WriteToString<96>(Key),
			Name.Len(), Name.GetData());
		return false;
	}

	if (Value.GetRawHash().IsZero() || Value.GetRawSize() == MAX_uint64)
	{
		UE_LOGF(LogDerivedDataCache, Display, "%ls: Cache miss with invalid value for %ls from '%.*ls'",
			*GetName(), *WriteToString<96>(Key), Name.Len(), Name.GetData());
		OutValue = Value.RemoveData();
		return false;
	}

	if (Value.GetData().GetRawHash() != Value.GetRawHash())
	{
		UE_LOGF(LogDerivedDataCache, Display,
			"%ls: Cache miss with corrupted value %ls with hash %ls for %ls from '%.*ls'",
			*GetName(), *WriteToString<16>(Id), *WriteToString<48>(Value.GetRawHash()),
			*WriteToString<96>(Key), Name.Len(), Name.GetData());
		OutValue = Value.RemoveData();
		return false;
	}

	OutValue = Value;
	Stats.AddLogicalRead(Value);
	Stats.Sizes.PhysicalRead += Value.GetData().GetCompressedSize();
	return true;
}

class FZenCacheStore::FPutOp final : public FRefCountedObject
{
public:
	FPutOp(FZenCacheStore& InCacheStore,
		IRequestOwner& InOwner,
		const TConstArrayView<FCachePutRequest> InRequests,
		FOnCacheStorePutComplete&& InOnComplete)
		: CacheStore(InCacheStore)
		, Owner(InOwner)
		, OnComplete(MoveTemp(InOnComplete))
	{
		StartRequests(Requests, InRequests);
		Batches = TBatchView<const TRequestWithStats<FCachePutRequest>>(Requests,
			[this](const TRequestWithStats<FCachePutRequest>& NextRequest) { return BatchGroupingFilter(NextRequest.Request); });
		TRACE_COUNTER_ADD(ZenDDC_Put, int64(Requests.Num()));
	}

	virtual ~FPutOp()
	{
		CacheStore.ConditionalEvaluatePerformance();
		CacheStore.ConditionalUpdateStorageSize();
	}

	void IssueRequests()
	{
		FRequestBarrier Barrier(Owner);
		for (TArrayView<const TRequestWithStats<FCachePutRequest>> Batch : Batches)
		{
			FCbPackage BatchPackage;
			FCbWriter BatchWriter;
			BatchWriter.BeginObject();
			{
				BatchWriter << ANSITEXTVIEW("Method") << "PutCacheRecords";
				BatchWriter.AddInteger(ANSITEXTVIEW("Accept"), Zen::Http::kCbPkgMagic);

				BatchWriter.BeginObject(ANSITEXTVIEW("Params"));
				{
					ECachePolicy BatchDefaultPolicy = Batch[0].Request.Policy.GetRecordPolicy();
					BatchWriter << ANSITEXTVIEW("DefaultPolicy") << *WriteToString<128>(BatchDefaultPolicy);
					CacheStore.WriteRpcNamespace(BatchWriter);

					BatchWriter.BeginArray(ANSITEXTVIEW("Requests"));
					for (const TRequestWithStats<FCachePutRequest>& RequestWithStats : Batch)
					{
						FRequestTimer RequestTimer(RequestWithStats.Stats);
						const FCachePutRequest& Request = RequestWithStats.Request;
						const FCacheRecord& Record = Request.Record;

						BatchWriter.BeginObject();
						{
							BatchWriter.SetName(ANSITEXTVIEW("Record"));
							Record.Save(BatchPackage, BatchWriter);
							if ((!Request.Policy.IsUniform()) || (Request.Policy.GetRecordPolicy() != BatchDefaultPolicy))
							{
								BatchWriter << ANSITEXTVIEW("Policy") << Request.Policy;
							}
						}
						BatchWriter.EndObject();
					}
					BatchWriter.EndArray();
				}
				BatchWriter.EndObject();
			}
			BatchWriter.EndObject();
			BatchPackage.SetObject(BatchWriter.Save().AsObject());

			auto OnRpcComplete = [this, OpRef = TRefCountPtr<FPutOp>(this), Batch](const THttpUniquePtr<IHttpResponse>& HttpResponse, const FCbPackage& Response, FStringView ResponseText)
			{
				const bool bCanceled = !HttpResponse || HttpResponse->GetErrorCode() == EHttpErrorCode::Canceled;

				int32 RequestIndex = 0;
				if (!bCanceled && HttpResponse->GetErrorCode() == EHttpErrorCode::None && HttpResponse->GetStatusCode() >= 200 && HttpResponse->GetStatusCode() <= 299)
				{
					const FCbObject& ResponseObj = Response.GetObject();
					FCbFieldIterator DetailsFieldIt = ResponseObj[ANSITEXTVIEW("Details")].AsArray().CreateIterator();
					for (FCbField ResponseField : ResponseObj[ANSITEXTVIEW("Result")])
					{
						if (RequestIndex >= Batch.Num())
						{
							++DetailsFieldIt;
							++RequestIndex;
							continue;
						}

						const TRequestWithStats<FCachePutRequest>& RequestWithStats = Batch[RequestIndex++];

						// Latency can't be measured for Put operations because it is intertwined with upload time.
						RequestWithStats.Stats.Latency = FMonotonicTimeSpan::Infinity();

						const FCacheKey& Key = RequestWithStats.Request.Record.GetKey();
						const bool bPutSucceeded = ResponseField.AsBool();

						bPutSucceeded ? OnHit(RequestWithStats, DetailsFieldIt.AsObject()) : OnMiss(RequestWithStats, DetailsFieldIt.AsObject());
						++DetailsFieldIt;
					}
					if (RequestIndex != Batch.Num())
					{
						UE_LOGF(LogDerivedDataCache, Display,
							"%ls: Invalid response received from PutCacheRecords RPC: %d results expected, received %d, from %ls",
							*CacheStore.GetName(), Batch.Num(), RequestIndex, *WriteToString<256>(*HttpResponse));
					}
				}
				else if (!bCanceled && (HttpResponse->GetStatusCode() != 404))
				{
					UE_LOGF(LogDerivedDataCache, Display,
						"%ls: Error response received from PutCacheRecords RPC: from %ls. \"%.*ls\"",
						*CacheStore.GetName(), *WriteToString<256>(*HttpResponse), ResponseText.Len(), ResponseText.GetData());
				}

				for (const TRequestWithStats<FCachePutRequest>& RequestWithStats : Batch.RightChop(RequestIndex))
				{
					if (bCanceled)
					{
						OnCanceled(RequestWithStats);
					}
					else
					{
						OnMiss(RequestWithStats, FCbObject());
					}
				}
			};
			CacheStore.EnqueueAsyncRpc(Owner, BatchPackage, MoveTemp(OnRpcComplete));
		}
	}

private:
	EBatchView BatchGroupingFilter(const FCachePutRequest& NextRequest)
	{
		const FCacheRecord& Record = NextRequest.Record;
		uint64 RecordSize = sizeof(FCacheKey) + Record.GetMeta().GetSize();
		for (const FValueWithId& Value : Record.GetValues())
		{
			RecordSize += Value.GetData().GetCompressedSize();
		}
		BatchSize += RecordSize;
		if (BatchSize > CacheStore.MaxBatchPutKB*1024)
		{
			BatchSize = RecordSize;
			return EBatchView::NewBatch;
		}
		return EBatchView::Continue;
	}

	void OnHit(const TRequestWithStats<FCachePutRequest>& RequestWithStats, FCbObject&& DetailsObject)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);

		if (const FCbObject& Meta = RequestWithStats.Request.Record.GetMeta())
		{
			RequestWithStats.Stats.Sizes.PhysicalWrite += Meta.GetSize();
		}
		for (const FValueWithId& Value : RequestWithStats.Request.Record.GetValues())
		{
			RequestWithStats.Stats.AddLogicalWrite(Value);
			RequestWithStats.Stats.Sizes.PhysicalWrite += Value.GetData().GetCompressedSize();
		}

		TRACE_COUNTER_ADD(ZenDDC_BytesSent, int64(RequestWithStats.Stats.Sizes.PhysicalWrite));
		TRACE_COUNTER_INCREMENT(ZenDDC_PutHit);

		FCachePutResponse Response = RequestWithStats.Request.MakeResponse(EStatus::Ok);

		if (DetailsObject)
		{
			if (FCbObject ExistingRecordObject = DetailsObject[ANSITEXTVIEW("Record")].AsObject())
			{
				FCbPackage ExistingRecordPackage(ExistingRecordObject);
				FOptionalCacheRecord ExistingRecord = FCacheRecord::Load(ExistingRecordPackage);

				// Report puts of non-deterministic records by ignoring known-non-deterministic values.
				const auto MakeValueTuple = [&RequestWithStats](const FValueWithId& Value) -> TTuple<FValueId, FIoHash>
				{
					return !EnumHasAnyFlags(RequestWithStats.Request.Policy.GetValuePolicy(Value.GetId()), ECachePolicy::NonDeterministic)
						? MakeTuple(Value.GetId(), Value.GetRawHash())
						: TTuple<FValueId, FIoHash>{};
				};
				if (ExistingRecord && !Algo::CompareBy(ExistingRecord.Get().GetValues(), RequestWithStats.Request.Record.GetValues(), MakeValueTuple))
				{
					UE_LOGF(LogDerivedDataCache, Display, "%ls: Cache put found non-deterministic record for %ls from '%ls'",
						*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Record.GetKey()), *RequestWithStats.Request.Name);
				}

				// Compare the whole record to check whether the record from the cache needs to be returned.
				if (ExistingRecord && !Algo::Compare(ExistingRecord.Get().GetValues(), RequestWithStats.Request.Record.GetValues()))
				{
					Response.Record = ExistingRecord.Get();
				}

				// Compare the metadata to check whether the metadata from the cache needs to be returned.
				if (ExistingRecord && !ExistingRecord.Get().GetMeta().Equals(Response.Record.GetMeta()))
				{
					Response.Record = FCacheRecord::CreateByMove(Response.Record.GetKey(), CopyTemp(ExistingRecord.Get().GetMeta()),
						TArray<FValueWithId>(Response.Record.GetValues()));
				}
			}
		}

		// A put may request data for values that were not in the incoming request.
		// Check for that case and fetch the record from the cache if that is the case.
		if (!EnumHasAnyFlags(RequestWithStats.Request.Policy.GetRecordPolicy(), ECachePolicy::SkipData) &&
			Algo::AnyOf(Response.Record.GetValues(), [&RequestWithStats](const FValueWithId& Value)
			{
				return !Value.HasData() && !EnumHasAnyFlags(RequestWithStats.Request.Policy.GetValuePolicy(Value.GetId()), ECachePolicy::SkipData);
			}))
		{
			RequestTimer.Stop();
			ForwardAsGet(RequestWithStats);
			return;
		}

		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache put complete for %ls from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Record.GetKey()), *RequestWithStats.Request.Name);

		RequestTimer.Stop();
		OnComplete(MoveTemp(Response), RequestWithStats.EndRequest(CacheStore));
	}

	void OnMiss(const TRequestWithStats<FCachePutRequest>& RequestWithStats, FCbObject&& DetailsObject)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		FUtf8StringView DetailsMessage = DetailsObject[ANSITEXTVIEW("Message")].AsString();
		if (DetailsObject && !DetailsMessage.IsEmpty())
		{
			UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache put failed with message '%.*s' for '%ls' from '%ls'",
				*CacheStore.GetName(), DetailsMessage.Len(), DetailsMessage.GetData(), *WriteToString<96>(RequestWithStats.Request.Record.GetKey()), *RequestWithStats.Request.Name);
		}
		else
		{
			UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache put failed for '%ls' from '%ls'",
				*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Record.GetKey()), *RequestWithStats.Request.Name);
		}

		RequestTimer.Stop();
		OnComplete(RequestWithStats.Request.MakeResponse(EStatus::Error), RequestWithStats.EndRequest(CacheStore));
	}

	void OnCanceled(const TRequestWithStats<FCachePutRequest>& RequestWithStats)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache put failed with canceled request for '%ls' from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Record.GetKey()), *RequestWithStats.Request.Name);

		RequestTimer.Stop();
		OnComplete(RequestWithStats.Request.MakeResponse(EStatus::Canceled), RequestWithStats.EndRequest(CacheStore));
	}

	void ForwardAsGet(const TRequestWithStats<FCachePutRequest>& RequestWithStats);

	FZenCacheStore& CacheStore;
	IRequestOwner& Owner;
	TArray<TRequestWithStats<FCachePutRequest>, TInlineAllocator<1>> Requests;
	uint64 BatchSize = 0;
	TBatchView<const TRequestWithStats<FCachePutRequest>> Batches;
	FOnCacheStorePutComplete OnComplete;
};

class FZenCacheStore::FGetOp final : public FRefCountedObject
{
public:
	FGetOp(FZenCacheStore& InCacheStore,
		IRequestOwner& InOwner,
		const TConstArrayView<FCacheGetRequest> InRequests,
		FOnCacheStoreGetComplete&& InOnComplete)
		: CacheStore(InCacheStore)
		, Owner(InOwner)
		, OnComplete(MoveTemp(InOnComplete))
	{
		StartRequests(Requests, InRequests);
		TRACE_COUNTER_ADD(ZenDDC_Get, int64(Requests.Num()));
		TRACE_COUNTER_ADD(ZenDDC_CacheRecordRequestCountInFlight, int64(Requests.Num()));
	}

	virtual ~FGetOp()
	{
		TRACE_COUNTER_SUBTRACT(ZenDDC_CacheRecordRequestCountInFlight, int64(Requests.Num()));

		CacheStore.ConditionalEvaluatePerformance();
		CacheStore.ConditionalUpdateStorageSize();
	}

	void IssueRequests()
	{
		FRequestBarrier Barrier(Owner);
		ForEachBatch(CacheStore.CacheRecordBatchSize, Requests.Num(),
			[this](int32 BatchFirst, int32 BatchLast)
		{
			TConstArrayView<TRequestWithStats<FCacheGetRequest>> Batch(Requests.GetData() + BatchFirst, BatchLast - BatchFirst + 1);

			FCbWriter BatchRequest;
			BatchRequest.BeginObject();
			{
				BatchRequest << ANSITEXTVIEW("Method") << ANSITEXTVIEW("GetCacheRecords");
				BatchRequest.AddInteger(ANSITEXTVIEW("Accept"), Zen::Http::kCbPkgMagic);
				if (CacheStore.bIsLocalConnection)
				{
					BatchRequest.AddInteger(ANSITEXTVIEW("AcceptFlags"), static_cast<uint32_t>(Zen::Http::RpcAcceptOptions::kAllowLocalReferences));
					BatchRequest.AddInteger(ANSITEXTVIEW("Pid"), FPlatformProcess::GetCurrentProcessId());
				}

				BatchRequest.BeginObject(ANSITEXTVIEW("Params"));
				{
					ECachePolicy BatchDefaultPolicy = Batch[0].Request.Policy.GetRecordPolicy();
					BatchRequest << ANSITEXTVIEW("DefaultPolicy") << *WriteToString<128>(BatchDefaultPolicy);
					CacheStore.WriteRpcNamespace(BatchRequest);

					BatchRequest.BeginArray(ANSITEXTVIEW("Requests"));
					for (const TRequestWithStats<FCacheGetRequest>& RequestWithStats : Batch)
					{
						FRequestTimer RequestTimer(RequestWithStats.Stats);
						BatchRequest.BeginObject();
						{
							BatchRequest << ANSITEXTVIEW("Key") << RequestWithStats.Request.Key;

							if ((!RequestWithStats.Request.Policy.IsUniform()) || (RequestWithStats.Request.Policy.GetRecordPolicy() != BatchDefaultPolicy))
							{
								BatchRequest << ANSITEXTVIEW("Policy") << RequestWithStats.Request.Policy;
							}
						}
						BatchRequest.EndObject();
					}
					BatchRequest.EndArray();
				}
				BatchRequest.EndObject();
			}
			BatchRequest.EndObject();

			FGetOp* OriginalOp = this;
			auto OnRpcComplete = [this, OpRef = TRefCountPtr<FGetOp>(OriginalOp), Batch](const THttpUniquePtr<IHttpResponse>& HttpResponse, const FCbPackage& Response, FStringView ResponseText)
			{
				const bool bCanceled = !HttpResponse || HttpResponse->GetErrorCode() == EHttpErrorCode::Canceled;

				int32 RequestIndex = 0;
				if (!bCanceled && HttpResponse->GetErrorCode() == EHttpErrorCode::None && HttpResponse->GetStatusCode() >= 200 && HttpResponse->GetStatusCode() <= 299)
				{
					const FCbObject& ResponseObj = Response.GetObject();

					FCbFieldViewIterator IncompleteFieldIt = ResponseObj[ANSITEXTVIEW("Incomplete")].AsArrayView().CreateViewIterator();
					for (FCbField RecordField : ResponseObj[ANSITEXTVIEW("Result")])
					{
						if (RequestIndex >= Batch.Num())
						{
							++IncompleteFieldIt;
							++RequestIndex;
							continue;
						}

						const TRequestWithStats<FCacheGetRequest>& RequestWithStats = Batch[RequestIndex++];
						RequestWithStats.Stats.Latency = FMonotonicTimeSpan::FromSeconds(HttpResponse->GetStats().GetLatency());

						const FCacheKey& Key = RequestWithStats.Request.Key;
						FOptionalCacheRecord Record;

						if (!RecordField.IsNull())
						{
							Record = FCacheRecord::Load(Response, RecordField.AsObject());
						}
						Record ? OnHit(RequestWithStats, MoveTemp(Record).Get(), IncompleteFieldIt.AsBool()) : OnMiss(RequestWithStats);
						++IncompleteFieldIt;
					}
					if (RequestIndex != Batch.Num())
					{
						UE_LOGF(LogDerivedDataCache, Display,
							"%ls: Invalid response received from GetCacheRecords RPC: %d results expected, received %d, from %ls",
							*CacheStore.GetName(), Batch.Num(), RequestIndex, *WriteToString<256>(*HttpResponse));
					}
				}
				else if (!bCanceled && (HttpResponse->GetStatusCode() != 404))
				{
					UE_LOGF(LogDerivedDataCache, Display,
						"%ls: Error response received from GetCacheRecords RPC: from %ls.\"%.*ls\"",
						*CacheStore.GetName(), *WriteToString<256>(*HttpResponse), ResponseText.Len(), ResponseText.GetData());
				}
					
				for (const TRequestWithStats<FCacheGetRequest>& RequestWithStats : Batch.RightChop(RequestIndex))
				{
					if (bCanceled)
					{
						OnCanceled(RequestWithStats);
					}
					else
					{
						OnMiss(RequestWithStats);
					}
				}
			};

			CacheStore.EnqueueAsyncRpc(Owner, BatchRequest.Save().AsObject(), MoveTemp(OnRpcComplete));
		});
	}

private:
	void OnHit(const TRequestWithStats<FCacheGetRequest>& RequestWithStats, FCacheRecord&& Record, bool bIncomplete)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		FCacheRecordBuilder RecordBuilder(RequestWithStats.Request.Key);

		const ECachePolicy RecordPolicy = RequestWithStats.Request.Policy.GetRecordPolicy();
		if (!EnumHasAnyFlags(RecordPolicy, ECachePolicy::SkipMeta))
		{
			if (FCbObject Meta = Record.GetMeta())
			{
				RequestWithStats.Stats.Sizes.PhysicalRead += Meta.GetSize();
				RecordBuilder.SetMeta(MoveTemp(Meta));
			}
		}

		EStatus Status = EStatus::Ok;
		const bool bPartialRecord = EnumHasAnyFlags(RecordPolicy, ECachePolicy::PartialRecord);
		if (bPartialRecord && bIncomplete)
		{
			// The server will indicate that a record is incomplete because when requesting
			// partial records and skipping data, the returned record is identical whether
			// the data for the values is present on the server or not present on the server.
			Status = EStatus::Error;
		}
		for (const FValueWithId& Value : Record.GetValues())
		{
			const FValueId& Id = Value.GetId();
			const ECachePolicy ValuePolicy = RequestWithStats.Request.Policy.GetValuePolicy(Value.GetId());
			FValue Content;
			if (CacheStore.ValidateAndPrepareReceivedValue(RequestWithStats.Request.Name,
				RequestWithStats.Request.Key,
				Id,
				Value,
				ValuePolicy,
				Content,
				RequestWithStats.Stats))
			{
				RecordBuilder.AddValue(Id, MoveTemp(Content));
			}
			else if (bPartialRecord)
			{
				Status = EStatus::Error;
				RecordBuilder.AddValue(Value);
			}
			else
			{
				// End immediately with error and no record
				RequestTimer.Stop();
				OnComplete(RequestWithStats.Request.MakeResponse(EStatus::Error), RequestWithStats.EndRequest(CacheStore));
				return;
			}
		}

		if (Status == EStatus::Ok)
		{
			UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache hit for '%ls' from '%ls'",
				*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name);
		}

		RequestTimer.Stop();

		TRACE_COUNTER_INCREMENT(ZenDDC_GetHit);
		TRACE_COUNTER_ADD(ZenDDC_BytesReceived, int64(RequestWithStats.Stats.Sizes.PhysicalRead));
		OnComplete({RequestWithStats.Request.Name, RecordBuilder.Build(), RequestWithStats.Request.UserData, Status},
			RequestWithStats.EndRequest(CacheStore));
	}

	void OnMiss(const TRequestWithStats<FCacheGetRequest>& RequestWithStats)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache miss for '%ls' from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name);

		RequestTimer.Stop();
		OnComplete(RequestWithStats.Request.MakeResponse(EStatus::Error), RequestWithStats.EndRequest(CacheStore));
	}

	void OnCanceled(const TRequestWithStats<FCacheGetRequest>& RequestWithStats)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache miss with canceled request for '%ls' from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name);

		RequestTimer.Stop();
		OnComplete(RequestWithStats.Request.MakeResponse(EStatus::Canceled), RequestWithStats.EndRequest(CacheStore));
	}

	FZenCacheStore& CacheStore;
	IRequestOwner& Owner;
	TArray<TRequestWithStats<FCacheGetRequest>, TInlineAllocator<1>> Requests;
	FOnCacheStoreGetComplete OnComplete;
};

class FZenCacheStore::FPutValueOp final : public FRefCountedObject
{
public:
	FPutValueOp(FZenCacheStore& InCacheStore,
		IRequestOwner& InOwner,
		const TConstArrayView<FCachePutValueRequest> InRequests,
		FOnCacheStorePutValueComplete&& InOnComplete)
		: CacheStore(InCacheStore)
		, Owner(InOwner)
		, OnComplete(MoveTemp(InOnComplete))
	{
		StartRequests(Requests, InRequests);
		TRACE_COUNTER_ADD(ZenDDC_Put, int64(Requests.Num()));
		Batches = TBatchView<const TRequestWithStats<FCachePutValueRequest>>(Requests,
			[this](const TRequestWithStats<FCachePutValueRequest>& NextRequest) { return BatchGroupingFilter(NextRequest.Request); });
	}

	virtual ~FPutValueOp()
	{
		CacheStore.ConditionalEvaluatePerformance();
		CacheStore.ConditionalUpdateStorageSize();
	}

	void IssueRequests()
	{
		FRequestBarrier Barrier(Owner);
		for (TArrayView<const TRequestWithStats<FCachePutValueRequest>> Batch : Batches)
		{
			FCbPackage BatchPackage;
			FCbWriter BatchWriter;
			BatchWriter.BeginObject();
			{
				BatchWriter << ANSITEXTVIEW("Method") << ANSITEXTVIEW("PutCacheValues");
				BatchWriter.AddInteger(ANSITEXTVIEW("Accept"), Zen::Http::kCbPkgMagic);

				BatchWriter.BeginObject(ANSITEXTVIEW("Params"));
				{
					ECachePolicy BatchDefaultPolicy = Batch[0].Request.Policy;
					BatchWriter << ANSITEXTVIEW("DefaultPolicy") << *WriteToString<128>(BatchDefaultPolicy);
					CacheStore.WriteRpcNamespace(BatchWriter);

					BatchWriter.BeginArray("Requests");
					for (const TRequestWithStats<FCachePutValueRequest>& RequestWithStats : Batch)
					{
						FRequestTimer RequestTimer(RequestWithStats.Stats);
						BatchWriter.BeginObject();
						{
							BatchWriter << ANSITEXTVIEW("Key") << RequestWithStats.Request.Key;
							const FValue& Value = RequestWithStats.Request.Value;
							BatchWriter.AddBinaryAttachment("RawHash", Value.GetRawHash());
							if (Value.HasData())
							{
								BatchPackage.AddAttachment(FCbAttachment(Value.GetData()));
							}
							if (RequestWithStats.Request.Policy != BatchDefaultPolicy)
							{
								BatchWriter << ANSITEXTVIEW("Policy") << WriteToString<128>(RequestWithStats.Request.Policy);
							}
						}
						BatchWriter.EndObject();
					}
					BatchWriter.EndArray();
				}
				BatchWriter.EndObject();
			}
			BatchWriter.EndObject();
			BatchPackage.SetObject(BatchWriter.Save().AsObject());

			auto OnRpcComplete = [this, OpRef = TRefCountPtr<FPutValueOp>(this), Batch](const THttpUniquePtr<IHttpResponse>& HttpResponse, const FCbPackage& Response, FStringView ResponseText)
			{
				const bool bCanceled = !HttpResponse || HttpResponse->GetErrorCode() == EHttpErrorCode::Canceled;

				int32 RequestIndex = 0;
				if (!bCanceled && HttpResponse->GetErrorCode() == EHttpErrorCode::None && HttpResponse->GetStatusCode() >= 200 && HttpResponse->GetStatusCode() <= 299)
				{
					const FCbObject& ResponseObj = Response.GetObject();
					FCbFieldViewIterator DetailsFieldIt = ResponseObj[ANSITEXTVIEW("Details")].AsArrayView().CreateViewIterator();
					for (FCbField ResponseField : ResponseObj[ANSITEXTVIEW("Result")])
					{
						if (RequestIndex >= Batch.Num())
						{
							++DetailsFieldIt;
							++RequestIndex;
							continue;
						}

						const TRequestWithStats<FCachePutValueRequest>& RequestWithStats = Batch[RequestIndex++];

						// Latency can't be measured for Put operations because it is intertwined with upload time.
						RequestWithStats.Stats.Latency = FMonotonicTimeSpan::Infinity();

						const bool bPutSucceeded = ResponseField.AsBool();
						bPutSucceeded ? OnHit(RequestWithStats, DetailsFieldIt.AsObjectView()) : OnMiss(RequestWithStats, DetailsFieldIt.AsObjectView());
						++DetailsFieldIt;
					}
					if (RequestIndex != Batch.Num())
					{
						UE_LOGF(LogDerivedDataCache, Display,
							"%ls: Invalid response received from PutCacheValues RPC: %d results expected, received %d, from %ls",
							*CacheStore.GetName(), Batch.Num(), RequestIndex, *WriteToString<256>(*HttpResponse));
					}
				}
				else if (!bCanceled && (HttpResponse->GetStatusCode() != 404))
				{
					UE_LOGF(LogDerivedDataCache, Display,
						"%ls: Error response received from PutCacheValues RPC: from %ls. \"%.*ls\"",
						*CacheStore.GetName(), *WriteToString<256>(*HttpResponse), ResponseText.Len(), ResponseText.GetData());
				}

				for (const TRequestWithStats<FCachePutValueRequest>& RequestWithStats : Batch.RightChop(RequestIndex))
				{
					if (bCanceled)
					{
						OnCanceled(RequestWithStats);
					}
					else
					{
						OnMiss(RequestWithStats, FCbObjectView());
					}
				}
			};

			CacheStore.EnqueueAsyncRpc(Owner, BatchPackage, MoveTemp(OnRpcComplete));
		}
	}

private:
	EBatchView BatchGroupingFilter(const FCachePutValueRequest& NextRequest)
	{
		uint64 ValueSize = sizeof(FCacheKey) + NextRequest.Value.GetData().GetCompressedSize();
		BatchSize += ValueSize;
		if (BatchSize > CacheStore.MaxBatchPutKB*1024)
		{
			BatchSize = ValueSize;
			return EBatchView::NewBatch;
		}
		return EBatchView::Continue;
	}

	void OnHit(const TRequestWithStats<FCachePutValueRequest>& RequestWithStats, FCbObjectView DetailsObjectView)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);

		RequestWithStats.Stats.AddLogicalWrite(RequestWithStats.Request.Value);
		RequestWithStats.Stats.Sizes.PhysicalWrite += RequestWithStats.Request.Value.GetData().GetCompressedSize();

		TRACE_COUNTER_INCREMENT(ZenDDC_PutHit);
		TRACE_COUNTER_ADD(ZenDDC_BytesSent, RequestWithStats.Stats.Sizes.PhysicalWrite);

		FCachePutValueResponse Response = RequestWithStats.Request.MakeResponse(EStatus::Ok);

		if (DetailsObjectView)
		{
			const FValue& Value = RequestWithStats.Request.Value;
			const FIoHash RawHash = DetailsObjectView["RawHash"].AsHash();
			const uint64 RawSize = DetailsObjectView["RawSize"].AsUInt64(MAX_uint64);

			UE_CLOGF(!EnumHasAnyFlags(RequestWithStats.Request.Policy, ECachePolicy::NonDeterministic),
				LogDerivedDataCache, Display, "%ls: Cache put found non-deterministic value "
				"with new hash %ls and existing hash %ls for %ls from '%ls'",
				*CacheStore.GetName(), *WriteToString<48>(Value.GetRawHash()), *WriteToString<48>(RawHash),
				*WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name);

			Response.Value = FValue(RawHash, RawSize);
		}

		if (!EnumHasAnyFlags(RequestWithStats.Request.Policy, ECachePolicy::SkipData) && !Response.Value.HasData())
		{
			RequestTimer.Stop();
			ForwardAsGet(RequestWithStats);
			return;
		}

		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache put complete for %ls from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name);

		RequestTimer.Stop();
		OnComplete(MoveTemp(Response), RequestWithStats.EndRequest(CacheStore));
	}

	void OnMiss(const TRequestWithStats<FCachePutValueRequest>& RequestWithStats, FCbObjectView DetailsObjectView)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		FUtf8StringView DetailsMessage = DetailsObjectView[ANSITEXTVIEW("Message")].AsString();
		if (DetailsObjectView && !DetailsMessage.IsEmpty())
		{
			UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache put failed for '%ls' from '%ls' with message '%.*s'",
				*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name, DetailsMessage.Len(), DetailsMessage.GetData());
		}
		else
		{
			UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache put failed for '%ls' from '%ls'",
				*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name);
		}

		RequestTimer.Stop();
		OnComplete(RequestWithStats.Request.MakeResponse(EStatus::Error), RequestWithStats.EndRequest(CacheStore));
	}

	void OnCanceled(const TRequestWithStats<FCachePutValueRequest>& RequestWithStats)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache put failed with canceled request for '%ls' from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name);

		RequestTimer.Stop();
		OnComplete(RequestWithStats.Request.MakeResponse(EStatus::Canceled), RequestWithStats.EndRequest(CacheStore));
	}

	void ForwardAsGet(const TRequestWithStats<FCachePutValueRequest>& RequestWithStats);

	FZenCacheStore& CacheStore;
	IRequestOwner& Owner;
	TArray<TRequestWithStats<FCachePutValueRequest>, TInlineAllocator<1>> Requests;
	uint64 BatchSize = 0;
	TBatchView<const TRequestWithStats<FCachePutValueRequest>> Batches;
	FOnCacheStorePutValueComplete OnComplete;
};

class FZenCacheStore::FGetValueOp final : public FRefCountedObject
{
public:
	FGetValueOp(FZenCacheStore& InCacheStore,
		IRequestOwner& InOwner,
		const TConstArrayView<FCacheGetValueRequest> InRequests,
		FOnCacheStoreGetValueComplete&& InOnComplete)
		: CacheStore(InCacheStore)
		, Owner(InOwner)
		, OnComplete(MoveTemp(InOnComplete))
	{
		StartRequests(Requests, InRequests);
		TRACE_COUNTER_ADD(ZenDDC_Get, (int64)Requests.Num());
		TRACE_COUNTER_ADD(ZenDDC_CacheRecordRequestCountInFlight, int64(Requests.Num()));
	}

	virtual ~FGetValueOp()
	{
		TRACE_COUNTER_SUBTRACT(ZenDDC_CacheRecordRequestCountInFlight, int64(Requests.Num()));

		CacheStore.ConditionalEvaluatePerformance();
		CacheStore.ConditionalUpdateStorageSize();
	}

	void IssueRequests()
	{
		FRequestBarrier Barrier(Owner);
		ForEachBatch(CacheStore.CacheRecordBatchSize, Requests.Num(),
			[this](int32 BatchFirst, int32 BatchLast)
		{
			TConstArrayView<TRequestWithStats<FCacheGetValueRequest>> Batch(Requests.GetData() + BatchFirst, BatchLast - BatchFirst + 1);

			FCbWriter BatchRequest;
			BatchRequest.BeginObject();
			{
				BatchRequest << ANSITEXTVIEW("Method") << ANSITEXTVIEW("GetCacheValues");
				BatchRequest.AddInteger(ANSITEXTVIEW("Accept"), Zen::Http::kCbPkgMagic);
				if (CacheStore.bIsLocalConnection)
				{
					BatchRequest.AddInteger(ANSITEXTVIEW("AcceptFlags"), static_cast<uint32_t>(Zen::Http::RpcAcceptOptions::kAllowLocalReferences));
					BatchRequest.AddInteger(ANSITEXTVIEW("Pid"), FPlatformProcess::GetCurrentProcessId());
				}

				BatchRequest.BeginObject(ANSITEXTVIEW("Params"));
				{
					ECachePolicy BatchDefaultPolicy = Batch[0].Request.Policy;
					BatchRequest << ANSITEXTVIEW("DefaultPolicy") << *WriteToString<128>(BatchDefaultPolicy);
					CacheStore.WriteRpcNamespace(BatchRequest);

					BatchRequest.BeginArray("Requests");
					for (const TRequestWithStats<FCacheGetValueRequest>& RequestWithStats : Batch)
					{
						FRequestTimer RequestTimer(RequestWithStats.Stats);
						BatchRequest.BeginObject();
						{
							BatchRequest << ANSITEXTVIEW("Key") << RequestWithStats.Request.Key;
							if (RequestWithStats.Request.Policy != BatchDefaultPolicy)
							{
								BatchRequest << ANSITEXTVIEW("Policy") << WriteToString<128>(RequestWithStats.Request.Policy);
							}
						}
						BatchRequest.EndObject();
					}
					BatchRequest.EndArray();
				}
				BatchRequest.EndObject();
			}
			BatchRequest.EndObject();

			FGetValueOp* OriginalOp = this;
			auto OnRpcComplete = [this, OpRef = TRefCountPtr<FGetValueOp>(OriginalOp), Batch](const THttpUniquePtr<IHttpResponse>& HttpResponse, const FCbPackage& Response, FStringView ResponseText)
			{
				const bool bCanceled = !HttpResponse || HttpResponse->GetErrorCode() == EHttpErrorCode::Canceled;

				int32 RequestIndex = 0;
				if (!bCanceled && HttpResponse->GetErrorCode() == EHttpErrorCode::None && HttpResponse->GetStatusCode() >= 200 && HttpResponse->GetStatusCode() <= 299)
				{
					const FCbObject& ResponseObj = Response.GetObject();

					for (FCbFieldView ResultField : ResponseObj[ANSITEXTVIEW("Result")])
					{
						if (RequestIndex >= Batch.Num())
						{
							++RequestIndex;
							continue;
						}

						const TRequestWithStats<FCacheGetValueRequest>& RequestWithStats = Batch[RequestIndex++];
						RequestWithStats.Stats.Latency = FMonotonicTimeSpan::FromSeconds(HttpResponse->GetStats().GetLatency());

						FCbObjectView ResultObj = ResultField.AsObjectView();
						TOptional<FValue> Value;
						if (FIoHash RawHash = ResultObj[ANSITEXTVIEW("RawHash")].AsHash(); !RawHash.IsZero())
						{
							if (EnumHasAnyFlags(RequestWithStats.Request.Policy, ECachePolicy::SkipData))
							{
								if (uint64 RawSize = ResultObj[ANSITEXTVIEW("RawSize")].AsUInt64(MAX_uint64); RawSize != MAX_uint64)
								{
									Value.Emplace(RawHash, RawSize);
								}
							}
							else
							{
								if (const FCbAttachment* Attachment = Response.FindAttachment(RawHash))
								{
									const FCompressedBuffer& CompressedData = Attachment->AsCompressedBinary();
									if (CompressedData.GetRawHash() == RawHash)
									{
										Value.Emplace(CompressedData);
									}
								}
							}
						}
						(bool)Value ? OnHit(RequestWithStats, MoveTemp(*Value)) : OnMiss(RequestWithStats);
					}
					if (RequestIndex != Batch.Num())
					{
						UE_LOGF(LogDerivedDataCache, Display,
							"%ls: Invalid response received from GetCacheValues RPC: %d results expected, received %d from %ls",
							*CacheStore.GetName(), Batch.Num(), RequestIndex, *WriteToString<256>(*HttpResponse));
					}
				}
				else if (!bCanceled && (HttpResponse->GetStatusCode() != 404))
				{
					UE_LOGF(LogDerivedDataCache, Display,
						"%ls: Error response received from GetCacheValues RPC: from %ls. \"%.*ls\"",
						*CacheStore.GetName(), *WriteToString<256>(*HttpResponse), ResponseText.Len(), ResponseText.GetData());
				}

				for (const TRequestWithStats<FCacheGetValueRequest>& RequestWithStats : Batch.RightChop(RequestIndex))
				{
					if (bCanceled)
					{
						OnCanceled(RequestWithStats);
					}
					else
					{
						OnMiss(RequestWithStats);
					}
				}
			};

			CacheStore.EnqueueAsyncRpc(Owner, BatchRequest.Save().AsObject(), MoveTemp(OnRpcComplete));
		});
	}

private:
	void OnHit(const TRequestWithStats<FCacheGetValueRequest>& RequestWithStats, FValue&& Value)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		if (!CacheStore.ValidateAndPrepareReceivedValue(RequestWithStats.Request.Name,
			RequestWithStats.Request.Key,
			{},
			Value,
			RequestWithStats.Request.Policy,
			Value,
			RequestWithStats.Stats))
		{
			// End immediately with error and no value
			RequestTimer.Stop();
			OnComplete(RequestWithStats.Request.MakeResponse(EStatus::Error), RequestWithStats.EndRequest(CacheStore));
			return;
		}

		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache hit for '%ls' from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name);

		RequestTimer.Stop();

		TRACE_COUNTER_INCREMENT(ZenDDC_GetHit);
		TRACE_COUNTER_ADD(ZenDDC_BytesReceived, int64(RequestWithStats.Stats.Sizes.PhysicalRead));
		OnComplete({RequestWithStats.Request.Name, RequestWithStats.Request.Key, MoveTemp(Value), RequestWithStats.Request.UserData, EStatus::Ok},
			RequestWithStats.EndRequest(CacheStore));
	};

	void OnMiss(const TRequestWithStats<FCacheGetValueRequest>& RequestWithStats)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache miss for '%ls' from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name);

		RequestTimer.Stop();
		OnComplete(RequestWithStats.Request.MakeResponse(EStatus::Error), RequestWithStats.EndRequest(CacheStore));
	};

	void OnCanceled(const TRequestWithStats<FCacheGetValueRequest>& RequestWithStats)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache miss with canceled request for '%ls' from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(RequestWithStats.Request.Key), *RequestWithStats.Request.Name);

		RequestTimer.Stop();
		OnComplete(RequestWithStats.Request.MakeResponse(EStatus::Canceled), RequestWithStats.EndRequest(CacheStore));
	};

	FZenCacheStore& CacheStore;
	IRequestOwner& Owner;
	TArray<TRequestWithStats<FCacheGetValueRequest>, TInlineAllocator<1>> Requests;
	FOnCacheStoreGetValueComplete OnComplete;
};

class FZenCacheStore::FGetChunksOp final : public FRefCountedObject
{
public:
	FGetChunksOp(FZenCacheStore& InCacheStore,
		IRequestOwner& InOwner,
		const TConstArrayView<FCacheGetChunkRequest> InRequests,
		FOnCacheStoreGetChunkComplete&& InOnComplete)
		: CacheStore(InCacheStore)
		, Owner(InOwner)
		, OnComplete(MoveTemp(InOnComplete))
	{
		StartRequests(Requests, InRequests);
		Algo::StableSortBy(Requests, &TRequestWithStats<FCacheGetChunkRequest>::Request, TChunkLess());
		TRACE_COUNTER_ADD(ZenDDC_Get, int64(Requests.Num()));
		TRACE_COUNTER_ADD(ZenDDC_ChunkRequestCountInFlight, int64(Requests.Num()));
	}

	virtual ~FGetChunksOp()
	{
		TRACE_COUNTER_SUBTRACT(ZenDDC_ChunkRequestCountInFlight, int64(Requests.Num()));

		CacheStore.ConditionalEvaluatePerformance();
		CacheStore.ConditionalUpdateStorageSize();
	}

	void IssueRequests()
	{
		FRequestBarrier Barrier(Owner);
		ForEachBatch(CacheStore.CacheChunksBatchSize, Requests.Num(),
			[this](int32 BatchFirst, int32 BatchLast)
		{
			TConstArrayView<TRequestWithStats<FCacheGetChunkRequest>> Batch(Requests.GetData() + BatchFirst, BatchLast - BatchFirst + 1);

			FCbWriter BatchRequest;
			BatchRequest.BeginObject();
			{
				BatchRequest << ANSITEXTVIEW("Method") << "GetCacheChunks";
				BatchRequest.AddInteger(ANSITEXTVIEW("Accept"), Zen::Http::kCbPkgMagic);
				uint32_t AcceptFlags = static_cast<uint32_t>(Zen::Http::RpcAcceptOptions::kAllowPartialCacheChunks);
				if (CacheStore.bIsLocalConnection)
				{
					AcceptFlags |= static_cast<uint32_t>(Zen::Http::RpcAcceptOptions::kAllowLocalReferences);
					BatchRequest.AddInteger(ANSITEXTVIEW("Pid"), FPlatformProcess::GetCurrentProcessId());
				}
				BatchRequest.AddInteger(ANSITEXTVIEW("AcceptFlags"), AcceptFlags);

				BatchRequest.BeginObject(ANSITEXTVIEW("Params"));
				{
					ECachePolicy DefaultPolicy = Batch[0].Request.Policy;
					BatchRequest << ANSITEXTVIEW("DefaultPolicy") << WriteToString<128>(DefaultPolicy);
					CacheStore.WriteRpcNamespace(BatchRequest);

					BatchRequest.BeginArray(ANSITEXTVIEW("ChunkRequests"));
					for (const TRequestWithStats<FCacheGetChunkRequest>& RequestWithStats : Batch)
					{
						FRequestTimer RequestTimer(RequestWithStats.Stats);
						const FCacheGetChunkRequest& Request = RequestWithStats.Request;
						BatchRequest.BeginObject();
						{
							BatchRequest << ANSITEXTVIEW("Key") << Request.Key;

							if (Request.Id.IsValid())
							{
								BatchRequest.AddObjectId(ANSITEXTVIEW("ValueId"), Request.Id);
							}
							if (Request.RawOffset != 0)
							{
								BatchRequest << ANSITEXTVIEW("RawOffset") << Request.RawOffset;
							}
							if (Request.RawSize != MAX_uint64)
							{
								BatchRequest << ANSITEXTVIEW("RawSize") << Request.RawSize;
							}
							if (!Request.RawHash.IsZero())
							{
								BatchRequest << ANSITEXTVIEW("ChunkId") << Request.RawHash;
							}
							if (Request.Policy != DefaultPolicy)
							{
								BatchRequest << ANSITEXTVIEW("Policy") << WriteToString<128>(Request.Policy);
							}
						}
						BatchRequest.EndObject();
					}
					BatchRequest.EndArray();
				}
				BatchRequest.EndObject();
			}
			BatchRequest.EndObject();

			FGetChunksOp* OriginalOp = this;
			auto OnRpcComplete = [this, OpRef = TRefCountPtr<FGetChunksOp>(OriginalOp), Batch](const THttpUniquePtr<IHttpResponse>& HttpResponse, const FCbPackage& Response, FStringView ResponseText)
			{
				const bool bCanceled = !HttpResponse || HttpResponse->GetErrorCode() == EHttpErrorCode::Canceled;

				int32 RequestIndex = 0;
				if (!bCanceled && HttpResponse->GetErrorCode() == EHttpErrorCode::None && HttpResponse->GetStatusCode() >= 200 && HttpResponse->GetStatusCode() <= 299)
				{
					const FCbObject& ResponseObj = Response.GetObject();

					for (FCbFieldView ResultView : ResponseObj[ANSITEXTVIEW("Result")])
					{
						if (RequestIndex >= Batch.Num())
						{
							++RequestIndex;
							continue;
						}
						const TRequestWithStats<FCacheGetChunkRequest>& RequestWithStats = Batch[RequestIndex++];
						RequestWithStats.Stats.Latency = FMonotonicTimeSpan::FromSeconds(HttpResponse->GetStats().GetLatency());

						bool bSucceeded = false;
						FIoHash RawHash;
						uint64 RawSize = 0;
						FSharedBuffer RequestedBytes;
						const FCacheGetChunkRequest& Request = RequestWithStats.Request;
						if (RawHash = ResultView[ANSITEXTVIEW("RawHash")].AsHash(); !RawHash.IsZero())
						{
							if (EnumHasAnyFlags(RequestWithStats.Request.Policy, ECachePolicy::SkipData))
							{
								if (uint64 TotalSize = ResultView[ANSITEXTVIEW("RawSize")].AsUInt64(MAX_uint64); TotalSize != MAX_uint64)
								{
									RawSize = FMath::Min(Request.RawSize, TotalSize - FMath::Min(Request.RawOffset, TotalSize));
									bSucceeded = true;
								}
							}
							else
							{
								const FIoHash FragmentHash = ResultView[ANSITEXTVIEW("FragmentHash")].AsHash();
								const uint64 FragmentOffset = ResultView[ANSITEXTVIEW("FragmentOffset")].AsUInt64(0);
								const bool bFragment = !FragmentHash.IsZero();
								if (const FCbAttachment* Attachment = Response.FindAttachment(bFragment ? FragmentHash : RawHash))
								{
									const FCompressedBuffer& CompressedData = Attachment->AsCompressedBinary();
									if (CompressedData && (bFragment || CompressedData.GetRawHash() == RawHash))
									{
										const uint64 OffsetInFragment = Request.RawOffset - FragmentOffset;
										RawSize = FMath::Min(CompressedData.GetRawSize() - OffsetInFragment, Request.RawSize);
										RequestedBytes = FCompressedBufferReader(CompressedData).Decompress(OffsetInFragment, RawSize);
										bSucceeded = RequestedBytes.GetSize() == RawSize;
									}
								}
								else if (!bFragment)
								{
									// An out-of-bounds access will respond with no buffer.
									RequestedBytes = FUniqueBuffer::Alloc(0).MoveToShared();
									bSucceeded = true;
								}
							}
						}
						bSucceeded ? OnHit(RequestWithStats, MoveTemp(RawHash), RawSize, MoveTemp(RequestedBytes)) : OnMiss(RequestWithStats);
					}
				}
				else if (!bCanceled && (HttpResponse->GetStatusCode() != 404))
				{
					UE_LOGF(LogDerivedDataCache, Display,
						"%ls: Error response received from GetChunks RPC: from %ls. \"%.*ls\"",
						*CacheStore.GetName(), *WriteToString<256>(*HttpResponse), ResponseText.Len(), ResponseText.GetData());
				}

				for (const TRequestWithStats<FCacheGetChunkRequest>& RequestWithStats : Batch.RightChop(RequestIndex))
				{
					if (bCanceled)
					{
						OnCanceled(RequestWithStats);
					}
					else
					{
						OnMiss(RequestWithStats);
					}
				}
			};
			CacheStore.EnqueueAsyncRpc(Owner, BatchRequest.Save().AsObject(), MoveTemp(OnRpcComplete));
		});
	}

private:
	void OnHit(const TRequestWithStats<FCacheGetChunkRequest>& RequestWithStats, FIoHash&& RawHash, uint64 RawSize, FSharedBuffer&& RequestedBytes)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		const FCacheGetChunkRequest& Request = RequestWithStats.Request;
		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache hit for '%ls' from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(Request.Key, '/', Request.Id), *Request.Name);

		// This is a rough estimate of physical read size until Zen communicates stats with each response.
		RequestWithStats.Stats.Sizes.LogicalRead += RawSize;
		RequestWithStats.Stats.Sizes.PhysicalRead += RequestedBytes.GetSize();

		RequestTimer.Stop();

		TRACE_COUNTER_INCREMENT(ZenDDC_GetHit);
		TRACE_COUNTER_ADD(ZenDDC_BytesReceived, int64(RequestWithStats.Stats.Sizes.PhysicalRead));
		OnComplete({Request.Name, Request.Key, Request.Id, Request.RawOffset,
			RawSize, MoveTemp(RawHash), MoveTemp(RequestedBytes), Request.UserData, EStatus::Ok}, RequestWithStats.EndRequest(CacheStore));
	};

	void OnMiss(const TRequestWithStats<FCacheGetChunkRequest>& RequestWithStats)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		const FCacheGetChunkRequest& Request = RequestWithStats.Request;
		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache miss with missing value '%ls' for '%ls' from '%ls'",
			*CacheStore.GetName(), *WriteToString<16>(Request.Id), *WriteToString<96>(Request.Key), *Request.Name);

		RequestTimer.Stop();
		OnComplete(Request.MakeResponse(EStatus::Error), RequestWithStats.EndRequest(CacheStore));
	};

	void OnCanceled(const TRequestWithStats<FCacheGetChunkRequest>& RequestWithStats)
	{
		FRequestTimer RequestTimer(RequestWithStats.Stats);
		const FCacheGetChunkRequest& Request = RequestWithStats.Request;
		UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache miss with canceled request for '%ls' from '%ls'",
			*CacheStore.GetName(), *WriteToString<96>(Request.Key, '/', Request.Id), *Request.Name);

		RequestTimer.Stop();
		OnComplete(Request.MakeResponse(EStatus::Canceled), RequestWithStats.EndRequest(CacheStore));
	};

	FZenCacheStore& CacheStore;
	IRequestOwner& Owner;
	TArray<TRequestWithStats<FCacheGetChunkRequest>, TInlineAllocator<1>> Requests;
	FOnCacheStoreGetChunkComplete OnComplete;
};

void FZenCacheStore::FPutOp::ForwardAsGet(const TRequestWithStats<FCachePutRequest>& RequestWithStats)
{
	const FCacheRecordPolicy Policy = RequestWithStats.Request.Policy.Transform([](ECachePolicy P) { return P | ECachePolicy::Query; });
	const FCacheGetRequest Request[]{{RequestWithStats.Request.Name, RequestWithStats.Request.Record.GetKey(), Policy, RequestWithStats.Request.UserData}};
	TRefCountPtr<FGetOp> GetOp = CacheStore.MakeAsyncOp<FGetOp>(CacheStore, Owner, MakeArrayView(Request),
		[this, OpRef = TRefCountPtr<FPutOp>(this), &RequestWithStats](FCacheGetResponse&& Response, FRequestStats&& GetStats)
		{
			// A put of a partial record will lead to Error if the returned record is partial.
			// Convert Error to Ok if this was a put of a partial record.
			if (Response.Status == EStatus::Error && EnumHasAnyFlags(RequestWithStats.Request.Policy.GetRecordPolicy(), ECachePolicy::PartialRecord))
			{
				Response.Status = EStatus::Ok;
			}

			UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache put %ls for %ls from '%ls'", *CacheStore.GetName(),
				Response.Status == EStatus::Ok ? TEXT("complete") :
				Response.Status == EStatus::Canceled ? TEXT("failed with canceled request") : TEXT("failed"),
				*WriteToString<96>(Response.Record.GetKey()), *Response.Name);

			FRequestStats Stats = RequestWithStats.EndRequest(CacheStore);
			Stats.Append(GetStats);
			OnComplete({Response.Name, Response.Record, Response.UserData, Response.Status}, MoveTemp(Stats));
		});
	GetOp->IssueRequests();
}

void FZenCacheStore::FPutValueOp::ForwardAsGet(const TRequestWithStats<FCachePutValueRequest>& RequestWithStats)
{
	const FCacheGetValueRequest Request[]{{RequestWithStats.Request.Name, RequestWithStats.Request.Key, RequestWithStats.Request.Policy | ECachePolicy::Query, RequestWithStats.Request.UserData}};
	TRefCountPtr<FGetValueOp> GetValueOp = CacheStore.MakeAsyncOp<FGetValueOp>(CacheStore, Owner, MakeArrayView(Request),
		[this, OpRef = TRefCountPtr<FPutValueOp>(this), &RequestWithStats](FCacheGetValueResponse&& Response, FRequestStats&& GetStats)
		{
			UE_LOGF(LogDerivedDataCache, Verbose, "%ls: Cache put %ls for %ls from '%ls'", *CacheStore.GetName(),
				Response.Status == EStatus::Ok ? TEXT("complete") :
				Response.Status == EStatus::Canceled ? TEXT("failed with canceled request") : TEXT("failed"),
				*WriteToString<96>(Response.Key), *Response.Name);

			FRequestStats Stats = RequestWithStats.EndRequest(CacheStore);
			Stats.Append(GetStats);
			OnComplete({Response.Name, Response.Key, Response.Value, Response.UserData, Response.Status}, MoveTemp(Stats));
		});
	GetValueOp->IssueRequests();
}

class FZenCacheStore::FHealthReceiver final : public IHttpReceiver
{
public:
	FHealthReceiver(const FHealthReceiver&) = delete;
	FHealthReceiver& operator=(const FHealthReceiver&) = delete;

	explicit FHealthReceiver(EHealth& OutHealth, FString* OutResponseBody = nullptr, IHttpReceiver* InNext = nullptr)
		: Health(OutHealth)
		, ResponseBody(OutResponseBody)
		, Next(InNext)
	{
		Health = EHealth::Unknown;
	}

private:
	TNotNull<IHttpReceiver*> OnCreate(IHttpResponse& Response) final
	{
		return &BodyReceiver;
	}

	IHttpReceiver* OnComplete(IHttpResponse& Response) final
	{
		FUtf8StringView ResponseStringView(reinterpret_cast<const UTF8CHAR*>(BodyArray.GetData()), IntCastChecked<int32>(BodyArray.Num()));
		// A body received before a transport error may be incomplete, so it does not count as healthy.
		if (Response.GetErrorCode() == EHttpErrorCode::None && ResponseStringView == UTF8TEXTVIEW("OK!"))
		{
			Health = EHealth::Ok;
		}
		else
		{
			Health = EHealth::Error;
		}

		if (ResponseBody)
		{
			*ResponseBody = *WriteToString<64>(ResponseStringView);
		}
		return Next;
	}

private:
	EHealth& Health;
	FString* ResponseBody;
	IHttpReceiver* Next;
	TArray64<uint8> BodyArray;
	FHttpByteArrayReceiver BodyReceiver{ BodyArray, this };
};

class FZenCacheStore::FAsyncHealthReceiver final : public FRequestBase, public IHttpReceiver
{
public:
	FAsyncHealthReceiver(const FAsyncHealthReceiver&) = delete;
	FAsyncHealthReceiver& operator=(const FAsyncHealthReceiver&) = delete;

	FAsyncHealthReceiver(
		THttpUniquePtr<IHttpRequest>&& InRequest,
		IRequestOwner* InOwner,
		Zen::FZenServiceInstance& InZenServiceInstance,
		FOnHealthComplete&& InOnHealthComplete)
		: Request(MoveTemp(InRequest))
		, Owner(InOwner)
		, ZenServiceInstance(InZenServiceInstance)
		, BaseReceiver(Health, nullptr, this)
		, OnHealthComplete(MoveTemp(InOnHealthComplete))
	{
		Request->SendAsync(this, Response);
	}

private:
	// IRequest Interface

	void SetPriority(EPriority Priority) final {}
	void Cancel() final { Monitor->Cancel(); }
	void Wait() final { Monitor->Wait(); }

	// IHttpReceiver Interface

	TNotNull<IHttpReceiver*> OnCreate(IHttpResponse& LocalResponse) final
	{
		Monitor = LocalResponse.GetMonitor();
		Owner->Begin(this);
		return &BaseReceiver;
	}

	bool ShouldRetry(IHttpResponse& LocalResponse)
	{
		if ((LocalResponse.GetErrorCode() == EHttpErrorCode::Connect) ||
			(LocalResponse.GetErrorCode() == EHttpErrorCode::TlsConnect) ||
			(LocalResponse.GetErrorCode() == EHttpErrorCode::TimedOut))
		{
			if (ZenServiceInstance.IsServiceRunningLocally())
			{
				return ZenServiceInstance.TryRecovery(Zen::FZenServiceInstance::ERecoveryMode::Soft);
			}
			return true;
		}

		return false;
	}

	IHttpReceiver* OnComplete(IHttpResponse& LocalResponse) final
	{
		Owner->End(this, [Self = this, &LocalResponse]
		{
			if (Self->ShouldRetry(LocalResponse))
			{
				new FAsyncHealthReceiver(MoveTemp(Self->Request), Self->Owner, Self->ZenServiceInstance, MoveTemp(Self->OnHealthComplete));
				return;
			}

			Self->Request.Reset();
			if (Self->OnHealthComplete)
			{
				// Launch a task for the completion function since it can execute arbitrary code.
				Self->Owner->LaunchTask(TEXT("ZenHealthComplete"), [Self = TRefCountPtr(Self)]
				{
					// Ensuring that the OnRpcComplete method is destroyed by the time we exit this method by moving it to a local scope variable
					FOnHealthComplete LocalOnComplete = MoveTemp(Self->OnHealthComplete);
					LocalOnComplete(Self->Response, Self->Health);
				});
			}
		});
		return nullptr;
	}

private:
	THttpUniquePtr<IHttpRequest> Request;
	THttpUniquePtr<IHttpResponse> Response;
	TRefCountPtr<IHttpResponseMonitor> Monitor;
	IRequestOwner* Owner;
	Zen::FZenServiceInstance& ZenServiceInstance;
	EHealth Health;
	FHealthReceiver BaseReceiver;
	FOnHealthComplete OnHealthComplete;
};

class FZenCacheStore::FRequestAsyncCbPackageReceiver final : public FRequestBase, public Zen::FAsyncCbPackageReceiver
{
public:
	using FOnComplete = TUniqueFunction<void(const THttpUniquePtr<IHttpResponse>& HttpResponse, const FCbPackage& ResponsePackage, FStringView ResponseText)>;

	FRequestAsyncCbPackageReceiver(const FAsyncCbPackageReceiver&) = delete;
	FRequestAsyncCbPackageReceiver& operator=(const FAsyncCbPackageReceiver&) = delete;

	FRequestAsyncCbPackageReceiver(
		THttpUniquePtr<IHttpRequest>&& InRequest,
		IRequestOwner* InOwner,
		Zen::FZenServiceInstance& InZenServiceInstance,
		FOnComplete&& InOnComplete)
		: FAsyncCbPackageReceiver(MoveTemp(InRequest), InZenServiceInstance,
		[Self = this, LocalOnComplete = MoveTemp(InOnComplete)]
		(FAsyncCbPackageReceiver* Receiver) mutable
		{
			Self->Owner->LaunchTask(TEXT("FRequestAsyncCbPackageReceiver::OnComplete"), [Self = TRefCountPtr(Self), InnerOnComplete = MoveTemp(LocalOnComplete)]
			{
				InnerOnComplete(Self->Response, Self->Package, Self->GetPayloadAsString());
			});
		},
		/*MaxAttempts*/ 3,
		/*UseSoftRecovery*/ true)
		, Owner(InOwner)
	{
	}

private:
	// IRequest Interface

	void SetPriority(EPriority Priority) final {}
	void Cancel() final { CopyMonitorRef()->Cancel(); }
	void Wait() final { CopyMonitorRef()->Wait(); }

	// IHttpReceiver Interface

	TNotNull<IHttpReceiver*> OnCreate(IHttpResponse& LocalResponse) final
	{
		{
			TUniqueLock Lock(MonitorMutex);
			Monitor = LocalResponse.GetMonitor();
		}
		Owner->Begin(this);
		return FAsyncCbPackageReceiver::OnCreate(LocalResponse);
	}

	IHttpReceiver* OnComplete(IHttpResponse& LocalResponse) final
	{
		Owner->End(this, [Self = this, &LocalResponse]
		{
			Self->FAsyncCbPackageReceiver::OnComplete(LocalResponse);
		});
		return nullptr;
	}

private:
	TRefCountPtr<IHttpResponseMonitor> CopyMonitorRef()
	{
		TUniqueLock Lock(MonitorMutex);
		return Monitor;
	}

	TRefCountPtr<IHttpResponseMonitor> Monitor;
	IRequestOwner* Owner;
	FMutex MonitorMutex;
};

FZenCacheStore::FZenCacheStore(
	const FZenCacheStoreParams& InParams,
	ICacheStoreOwner& InStoreOwner)
	: ZenService(*InParams.Host)
	, StoreOwner(InStoreOwner)
	, PerformanceEvaluationRequestOwner(EPriority::Low)
{
	Initialize(InParams);
}

FZenCacheStore::FZenCacheStore(
	UE::Zen::FServiceSettings&& InSettings,
	const FZenCacheStoreParams& InParams,
	ICacheStoreOwner& InStoreOwner)
	: ZenService(MoveTemp(InSettings))
	, StoreOwner(InStoreOwner)
	, PerformanceEvaluationRequestOwner(EPriority::Low)
{
	Initialize(InParams);
}

FZenCacheStore::~FZenCacheStore()
{
	TOptional<Tasks::FTimedTaskEvent> Delay;
	{
		TUniqueLock Lock(PerformanceEvaluationMutex);
		bPerformanceEvaluationShutdown = true;
		Delay = MoveTemp(PerformanceEvaluationDelay);
	}
	if (Delay.IsSet())
	{
		Delay->Trigger();
	}
	PerformanceEvaluationRequestOwner.Cancel();
}

bool FZenCacheStore::ReadyWait(const FZenCacheStoreParams& Params)
{
	const float ReadyWaitMs = GIsBuildMachine ? Params.ReadyWaitBuildMachineMs : Params.ReadyWaitMs;
	const bool bReadyWaitRetry = GIsBuildMachine ? Params.bReadyWaitRetryBuildMachine : Params.bReadyWaitRetry;

	const Zen::FZenServiceEndpoint& ZenServiceEndpoint = ZenService.GetInstance().GetEndpoint();

	bool bReady = false;
	uint64 ReadyWaitStartTime = FPlatformTime::Cycles64();
	TStringBuilder<64> ResultContext;
	if (!ZenServiceEndpoint.IsResolved())
	{
		ResultContext.Append(TEXT("Status: no server endpoint was resolved."));
	}

	while (ZenServiceEndpoint.IsResolved())
	{
		uint64 LoopStartTime = FPlatformTime::Cycles64();
		uint32 ReadyWaitMsRemaining = static_cast<uint32>(FMath::Max<double>(0.0, ReadyWaitMs - FPlatformTime::ToMilliseconds64(LoopStartTime - ReadyWaitStartTime)));
		if (ReadyWaitMsRemaining < 1)
		{
			break;
		}

		// Issue a synchronous health/ready request with a limited total time
		FHttpClientParams ReadinessClientParams;
		ReadinessClientParams.Version = EHttpVersion::V2;
		ReadinessClientParams.MaxRequests = 1;
		ReadinessClientParams.MinRequests = 1;

		ReadinessClientParams.TotalTimeoutMs = ReadyWaitMsRemaining;
		ReadinessClientParams.bBypassProxy = Params.bBypassProxy;
		THttpUniquePtr<IHttpClient> ReadinessClient = ConnectionPool->CreateClient(ReadinessClientParams);
		THttpUniquePtr<IHttpRequest> ReadinessRequest = ReadinessClient->TryCreateRequest({.bIgnoreMaxRequests = true});
		SetRequestUri(*ReadinessRequest, ANSITEXTVIEW("/health/ready"));
		ReadinessRequest->SetMethod(EHttpMethod::Get);
		ReadinessRequest->AddAcceptType(EHttpMediaType::Text);
		EHealth Health = EHealth::Unknown;
		FString ResponseString;
		FHealthReceiver HealthReceiver(Health, &ResponseString);
		THttpUniquePtr<IHttpResponse> ReadinessResponse;
		ReadinessRequest->Send(&HealthReceiver, ReadinessResponse);

		if (ReadinessResponse->GetErrorCode() == EHttpErrorCode::None &&
			(ReadinessResponse->GetStatusCode() >= 200 && ReadinessResponse->GetStatusCode() <= 299))
		{
			bReady = Health == EHealth::Ok; // -V547
			ResultContext.Reset();
			ResultContext.Appendf(TEXT("Status: %s."), *ResponseString);
		}
		else
		{
			ResultContext.Reset();
			ResultContext.Appendf(TEXT("ErrorCode: %s, Error: %s, Status: %d, Response: %s."),
					*WriteToString<16>(LexToString(ReadinessResponse->GetErrorCode())),
					ReadinessResponse->GetStatusCode() == 0 ? TEXT("") : *WriteToString<64>(ReadinessResponse->GetError()),
					ReadinessResponse->GetStatusCode(),
					*ResponseString);
		}

		if (bReady || !bReadyWaitRetry)
		{
			break;
		}

		// Sleep zero to 100ms before retrying again
		const double DesiredLoopDuration = FMath::Min<double>(100.0, (double)ReadyWaitMsRemaining);
		FPlatformProcess::Sleep(static_cast<float>(FMath::Max<double>(0.0, DesiredLoopDuration - FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - LoopStartTime))/1000.0));
	}

	if (bReady)
	{
		UE_LOGF(LogDerivedDataCache, Display,
			"%ls: Using ZenServer HTTP service at %ls with namespace %ls. %ls",
			*GetName(), ZenServiceEndpoint.GetName().GetData(), *Namespace, *ResultContext);
	}
	else
	{
		if (ZenService.GetInstance().IsServiceRunningLocally())
		{
			UE_LOGF(LogDerivedDataCache, Warning,
				"%ls: Unable to reach ZenServer HTTP service at %ls with namespace %ls. %ls",
				*GetName(), ZenServiceEndpoint.GetName().GetData(), *Namespace,
				*ResultContext);
		}
		else
		{
			UE_LOGF(LogDerivedDataCache, Display,
				"%ls: Unable to reach ZenServer HTTP service at %ls with namespace %ls. %ls",
				*GetName(), ZenServiceEndpoint.GetName().GetData(), *Namespace,
				*ResultContext);
		}
	}

	return bReady;
}

void FZenCacheStore::Initialize(const FZenCacheStoreParams& Params)
{
	NodeName = Params.Name;
	LastPerformanceEvaluationTicks.store(FDateTime::UtcNow().GetTicks(), std::memory_order_relaxed);
	LastStorageSizeUpdateTicks.store(FDateTime::UtcNow().GetTicks(), std::memory_order_relaxed);
	Namespace = Params.Namespace.ToLower();
	bNamespacedRpcEndpoint = Params.bNamespacedRpcEndpoint;
	if (bNamespacedRpcEndpoint)
	{
		RpcUri = WriteToAnsiString<64>(ANSITEXTVIEW("/z$/"), Namespace, ANSITEXTVIEW("/$rpc"));
	}
	else
	{
		RpcUri = ANSITEXTVIEW("/z$/$rpc");
	}

	const uint32 MaxConnections = uint32(FMath::Clamp(FPlatformMisc::NumberOfCoresIncludingHyperthreads(), 8, 64));
	constexpr uint32 RequestPoolSize = 128;
	constexpr uint32 RequestPoolOverflowSize = 128;

	FHttpConnectionPoolParams ConnectionPoolParams;
	ConnectionPoolParams.MaxConnections = MaxConnections;
	ConnectionPoolParams.MinConnections = MaxConnections;
	ConnectionPool = IHttpManager::Get().CreateConnectionPool(ConnectionPoolParams);

	bool bReady = ReadyWait(Params);

	FHttpClientParams ClientParams;
	ClientParams.MaxRequests = RequestPoolSize + RequestPoolOverflowSize;
	ClientParams.MinRequests = RequestPoolSize;
	ClientParams.LowSpeedLimit = 1;
	ClientParams.LowSpeedTime = 25;
	ClientParams.bBypassProxy = Params.bBypassProxy;
	RequestQueue.Initialize(*ConnectionPool, ClientParams);

	bIsLocalConnection = ZenService.GetInstance().IsServiceRunningLocally() || ZenService.GetInstance().GetServiceSettings().IsAutoLaunch();
	bIsUsable = true;


	// Default to locally launched service getting the Local cache store flag.  Can be overridden by explicit value in config.
	bool bLocal = Params.bLocal.Get(bIsLocalConnection);

	// Default to non-locally launched service getting the Remote cache store flag.  Can be overridden by explicit value in config.
	// In the future this could be extended to allow the Remote flag by default (even for locally launched instances) if they have upstreams configured.
	bool bRemote = Params.bRemote.Get(!bIsLocalConnection);

	DeactivateAtMs = Params.DeactivateAtMs;
	PerformanceEvaluationInterval = FMonotonicTimeSpan::FromMilliseconds(Params.PerformanceEvaluationIntervalMs);
	InitialPerformanceEvaluationInterval = FMonotonicTimeSpan::FromMilliseconds(
		Params.InitialPerformanceEvaluationIntervalMs.Get(Params.PerformanceEvaluationIntervalMs));

	if (Params.bWriteOnly && Params.bReadOnly)
	{
		UE_LOGF(LogDerivedDataCache, Display, "%ls: Bad configuration. Cache store cannot be both readonly and writeonly.", *GetName());
	}
	
	ECacheStoreFlags Flags = ECacheStoreFlags::None;
	Flags |= Params.bWriteOnly ? ECacheStoreFlags::None : ECacheStoreFlags::Query;
	Flags |= Params.bReadOnly ? ECacheStoreFlags::None : ECacheStoreFlags::Store;
	Flags |= bLocal ? ECacheStoreFlags::Local : ECacheStoreFlags::None;
	Flags |= bRemote ? ECacheStoreFlags::Remote : ECacheStoreFlags::None;
	Flags |= Params.bStopStore ? ECacheStoreFlags::StopStore : ECacheStoreFlags::None;

	OperationalFlags = Flags;

	// Passing the readiness check counts as having met the criteria, which limits the initial interval to stores that start deactivated.
	bHasMetPerformanceCriteria.store(bReady, std::memory_order_relaxed);

	if (!bReady)
	{
		Flags = OperationalFlags & ~(ECacheStoreFlags::Store | ECacheStoreFlags::Query);
		if (bIsLocalConnection)
		{
			UE_LOGF(LogDerivedDataCache, Display,
				"%ls: Readiness check failed. "
					"It will be deactivated until responsiveness improves. "
					"If this is consistent, consider disabling this cache store through "
					"the use of the '-ddc=NoZenLocalFallback' or '-ddc=InstalledNoZenLocalFallback' "
					"commandline arguments.",
				*GetName());
		}
		else
		{
			UE_LOGF(LogDerivedDataCache, Display,
				"%ls: Readiness check failed. "
					"It will be deactivated until responsiveness improves. "
					"If this is consistent, consider disabling this cache store through "
					"environment variables or other configuration.",
				*GetName());
		}
		bDeactivatedForPerformance.store(true, std::memory_order_relaxed);
	}

	StoreIndex = StoreOwner.Add(NodeName, this, Flags);
	StoreStats = &StoreOwner.GetStoreStats(StoreIndex);
	StoreStats->SetType(TEXTVIEW("Zen"));
	StoreStats->SetPath(WriteToString<256>(ZenService.GetInstance().GetPath(), TEXTVIEW(" ("), Namespace, TEXTVIEW(")")).ToView());
	bTryEvaluatePerformance = !GIsBuildMachine && (DeactivateAtMs > 0.0f);

	StoreStats->SetAttribute(TEXTVIEW("Namespace"), Namespace);

	// Issue a request for stats as it will be fetched asynchronously and issuing now makes them available sooner for future callers.
	Zen::FZenCacheStats ZenStats;
	ZenService.GetInstance().GetCacheStats(ZenStats);

	MaxBatchPutKB = Params.MaxBatchPutKB;
	CacheRecordBatchSize = Params.RecordBatchSize;
	CacheChunksBatchSize = Params.ChunksBatchSize;

	if (!bReady)
	{
		UpdateStatus();
		SchedulePerformanceEvaluation();
	}
}

bool FZenCacheStore::IsServiceReady()
{
	return ZenService.GetInstance().IsServiceReady();
}

FCompositeBuffer FZenCacheStore::SaveRpcPackage(const FCbPackage& Package)
{
	FLargeMemoryWriter Memory;
	Zen::Http::SaveCbPackage(Package, Memory);
	uint64 PackageMemorySize = Memory.TotalSize();
	return FCompositeBuffer(FSharedBuffer::TakeOwnership(Memory.ReleaseOwnership(), PackageMemorySize, FMemory::Free));
}

void FZenCacheStore::CreateRpcRequest(IRequestOwner& Owner, FHttpRequestQueue::FOnRequest&& OnRequest)
{
	RequestQueue.CreateRequestAsync(Owner, {}, [this, OnRequest = MoveTemp(OnRequest)](THttpUniquePtr<IHttpRequest>&& Request)
	{
		if (Request)
		{
			SetRequestUri(*Request, RpcUri);
			Request->SetMethod(EHttpMethod::Post);
			Request->AddAcceptType(EHttpMediaType::CbPackage);
		}
		OnRequest(MoveTemp(Request));
	});
}

void FZenCacheStore::EnqueueAsyncRpc(IRequestOwner& Owner, FCbObject RequestObject, FOnRpcComplete&& OnComplete)
{
	CreateRpcRequest(Owner, [this, &Owner, RequestObject, OnComplete = MoveTemp(OnComplete)](THttpUniquePtr<IHttpRequest>&& Request) mutable
	{
		if (UNLIKELY(!Request))
		{
			OnComplete({}, {}, {});
			return;
		}
		Request->SetContentType(EHttpMediaType::CbObject);
		Request->SetBody(RequestObject.GetBuffer().MakeOwned());
		// Receiver will self-delete
		FRequestAsyncCbPackageReceiver* Receiver = new FRequestAsyncCbPackageReceiver(
			MoveTemp(Request),
			&Owner,
			ZenService.GetInstance(),
			MoveTemp(OnComplete));
		Receiver->SendAsync();
	}); //-V773
}

void FZenCacheStore::EnqueueAsyncRpc(IRequestOwner& Owner, const FCbPackage& RequestPackage, FOnRpcComplete&& OnComplete)
{
	CreateRpcRequest(Owner, [this, &Owner, RequestPackage, OnComplete = MoveTemp(OnComplete)](THttpUniquePtr<IHttpRequest>&& Request) mutable
	{
		if (UNLIKELY(!Request))
		{
			OnComplete({}, {}, {});
			return;
		}
		Request->SetContentType(EHttpMediaType::CbPackage);
		Request->SetBody(SaveRpcPackage(RequestPackage));
		// Receiver will self-delete
		FRequestAsyncCbPackageReceiver* Receiver = new FRequestAsyncCbPackageReceiver(
			MoveTemp(Request),
			&Owner,
			ZenService.GetInstance(),
			MoveTemp(OnComplete));
		Receiver->SendAsync();
	}); //-V773
}

/**
 * Schedules an evaluation of the performance of the service to execute once the delay has elapsed.
 *
 * Waiting for the delay and executing the request are both asynchronous and both are tracked by the request
 * owner, which means that the owner is not idle from the moment that an evaluation is scheduled until it has
 * completed. Polling the owner is therefore how callers avoid scheduling an evaluation while one is pending.
 */
void FZenCacheStore::SchedulePerformanceEvaluation()
{
	TUniqueLock Lock(PerformanceEvaluationMutex);
	if (bPerformanceEvaluationShutdown)
	{
		return;
	}

	const FMonotonicTimeSpan Interval = bHasMetPerformanceCriteria.load(std::memory_order_relaxed)
		? PerformanceEvaluationInterval
		: InitialPerformanceEvaluationInterval;

	FRequestBarrier Barrier(PerformanceEvaluationRequestOwner);
	Tasks::FTimedTaskEvent& Delay = PerformanceEvaluationDelay.Emplace(TEXT("ZenPerformanceEvaluationDelay"), Interval);
	PerformanceEvaluationRequestOwner.LaunchTask(TEXT("ZenPerformanceEvaluation"), [this] { ExecutePerformanceEvaluation(); }, {Delay});
}

void FZenCacheStore::ExecutePerformanceEvaluation()
{
	IRequestOwner& Owner(PerformanceEvaluationRequestOwner);
	if (PerformanceEvaluationRequestOwner.IsCanceled())
	{
		return;
	}

	RequestQueue.CreateRequestAsync(Owner, {}, [this](THttpUniquePtr<IHttpRequest>&& Request)
	{
		if (UNLIKELY(!Request))
		{
			SchedulePerformanceEvaluation();
			return;
		}
		SetRequestUri(*Request, ANSITEXTVIEW("/health/ready"));
		Request->SetMethod(EHttpMethod::Get);
		Request->AddAcceptType(EHttpMediaType::Text);
		new FAsyncHealthReceiver(MoveTemp(Request), &ImplicitConv<IRequestOwner&>(PerformanceEvaluationRequestOwner), ZenService.GetInstance(),
			[this, StartTime = FMonotonicTimePoint::Now()](const THttpUniquePtr<IHttpResponse>& HttpResponse, EHealth Health)
			{
				// Any non-ok health means we hold off any possibility of reactivating and we don't add the lagency to the stats
				// as the failure may be client-side and instantaneous which will create an artificially low latency measurement.
				if (Health == EHealth::Ok)
				{
					const double LatencySec = HttpResponse->GetStats().GetLatency();
					StoreStats->AddLatency(StartTime, FMonotonicTimePoint::Now(), FMonotonicTimeSpan::FromSeconds(LatencySec));
					if (!bTryEvaluatePerformance || (LatencySec * 1000 <= DeactivateAtMs))
					{
						bHasMetPerformanceCriteria.store(true, std::memory_order_relaxed);
						if (bDeactivatedForPerformance.exchange(false, std::memory_order_relaxed))
						{
							StoreOwner.SetFlags(StoreIndex, OperationalFlags);
							UE_LOGF(LogDerivedDataCache, Display,
								"%ls: Performance has improved and meets minimum performance criteria. "
								"It will be reactivated now.",
								*GetName());
							UpdateStatus();
						}
						return;
					}
				}

				// The store is still deactivated and receives no requests to measure the performance of,
				// which means that scheduling another evaluation is the only way that it can be reactivated.
				SchedulePerformanceEvaluation();
			});
	});
}

void FZenCacheStore::ConditionalUpdateStorageSize()
{
	// Look for an opportunity to measure and evaluate if storage size is acceptable.
	int64 LocalStorageSizeUpdateTicks = LastStorageSizeUpdateTicks.load(std::memory_order_relaxed);
	FTimespan TimespanSinceLastStorageSizeUpdate = FDateTime::UtcNow() - FDateTime(LocalStorageSizeUpdateTicks);

	if (TimespanSinceLastStorageSizeUpdate < FTimespan::FromSeconds(30))
	{
		return;
	}

	if (!LastStorageSizeUpdateTicks.compare_exchange_strong(LocalStorageSizeUpdateTicks, FDateTime::UtcNow().GetTicks()))
	{
		return;
	}

	bool PhysicalSizeIsValid = false;
	double PhysicalSize = 0.0;
	Zen::FZenCacheStats ZenCacheStats;
	if (ZenService.GetInstance().GetCacheStats(ZenCacheStats))
	{
		PhysicalSize += ZenCacheStats.General.Size.Disk + static_cast<double>(ZenCacheStats.CID.Size.Total);
		PhysicalSizeIsValid = true;
	}
	Zen::FZenProjectStats ZenProjectStats;
	if (ZenService.GetInstance().GetProjectStats(ZenProjectStats))
	{
		PhysicalSize += ZenProjectStats.General.Size.Disk;
		PhysicalSizeIsValid = true;
	}
	if (PhysicalSizeIsValid)
	{
		StoreStats->SetTotalPhysicalSize(static_cast<uint64>(PhysicalSize));
	}
}

void FZenCacheStore::ConditionalEvaluatePerformance()
{
	if (!bTryEvaluatePerformance)
	{
		return;
	}

	// Look for an opportunity to measure and evaluate if performance is acceptable.
	int64 LocalLastPerfEvaluationTicks = LastPerformanceEvaluationTicks.load(std::memory_order_relaxed);
	FTimespan TimespanSinceLastPerfEval = FDateTime::UtcNow() - FDateTime(LocalLastPerfEvaluationTicks);

	if (TimespanSinceLastPerfEval < FTimespan::FromSeconds(30))
	{
		return;
	}

	if (!LastPerformanceEvaluationTicks.compare_exchange_strong(LocalLastPerfEvaluationTicks, FDateTime::UtcNow().GetTicks()))
	{
		return;
	}

	// We won the race and get to do the performance check

	uint64 DataPointCount = 0;
	FMonotonicTimeSpan MinimumLatency;
	PerformanceEvaluationTracker.MeasureAndReset(DataPointCount, MinimumLatency);
	if (DataPointCount > 20 && MinimumLatency.ToMilliseconds() > DeactivateAtMs)
	{
		if (!bDeactivatedForPerformance.exchange(true, std::memory_order_relaxed))
		{
			StoreOwner.SetFlags(StoreIndex, OperationalFlags & ~(ECacheStoreFlags::Store | ECacheStoreFlags::Query));
			UE_LOGF(LogDerivedDataCache, Display,
				"%ls: Performance does not meet minimum criteria. "
					"It will be deactivated until performance measurements improve. "
					"If this is consistent, consider disabling this cache store through "
					"environment variables or other configuration.",
				*GetName());
			UpdateStatus();
		}

		// Skip this when an evaluation is already pending, which is possible when requests that were
		// issued before the store was deactivated complete after it was deactivated.
		if (PerformanceEvaluationRequestOwner.Poll())
		{
			SchedulePerformanceEvaluation();
		}
	}
}

void FZenCacheStore::UpdateStatus()
{
	if (bDeactivatedForPerformance.load(std::memory_order_relaxed))
	{
		StoreStats->SetStatus(ECacheStoreStatusCode::Warning, NSLOCTEXT("DerivedDataCache", "DeactivatedForPerformanceOrReadiness", "Deactivated for performance or readiness"));
	}
	else
	{
		StoreStats->SetStatus(ECacheStoreStatusCode::None, {});
	}
}

void FZenCacheStore::Put(
	const TConstArrayView<FCachePutRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheStorePutComplete&& OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ZenDDC::PutCachedRecord);
	TRefCountPtr<FPutOp> PutOp = MakeAsyncOp<FPutOp>(*this, Owner, Requests, MoveTemp(OnComplete));
	PutOp->IssueRequests();
}

void FZenCacheStore::Get(
	const TConstArrayView<FCacheGetRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheStoreGetComplete&& OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ZenDDC::GetCacheRecord);
	TRefCountPtr<FGetOp> GetOp = MakeAsyncOp<FGetOp>(*this, Owner, Requests, MoveTemp(OnComplete));
	GetOp->IssueRequests();
}

void FZenCacheStore::PutValue(
	TConstArrayView<FCachePutValueRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheStorePutValueComplete&& OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ZenDDC::PutValue);
	TRefCountPtr<FPutValueOp> PutValueOp = MakeAsyncOp<FPutValueOp>(*this, Owner, Requests, MoveTemp(OnComplete));
	PutValueOp->IssueRequests();
}

void FZenCacheStore::GetValue(
	TConstArrayView<FCacheGetValueRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheStoreGetValueComplete&& OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ZenDDC::GetValue);
	TRefCountPtr<FGetValueOp> GetValueOp = MakeAsyncOp<FGetValueOp>(*this, Owner, Requests, MoveTemp(OnComplete));
	GetValueOp->IssueRequests();
}

void FZenCacheStore::GetChunks(
	TConstArrayView<FCacheGetChunkRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheStoreGetChunkComplete&& OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ZenDDC::GetChunks);
	TRefCountPtr<FGetChunksOp> GetChunksOp = MakeAsyncOp<FGetChunksOp>(*this, Owner, Requests, MoveTemp(OnComplete));
	GetChunksOp->IssueRequests();
}

void FZenCacheStoreParams::Parse(FStringView NodeName, FStringView Config)
{
	Name = NodeName;

	if (FString ServerId; Config::TryParseValue(Config, TEXTVIEW("ServerID"), ServerId))
	{
		FString ServerEntry;
		const TCHAR* ServerSection = TEXT("StorageServers");
		if (GConfig->GetString(ServerSection, *ServerId, ServerEntry, GEngineIni))
		{
			Parse(NodeName, ServerEntry);
		}
		else
		{
			UE_LOGF(LogDerivedDataCache, Warning, "%ls: Using ServerID=%ls which was not found in [%ls]", *Name, *ServerId, ServerSection);
		}
	}

	Host = ParseConfigParamWithOverrides(NodeName, Config, TEXT("Host"), Host, /*bIsSecret*/false);

	Config::TryParseValue(Config, TEXTVIEW("Namespace"), Namespace);
	Config::TryParseValue(Config, TEXTVIEW("StructuredNamespace"), Namespace);

	LexFromString(bReadOnly, ParseConfigParamWithOverrides(NodeName, Config, TEXT("ReadOnly"), ::LexToString(bReadOnly), /*bIsSecret*/false));
	LexFromString(bWriteOnly, ParseConfigParamWithOverrides(NodeName, Config, TEXT("WriteOnly"), ::LexToString(bWriteOnly), /*bIsSecret*/false));

	if (bReadOnly && bWriteOnly)
	{
		UE_LOGF(LogDerivedDataCache, Display, "%ls: Both ReadOnly and WriteOnly specified.  This cache store will be inactive.", *Name);
	}

	// Sandbox and flush configuration for use in Cold/Warm type use cases
	Config::TryParseValue(Config, TEXTVIEW("Sandbox"), Sandbox);
	Config::TryParseValue(Config, TEXTVIEW("Flush"), bFlush);
	Config::TryParseValue(Config, TEXTVIEW("BypassProxy"), bBypassProxy);
	Config::TryParseValue(Config, TEXTVIEW("NamespacedRpcEndpoint"), bNamespacedRpcEndpoint);

	// Readiness waiting
	Config::TryParseValue(Config, TEXTVIEW("ReadyWait"), ReadyWaitMs);
	Config::TryParseValue(Config, TEXTVIEW("ReadyWaitBuildMachineMs"), ReadyWaitBuildMachineMs);
	Config::TryParseValue(Config, TEXTVIEW("ReadyWaitRetry"), bReadyWaitRetry);
	Config::TryParseValue(Config, TEXTVIEW("ReadyWaitRetryBuildMachine"), bReadyWaitRetryBuildMachine);

	// Performance deactivation
	Config::TryParseValue(Config, TEXTVIEW("DeactivateAt"), DeactivateAtMs);
	Config::TryParseValue(Config, TEXTVIEW("PerformanceEvaluationInterval"), PerformanceEvaluationIntervalMs);
	if (float ExplicitInitialIntervalMs = 0.0f; Config::TryParseValue(Config, TEXTVIEW("InitialPerformanceEvaluationInterval"), ExplicitInitialIntervalMs))
	{
		InitialPerformanceEvaluationIntervalMs = ExplicitInitialIntervalMs;
	}

	// A non-positive interval would re-evaluate a deactivated store in a tight loop, and a non-finite one would never re-evaluate it.
	const auto IsValidInterval = [](float IntervalMs) { return IntervalMs > 0.0f && FMath::IsFinite(IntervalMs); };
	if (!IsValidInterval(PerformanceEvaluationIntervalMs))
	{
		UE_LOGF(LogDerivedDataCache, Warning, "%ls: Ignoring PerformanceEvaluationInterval=%f because it must be positive and finite.", *Name, PerformanceEvaluationIntervalMs);
		PerformanceEvaluationIntervalMs = FZenCacheStoreParams().PerformanceEvaluationIntervalMs;
	}
	if (InitialPerformanceEvaluationIntervalMs.IsSet() && !IsValidInterval(InitialPerformanceEvaluationIntervalMs.GetValue()))
	{
		UE_LOGF(LogDerivedDataCache, Warning, "%ls: Ignoring InitialPerformanceEvaluationInterval=%f because it must be positive and finite.", *Name, InitialPerformanceEvaluationIntervalMs.GetValue());
		InitialPerformanceEvaluationIntervalMs.Reset();
	}

	// Explicit local and remote configuration
	if (bool bExplicitLocal = false; Config::TryParseValue(Config, TEXTVIEW("Local"), bExplicitLocal))
	{
		bLocal = bExplicitLocal;
	}

	if (bool bExplicitRemote = false; Config::TryParseValue(Config, TEXTVIEW("Remote"), bExplicitRemote))
	{
		bRemote = bExplicitRemote;
	}

	// Request batch fracturing configuration
	Config::TryParseValue(Config, TEXTVIEW("MaxBatchPutKB"), MaxBatchPutKB);
	Config::TryParseValue(Config, TEXTVIEW("RecordBatchSize"), RecordBatchSize);
	Config::TryParseValue(Config, TEXTVIEW("ChunksBatchSize"), ChunksBatchSize);
	Config::TryParseValue(Config, TEXTVIEW("StopStore"), bStopStore);
}

bool CreateZenCacheStore(FStringView NodeName, FStringView Config, ICacheStoreOwner& Owner)
{
	FZenCacheStoreParams Params;
	Params.Parse(NodeName, Config);

	if (Params.Host == TEXTVIEW("None"))
	{
		UE_LOGF(LogDerivedDataCache, Log, "%ls: Disabled because Host is set to 'None'", *Params.Name);
		return false;
	}

	if (Params.Namespace.IsEmpty())
	{
		Params.Namespace = FApp::GetProjectName();
		UE_LOGF(LogDerivedDataCache, Warning, "%ls: Missing required parameter 'Namespace', falling back to '%ls'", *Params.Name, *Params.Namespace);
	}

	if (!Params.Host.IsEmpty())
	{
		// if a host is specified we check to see if that is potentially a list of multiple hosts and then benchmark them to find the best to use
		// if the host is empty it just means to connect to localhost, no need to do any benchmarking then
		
		TAnsiStringBuilder<256> ResolvedHost;
		double ResolvedLatency;
		FHttpHostBuilder HostBuilder;
		HostBuilder.AddFromString(Params.Host);

		if (HostBuilder.ResolveHost(/* Warning timeout */ 1.0, 4.0 /* Max duration timeout*/, ResolvedHost, ResolvedLatency))
		{
			Params.Host = FString(ResolvedHost);
		}
		else
		{
			// If we have multiple hosts and fail to resolve any, we don't want to supply an arbitrary one to use.  We should just disable this cache storage layer.
			UE_LOGF(LogDerivedDataCache, Display, "%ls: Disabled due to inability to resolve best host candidate to use, most likely none of the suggested hosts was reachable."
				" Attempted hosts were: '%ls'.", *Params.Name, *HostBuilder.GetHostCandidatesString());
			return false;
		}
	}

	bool bHasSandbox = !Params.Sandbox.IsEmpty();
	bool bUseLocalDataCachePathOverrides = !bHasSandbox;

	FString CachePathOverride;
	if (bUseLocalDataCachePathOverrides && UE::Zen::Private::IsLocalAutoLaunched(Params.Host) && UE::Zen::Private::GetLocalDataCachePathOverride(CachePathOverride))
	{
		if (CachePathOverride == TEXT("None"))
		{
			UE_LOGF(LogDerivedDataCache, Log, "%ls: Disabled because path is set to 'None'", *Params.Name);
			return false;
		}
	}

	TUniquePtr<FZenCacheStore> Backend;

	if (bHasSandbox)
	{
		Zen::FServiceSettings DefaultServiceSettings;
		DefaultServiceSettings.ReadFromConfig();

		if (!DefaultServiceSettings.IsAutoLaunch())
		{
			UE_LOGF(LogDerivedDataCache, Warning, "%ls: Attempting to use a sandbox when there is no default autolaunch configured to inherit settings from.  Cache will be disabled.", *Params.Name);
			return false;
		}

		// Make a unique local instance (not the default local instance) of ZenServer
		Zen::FServiceSettings ServiceSettings;
		ServiceSettings.SettingsVariant.Emplace<Zen::FServiceAutoLaunchSettings>();
		Zen::FServiceAutoLaunchSettings& AutoLaunchSettings = ServiceSettings.SettingsVariant.Get<Zen::FServiceAutoLaunchSettings>();

		const Zen::FServiceAutoLaunchSettings& DefaultAutoLaunchSettings = DefaultServiceSettings.SettingsVariant.Get<Zen::FServiceAutoLaunchSettings>();
		AutoLaunchSettings = DefaultAutoLaunchSettings;
		// Default as one more than the default port to not collide.  Multiple sandboxes will share a desired port, but will get differing effective ports.
		AutoLaunchSettings.DesiredPort++;

		FPaths::NormalizeDirectoryName(AutoLaunchSettings.DataPath);
		AutoLaunchSettings.DataPath += TEXT("_");
		AutoLaunchSettings.DataPath += Params.Sandbox;
		AutoLaunchSettings.bIsDefaultSharedRunContext = false;
		AutoLaunchSettings.bIsDefaultInstance = false;

		// The unique local instances will always limit process lifetime by default for now to avoid accumulating many of them
		AutoLaunchSettings.bLimitProcessLifetime = CVarZenCacheLimitSandboxProcessLifetime.GetValueOnAnyThread();

		// Flush the cache if requested.
		uint32 MultiprocessId = UE::GetMultiprocessId();
		if (Params.bFlush && (MultiprocessId == 0))
		{
			if (!UE::Zen::StopLocalServiceAndDeleteData(*AutoLaunchSettings.DataPath))
			{
				UE_LOGF(LogDerivedDataCache, Warning, "%ls: Zen DDC could not be flushed: an existing instance did not stop when requested or the data could not be deleted.", *Params.Name);
			}
		}

		Backend = MakeUnique<FZenCacheStore>(MoveTemp(ServiceSettings), Params, Owner);
	}
	else
	{
		Backend = MakeUnique<FZenCacheStore>(Params, Owner);
	}

	if (!Backend->IsUsable())
	{
		if (Backend->IsLocalConnection())
		{
			UE_LOGF(LogDerivedDataCache, Warning, "%ls: Failed to contact the service (%ls), will not use it.", *Params.Name, *Backend->GetName());
		}
		else
		{
			UE_LOGF(LogDerivedDataCache, Display, "%ls: Failed to contact the service (%ls), will not use it.", *Params.Name, *Backend->GetName());
		}
		Backend.Reset();
		return false;
	}

	(void)Backend.Release();
	return true;
}

static const TCacheStoreFactory<TEXT("Zen")> ZenFactory(CreateZenCacheStore);

} // namespace UE::DerivedData
