// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "TestCacheStore.h"

#include "Algo/AllOf.h"
#include "Algo/BinarySearch.h"
#include "Compression/CompressedBuffer.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequest.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
#include "Memory/SharedBuffer.h"
#include "Serialization/CompactBinary.h"
#include "Templates/Function.h"

namespace UE::DerivedData
{

class FTestCacheStore final : public ITestCacheStore
{
public:
	FTestCacheStore(const TCHAR* Name, ICacheStoreOwner& Owner, ECacheStoreFlags Flags, ETestCacheStoreFlags TestFlags);
	~FTestCacheStore() final;

	FTestCacheStore(const FTestCacheStore&) = delete;
	FTestCacheStore& operator=(const FTestCacheStore&) = delete;

	ECacheStoreFlags GetFlags() const final { return CacheStoreFlags; }
	uint32 GetTotalRequestCount() const final { return TotalRequestCount; }
	uint32 GetCanceledRequestCount() const final { return CanceledRequestCount; }

	void AddRecord(const FCacheKey& Key, TConstArrayView<FValueWithId> Values, const FCbObject* Meta = nullptr) final;
	TConstArrayView<FValueWithId> FindRecord(const FCacheKey& Key, FCbObject* OutMeta = nullptr) const final;

	void AddValue(const FCacheKey& Key, const FValue& Value) final;
	FValue FindValue(const FCacheKey& Key) const final;

	void AddContent(const FCompressedBuffer& Content) final;
	FCompressedBuffer FindContent(const FIoHash& RawHash, uint64 RawSize) const final;

	TConstArrayView<FTestCacheStoreRequest> GetStartedRequests() const final { return StartedRequests; }
	TConstArrayView<FCacheKey> GetWaitStartedRequests() const final { return WaitStartedRequests; }

	void ExecuteAsync() final;

private:
	void Put(
		TConstArrayView<FCachePutRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheStorePutComplete&& OnComplete) final;
	void Get(
		TConstArrayView<FCacheGetRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheStoreGetComplete&& OnComplete) final;
	void PutValue(
		TConstArrayView<FCachePutValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheStorePutValueComplete&& OnComplete) final;
	void GetValue(
		TConstArrayView<FCacheGetValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheStoreGetValueComplete&& OnComplete) final;
	void GetChunks(
		TConstArrayView<FCacheGetChunkRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheStoreGetChunkComplete&& OnComplete) final;

	void Start(FCacheRequestIndex Index) final;
	void Cancel(FCacheRequestIndex Index) final;
	void Wait(FCacheRequestIndex Index) final;

	ICacheStoreOwner& GetOwner() const final { return StoreOwner; }
	FCacheStoreIndex GetIndex() const final { return StoreIndex; }

	void ExecuteOrQueue(IRequestOwner& Owner, TUniqueFunction<void (bool bCancel)>&& Function);

	FTestCacheStoreRequest& AddStartedRequest(
		ECacheStoreOp Op,
		ECacheStoreRequestType Type,
		const FSharedString& Name,
		const FCacheKey& Key,
		const FCacheRecordPolicy& Policy);
	void CancelStartedRequests(int32 StartedIndex, int32 Count);

	struct FQueuedRequest
	{
		FCacheRequestIndex Index;
		int32 StartedIndex = INDEX_NONE;
	};

	bool TryStartRequest(FCacheRequestIndex Index);
	void ExecuteQueuedRequest(FCacheRequestIndex Index);
	void ExecuteRequest(FCacheRequestIndex Index);

	bool ExecuteQuery(FCacheRequest& Request, FCacheStoreRequestStats& Stats, EStatus& OutStatus) const;
	bool ExecuteRecover(FCacheRequest& Request, FCacheStoreRequestStats& Stats, EStatus& OutStatus) const;
	bool ExecuteStore(FCacheRequest& Request, FCacheStoreRequestStats& Stats, EStatus& OutStatus);
	bool HoldsPopulatedValues(const FCacheRequest& Request) const;

	bool LoadChunks(FCacheRequest& Request, TConstArrayView<FValueWithId> SourceValues, FCacheStoreRequestStats& Stats) const;

	bool FindEntry(ECacheStoreRequestType Type, const FCacheKey& Key, FCbObject& OutMeta, TArray<FValueWithId>& OutValues) const;
	void StoreEntry(ECacheStoreRequestType Type, const FCacheKey& Key, const FCbObject& Meta, TConstArrayView<FValueWithId> Values);

	struct FRecord
	{
		FCbObject Meta;
		mutable TArray<FValueWithId> Values;
	};

	TArray<FTestCacheStoreRequest> StartedRequests;
	TArray<FCacheKey> WaitStartedRequests;

	TMap<FIoHash, FCompressedBuffer> ContentMap;
	TMap<FCacheKey, FRecord> RecordMap;
	TMap<FCacheKey, FValue> ValueMap;

	class FAsyncRequest;
	TArray<TRefCountPtr<FAsyncRequest>> Queue;

	TArray<FQueuedRequest> RequestQueue;

	uint32 TotalRequestCount = 0;
	uint32 CanceledRequestCount = 0;
	ECachePolicy CacheStorePolicy;
	const ECacheStoreFlags CacheStoreFlags;
	const ETestCacheStoreFlags TestFlags;

	ICacheStoreOwner& StoreOwner;
	FCacheStoreIndex StoreIndex;
};

class FTestCacheStore::FAsyncRequest final : public FRequestBase
{
public:
	FAsyncRequest(IRequestOwner& InOwner, TUniqueFunction<void (bool bCancel)>&& InBody)
		: Owner(InOwner)
		, Body(MoveTemp(InBody))
	{
		Owner.Begin(this);
	}

	void SetPriority(EPriority Priority) final
	{
	}

	void Cancel() final
	{
		if (Body)
		{
			auto MovedBody = MoveTemp(Body);
			Body.Reset();
			Owner.End(this, MovedBody, true);
		}
	}

	void Wait() final
	{
		if (Body)
		{
			auto MovedBody = MoveTemp(Body);
			Body.Reset();
			Owner.End(this, MovedBody, false);
		}
	}

private:
	IRequestOwner& Owner;
	TUniqueFunction<void (bool bCancel)> Body;
};

FTestCacheStore::FTestCacheStore(const TCHAR* Name, ICacheStoreOwner& Owner, const ECacheStoreFlags Flags, const ETestCacheStoreFlags InTestFlags)
	: CacheStorePolicy(ECachePolicy::None)
	, CacheStoreFlags(Flags)
	, TestFlags(InTestFlags)
	, StoreOwner(Owner)
{
	CacheStorePolicy |= EnumHasAllFlags(Flags, ECacheStoreFlags::Query | ECacheStoreFlags::Local) ? ECachePolicy::QueryLocal : ECachePolicy::None;
	CacheStorePolicy |= EnumHasAllFlags(Flags, ECacheStoreFlags::Store | ECacheStoreFlags::Local) ? ECachePolicy::StoreLocal : ECachePolicy::None;
	CacheStorePolicy |= EnumHasAllFlags(Flags, ECacheStoreFlags::Query | ECacheStoreFlags::Remote) ? ECachePolicy::QueryRemote : ECachePolicy::None;
	CacheStorePolicy |= EnumHasAllFlags(Flags, ECacheStoreFlags::Store | ECacheStoreFlags::Remote) ? ECachePolicy::StoreRemote : ECachePolicy::None;

	StoreIndex = Owner.Add({Name}, this, CacheStoreFlags);
	Owner.GetStoreStats(StoreIndex).SetType(TEXTVIEW("Test"));
}

FTestCacheStore::~FTestCacheStore()
{
	while (!Queue.IsEmpty() || !RequestQueue.IsEmpty())
	{
		ExecuteAsync();
	}
}

static void AddValueSizes(FCacheStatsSizes& Sizes, const FValue& Value, const bool bWrite)
{
	if (Value.HasData())
	{
		(bWrite ? Sizes.LogicalWrite : Sizes.LogicalRead) += Value.GetRawSize();
		(bWrite ? Sizes.PhysicalWrite : Sizes.PhysicalRead) += Value.GetData().GetCompressedSize();
	}
}

static void AddMetaSizes(FCacheStatsSizes& Sizes, const FCbObject& Meta, const bool bWrite)
{
	if (Meta)
	{
		(bWrite ? Sizes.LogicalWrite : Sizes.LogicalRead) += Meta.GetSize();
		(bWrite ? Sizes.PhysicalWrite : Sizes.PhysicalRead) += Meta.GetSize();
	}
}

void FTestCacheStore::AddRecord(const FCacheKey& Key, TConstArrayView<FValueWithId> Values, const FCbObject* Meta)
{
	FRecord& Record = RecordMap.FindOrAdd(Key);

	if (Meta && *Meta)
	{
		Record.Meta = *Meta;
	}

	Record.Values = Values;
	Record.Values.Sort();

	for (FValueWithId& Value : Record.Values)
	{
		AddContent(Value.GetData());
	}
}

TConstArrayView<FValueWithId> FTestCacheStore::FindRecord(const FCacheKey& Key, FCbObject* OutMeta) const
{
	if (const FRecord* Record = RecordMap.Find(Key))
	{
		if (OutMeta)
		{
			*OutMeta = Record->Meta;
		}
		for (FValueWithId& Value : Record->Values)
		{
			if (!Value.HasData())
			{
				if (FCompressedBuffer Content = FindContent(Value.GetRawHash(), Value.GetRawSize()))
				{
					Value = FValueWithId(Value.GetId(), MoveTemp(Content));
				}
			}
		}
		return Record->Values;
	}
	return {};
}

void FTestCacheStore::AddValue(const FCacheKey& Key, const FValue& Value)
{
	AddContent(Value.GetData());
	ValueMap.Emplace(Key, Value);
}

FValue FTestCacheStore::FindValue(const FCacheKey& Key) const
{
	if (const FValue* Value = ValueMap.Find(Key))
	{
		if (!Value->HasData())
		{
			if (FCompressedBuffer Content = FindContent(Value->GetRawHash(), Value->GetRawSize()))
			{
				return FValue(MoveTemp(Content));
			}
		}
		return *Value;
	}
	return {};
}

void FTestCacheStore::AddContent(const FCompressedBuffer& Content)
{
	if (Content)
	{
		ContentMap.Emplace(Content.GetRawHash(), Content);
	}
}

FCompressedBuffer FTestCacheStore::FindContent(const FIoHash& RawHash, uint64 RawSize) const
{
	if (const FCompressedBuffer* Content = ContentMap.Find(RawHash); Content && Content->GetRawSize() == RawSize)
	{
		return *Content;
	}
	return {};
}

void FTestCacheStore::Put(
	TConstArrayView<FCachePutRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheStorePutComplete&& OnComplete)
{
	const int32 StartedIndex = StartedRequests.Num();
	for (const FCachePutRequest& Request : Requests)
	{
		FTestCacheStoreRequest& Started = AddStartedRequest(ECacheStoreOp::Store, ECacheStoreRequestType::Record,
			Request.Name, Request.Record.GetKey(), Request.Policy);
		Started.Meta = Request.Record.GetMeta();
		Started.Values = Request.Record.GetValues();
	}
	TotalRequestCount += Requests.Num();

	ExecuteOrQueue(Owner, [this, StartedIndex, Requests = TArray<FCachePutRequest>(Requests), OnComplete = MoveTemp(OnComplete)](bool bCancel)
	{
		if (bCancel)
		{
			CancelStartedRequests(StartedIndex, Requests.Num());
			return CompleteWithStatus(Requests, OnComplete, EStatus::Canceled);
		}

		for (const FCachePutRequest& Request : Requests)
		{
			const FCacheRecord& Record = Request.Record;
			const FCacheKey& Key = Record.GetKey();
			const ECachePolicy RecordPolicy = Request.Policy.GetRecordPolicy();

			FCacheRecord ResponseRecord = Record;
			EStatus Status = EStatus::Error;

			if (EnumHasAnyFlags(CacheStorePolicy, RecordPolicy & ECachePolicy::Store))
			{
				// Overwrite the existing record when the store is not allowed to query for it.
				const bool bReplaceExisting = !EnumHasAnyFlags(CacheStorePolicy, RecordPolicy & ECachePolicy::Query);
				const bool bPartial = EnumHasAnyFlags(RecordPolicy, ECachePolicy::PartialRecord);

				FRecord* Existing = RecordMap.Find(Key);

				FCbObject NewMeta;
				TArray<FValueWithId> NewValues;
				Status = EStatus::Ok;

				if (Existing && !bReplaceExisting)
				{
					// Merge into the existing record. Try to fill missing values from the request.
					NewMeta = Existing->Meta ? Existing->Meta : Record.GetMeta();
					NewValues = Existing->Values;
					for (FValueWithId& Value : NewValues)
					{
						if (!Value.HasData())
						{
							if (const FValueWithId& NewValue = Record.GetValue(Value.GetId());
								NewValue && NewValue.HasData() && NewValue.GetRawHash() == Value.GetRawHash())
							{
								Value = NewValue;
							}
							else if (!bPartial &&
								EnumHasAnyFlags(CacheStorePolicy, Request.Policy.GetValuePolicy(Value.GetId()) & ECachePolicy::Store))
							{
								Status = EStatus::Error;
							}
						}
					}
				}
				else
				{
					// Fresh insert or overwrite. Try to fill missing values from the existing record.
					NewMeta = Record.GetMeta();
					NewValues = Record.GetValues();
					for (FValueWithId& Value : NewValues)
					{
						if (!Value.HasData() && Existing)
						{
							if (const int32 ValueIndex = Algo::BinarySearchBy(Existing->Values, Value.GetId(), &FValueWithId::GetId);
								Existing->Values.IsValidIndex(ValueIndex) &&
								Existing->Values[ValueIndex].HasData() &&
								Existing->Values[ValueIndex].GetRawHash() == Value.GetRawHash())
							{
								Value = Existing->Values[ValueIndex];
							}
						}
						if (!Value.HasData() && !bPartial &&
							EnumHasAnyFlags(CacheStorePolicy, Request.Policy.GetValuePolicy(Value.GetId()) & ECachePolicy::Store))
						{
							Status = EStatus::Error;
						}
					}
				}

				if (Status == EStatus::Ok)
				{
					FRecord& Stored = RecordMap.FindOrAdd(Key);
					Stored.Meta = MoveTemp(NewMeta);
					Stored.Values = MoveTemp(NewValues);
					Stored.Values.Sort();
					for (const FValueWithId& Value : Stored.Values)
					{
						AddContent(Value.GetData());
					}

					FCacheRecordBuilder RecordBuilder(Key);
					if (Stored.Meta)
					{
						RecordBuilder.SetMeta(CopyTemp(Stored.Meta));
					}
					for (const FValueWithId& Value : Stored.Values)
					{
						RecordBuilder.AddValue(Value);
					}
					ResponseRecord = RecordBuilder.Build();
				}
			}

			OnComplete({Request.Name, ApplySkipPolicy(ResponseRecord, Request.Policy), Request.UserData, Status}, {});
		}
	});
}

void FTestCacheStore::Get(
	TConstArrayView<FCacheGetRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheStoreGetComplete&& OnComplete)
{
	const int32 StartedIndex = StartedRequests.Num();
	for (const FCacheGetRequest& Request : Requests)
	{
		AddStartedRequest(ECacheStoreOp::Query, ECacheStoreRequestType::Record, Request.Name, Request.Key, Request.Policy);
	}
	TotalRequestCount += Requests.Num();

	ExecuteOrQueue(Owner, [this, StartedIndex, Requests = TArray<FCacheGetRequest>(Requests), OnComplete = MoveTemp(OnComplete)](bool bCancel)
	{
		if (bCancel)
		{
			CancelStartedRequests(StartedIndex, Requests.Num());
			return CompleteWithStatus(Requests, OnComplete, EStatus::Canceled);
		}

		for (const FCacheGetRequest& Request : Requests)
		{
			EStatus Status = EStatus::Error;
			FCacheRecordBuilder RecordBuilder(Request.Key);

			const ECachePolicy RecordPolicy = Request.Policy.GetRecordPolicy();
			if (RecordMap.Contains(Request.Key))
			{
				Status = EStatus::Ok;

				FCbObject Meta;
				const TConstArrayView<FValueWithId> Values = FindRecord(Request.Key, &Meta);

				if (!EnumHasAnyFlags(RecordPolicy, ECachePolicy::SkipMeta) && Meta)
				{
					RecordBuilder.SetMeta(MoveTemp(Meta));
				}

				for (const FValueWithId& Value : Values)
				{
					const ECachePolicy ValuePolicy = Request.Policy.GetValuePolicy(Value.GetId());
					if (!EnumHasAnyFlags(CacheStorePolicy, ValuePolicy & ECachePolicy::Query))
					{
						RecordBuilder.AddValue(Value.RemoveData());
						continue;
					}
					if (!Value.HasData())
					{
						Status = EStatus::Error;
						if (!EnumHasAnyFlags(RecordPolicy, ECachePolicy::PartialRecord))
						{
							RecordBuilder = FCacheRecordBuilder(Request.Key);
							break;
						}
					}
					RecordBuilder.AddValue(EnumHasAnyFlags(ValuePolicy, ECachePolicy::SkipData) ? Value.RemoveData() : Value);
				}
			}

			OnComplete({Request.Name, RecordBuilder.Build(), Request.UserData, Status}, {});
		}
	});
}

void FTestCacheStore::PutValue(
	TConstArrayView<FCachePutValueRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheStorePutValueComplete&& OnComplete)
{
	const int32 StartedIndex = StartedRequests.Num();
	for (const FCachePutValueRequest& Request : Requests)
	{
		FTestCacheStoreRequest& Started = AddStartedRequest(ECacheStoreOp::Store, ECacheStoreRequestType::Value,
			Request.Name, Request.Key, Request.Policy);
		Started.Values.Emplace(GetCacheValueId(), Request.Value);
	}
	TotalRequestCount += Requests.Num();

	ExecuteOrQueue(Owner, [this, StartedIndex, Requests = TArray<FCachePutValueRequest>(Requests), OnComplete = MoveTemp(OnComplete)](bool bCancel)
	{
		if (bCancel)
		{
			CancelStartedRequests(StartedIndex, Requests.Num());
			return CompleteWithStatus(Requests, OnComplete, EStatus::Canceled);
		}

		for (const FCachePutValueRequest& Request : Requests)
		{
			FValue ResponseValue = Request.Value;
			EStatus Status = EStatus::Error;

			if (EnumHasAnyFlags(CacheStorePolicy, Request.Policy & ECachePolicy::Store))
			{
				if (EnumHasAnyFlags(CacheStorePolicy, Request.Policy & ECachePolicy::Query))
				{
					if (FValue ExistingValue = FindValue(Request.Key); ExistingValue.HasData())
					{
						ResponseValue = MoveTemp(ExistingValue);
						Status = EStatus::Ok;
					}
				}
				if (Status == EStatus::Error && Request.Value.HasData())
				{
					AddValue(Request.Key, Request.Value);
					Status = EStatus::Ok;
				}
			}

			OnComplete({Request.Name, Request.Key, ApplySkipPolicy(ResponseValue, Request.Policy), Request.UserData, Status}, {});
		}
	});
}

void FTestCacheStore::GetValue(
	TConstArrayView<FCacheGetValueRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheStoreGetValueComplete&& OnComplete)
{
	const int32 StartedIndex = StartedRequests.Num();
	for (const FCacheGetValueRequest& Request : Requests)
	{
		AddStartedRequest(ECacheStoreOp::Query, ECacheStoreRequestType::Value, Request.Name, Request.Key, Request.Policy);
	}
	TotalRequestCount += Requests.Num();

	ExecuteOrQueue(Owner, [this, StartedIndex, Requests = TArray<FCacheGetValueRequest>(Requests), OnComplete = MoveTemp(OnComplete)](bool bCancel)
	{
		if (bCancel)
		{
			CancelStartedRequests(StartedIndex, Requests.Num());
			return CompleteWithStatus(Requests, OnComplete, EStatus::Canceled);
		}

		for (const FCacheGetValueRequest& Request : Requests)
		{
			bool bOk = false;
			FValue Value;
			if (EnumHasAnyFlags(CacheStorePolicy, Request.Policy & ECachePolicy::Query))
			{
				Value = FindValue(Request.Key);
				if (Value.HasData())
				{
					bOk = true;
					if (EnumHasAnyFlags(Request.Policy, ECachePolicy::SkipData))
					{
						Value = Value.RemoveData();
					}
				}
			}
			OnComplete({Request.Name, Request.Key, MoveTemp(Value), Request.UserData, bOk ? EStatus::Ok : EStatus::Error}, {});
		}
	});
}

void FTestCacheStore::GetChunks(
	TConstArrayView<FCacheGetChunkRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheStoreGetChunkComplete&& OnComplete)
{
	TotalRequestCount += Requests.Num();

	// Chunk requests are not recorded because FCacheChunk cannot be constructed outside of FCacheRequest.
	ExecuteOrQueue(Owner, [this, Requests = TArray<FCacheGetChunkRequest>(Requests), OnComplete = MoveTemp(OnComplete)](bool bCancel)
	{
		if (bCancel)
		{
			CanceledRequestCount += Requests.Num();
			return CompleteWithStatus(Requests, OnComplete, EStatus::Canceled);
		}

		for (const FCacheGetChunkRequest& Request : Requests)
		{
			FValue Value;
			if (EnumHasAnyFlags(CacheStorePolicy, Request.Policy & ECachePolicy::Query))
			{
				if (Request.Id.IsNull())
				{
					Value = FindValue(Request.Key);
				}
				else
				{
					TConstArrayView<FValueWithId> Values = FindRecord(Request.Key);
					const int32 ValueIndex = Algo::BinarySearchBy(Values, Request.Id, &FValueWithId::GetId);
					if (Values.IsValidIndex(ValueIndex))
					{
						Value = Values[ValueIndex];
					}
				}

				if (Value == FValue::Null && !Request.RawHash.IsZero())
				{
					if (const FCompressedBuffer* Content = ContentMap.Find(Request.RawHash))
					{
						Value = FValue(*Content);
					}
				}
			}

			if (!(Value == FValue::Null) && (Request.RawHash.IsZero() || Request.RawHash == Value.GetRawHash()))
			{
				const uint64 RawOffset = FMath::Min(Value.GetRawSize(), Request.RawOffset);
				const uint64 RawSize = FMath::Min(Value.GetRawSize() - RawOffset, Request.RawSize);
				FSharedBuffer RawData;
				const bool bExistsOnly = EnumHasAnyFlags(Request.Policy, ECachePolicy::SkipData);
				if (Value.HasData() && !bExistsOnly)
				{
					FCompressedBufferReader ValueReader(Value.GetData());
					RawData = ValueReader.Decompress(RawOffset, RawSize);
				}
				const EStatus Status = bExistsOnly || RawData.GetSize() == RawSize ? EStatus::Ok : EStatus::Error;
				OnComplete({Request.Name, Request.Key, Request.Id, Request.RawOffset,
					RawSize, Value.GetRawHash(), MoveTemp(RawData), Request.UserData, Status}, {});
			}
			else
			{
				OnComplete(Request.MakeResponse(EStatus::Error), {});
			}
		}
	});
}

void FTestCacheStore::ExecuteOrQueue(IRequestOwner& Owner, TUniqueFunction<void (bool bCancel)>&& Function)
{
	if (EnumHasAnyFlags(TestFlags, ETestCacheStoreFlags::Async))
	{
		TRefCountPtr<FAsyncRequest> Request = new FAsyncRequest(Owner, MoveTemp(Function));
		if (EnumHasAnyFlags(TestFlags, ETestCacheStoreFlags::Wait))
		{
			Request->Wait();
		}
		else
		{
			Queue.Emplace(MoveTemp(Request));
		}
	}
	else
	{
		Function(false);
	}
}

FTestCacheStoreRequest& FTestCacheStore::AddStartedRequest(
	const ECacheStoreOp Op,
	const ECacheStoreRequestType Type,
	const FSharedString& Name,
	const FCacheKey& Key,
	const FCacheRecordPolicy& Policy)
{
	FTestCacheStoreRequest& Started = StartedRequests.Emplace_GetRef();
	Started.Op = Op;
	Started.Type = Type;
	Started.Name = Name;
	Started.Key = Key;
	Started.Policy = Policy;
	return Started;
}

void FTestCacheStore::CancelStartedRequests(const int32 StartedIndex, const int32 Count)
{
	for (FTestCacheStoreRequest& Started : MakeArrayView(StartedRequests).Mid(StartedIndex, Count))
	{
		Started.bCanceled = true;
	}
	CanceledRequestCount += Count;
}

void FTestCacheStore::ExecuteAsync()
{
	TArray<TRefCountPtr<FAsyncRequest>> Requests;
	Swap(Requests, Queue);
	for (const TRefCountPtr<FAsyncRequest>& Request : Requests)
	{
		Request->Wait();
	}

	const TArray<FQueuedRequest> QueuedRequests = RequestQueue;
	for (const FQueuedRequest& QueuedRequest : QueuedRequests)
	{
		const int32 QueueIndex = RequestQueue.IndexOfByPredicate([&QueuedRequest](const FQueuedRequest& Other)
		{
			return Other.StartedIndex == QueuedRequest.StartedIndex;
		});
		if (QueueIndex != INDEX_NONE)
		{
			RequestQueue.RemoveAt(QueueIndex);
			ExecuteRequest(QueuedRequest.Index);
		}
	}
}

void FTestCacheStore::Start(const FCacheRequestIndex Index)
{
	const bool bQueue = EnumHasAnyFlags(TestFlags, ETestCacheStoreFlags::Async) && !EnumHasAnyFlags(TestFlags, ETestCacheStoreFlags::Wait);
	if (TryStartRequest(Index) && !bQueue)
	{
		ExecuteQueuedRequest(Index);
	}
}

void FTestCacheStore::Cancel(const FCacheRequestIndex Index)
{
	const int32 QueueIndex = RequestQueue.IndexOfByPredicate([Index](const FQueuedRequest& Other) { return Other.Index.Index == Index.Index; });
	if (QueueIndex == INDEX_NONE)
	{
		return;
	}

	StartedRequests[RequestQueue[QueueIndex].StartedIndex].bCanceled = true;
	RequestQueue.RemoveAt(QueueIndex);
	++CanceledRequestCount;

	StoreOwner.Complete(StoreIndex, Index, EStatus::Canceled, {});
}

void FTestCacheStore::Wait(const FCacheRequestIndex Index)
{
	if (!RequestQueue.ContainsByPredicate([Index](const FQueuedRequest& Other) { return Other.Index.Index == Index.Index; }) &&
		TryStartRequest(Index))
	{
		WaitStartedRequests.Add(StoreOwner.GetRequest(Index).GetKey());
	}

	ExecuteQueuedRequest(Index);
}

bool FTestCacheStore::TryStartRequest(const FCacheRequestIndex Index)
{
	// The owner requires registration before TryStart() to allow it to route Cancel() and Wait() to this store.
	// This store is not thread-safe which means that those calls cannot arrive until this function has returned.
	if (!StoreOwner.TryStart(StoreIndex, Index))
	{
		return false;
	}

	const FCacheRequest& Request = StoreOwner.GetRequest(Index);
	FTestCacheStoreRequest& Started = AddStartedRequest(Request.GetOp(), Request.GetType(),
		Request.GetName(), Request.GetKey(), Request.GetPolicy());
	Started.Index = Index;
	if (CanReadRequest(Request.GetOp()))
	{
		Started.Meta = Request.GetMeta();
		Started.Values = Request.GetValues();
	}
	Started.Chunks = Request.GetChunks();

	RequestQueue.Add({Index, StartedRequests.Num() - 1});
	++TotalRequestCount;
	return true;
}

void FTestCacheStore::ExecuteQueuedRequest(const FCacheRequestIndex Index)
{
	const int32 QueueIndex = RequestQueue.IndexOfByPredicate([Index](const FQueuedRequest& Other) { return Other.Index.Index == Index.Index; });
	if (QueueIndex != INDEX_NONE)
	{
		RequestQueue.RemoveAt(QueueIndex);
		ExecuteRequest(Index);
	}
}

void FTestCacheStore::ExecuteRequest(const FCacheRequestIndex Index)
{
	FCacheRequest& Request = StoreOwner.GetRequest(Index);

	FCacheStoreRequestStats Stats;
	EStatus Status = EStatus::Error;
	bool bMissingData = false;
	{
		FCacheStoreRequestTimer Timer(Stats);
		switch (Request.GetOp())
		{
		case ECacheStoreOp::Query:
			bMissingData = ExecuteQuery(Request, Stats, Status);
			break;
		case ECacheStoreOp::Recover:
			ExecuteRecover(Request, Stats, Status);
			break;
		case ECacheStoreOp::RecoverOrQuery:
			if (!ExecuteRecover(Request, Stats, Status))
			{
				Stats.Sizes = FCacheStatsSizes();
				bMissingData = ExecuteQuery(Request, Stats, Status);
			}
			break;
		case ECacheStoreOp::Store:
		case ECacheStoreOp::Replicate:
			bMissingData = ExecuteStore(Request, Stats, Status);
			break;
		case ECacheStoreOp::Touch:
			Status = EStatus::Ok;
			break;
		default:
			checkNoEntry();
			break;
		}
	}

	if (bMissingData && StoreOwner.TryRecoverValueData(StoreIndex, Index, MoveTemp(Stats)))
	{
		return;
	}
	StoreOwner.Complete(StoreIndex, Index, Status, MoveTemp(Stats));
}

bool FTestCacheStore::ExecuteQuery(FCacheRequest& Request, FCacheStoreRequestStats& Stats, EStatus& OutStatus) const
{
	const FCacheRecordPolicy& Policy = Request.GetPolicy();
	const ECachePolicy RecordPolicy = Policy.GetRecordPolicy();

	FCbObject Meta;
	TArray<FValueWithId> Values;
	if (!EnumHasAnyFlags(CacheStorePolicy, RecordPolicy & ECachePolicy::Query) ||
		!FindEntry(Request.GetType(), Request.GetKey(), Meta, Values))
	{
		OutStatus = EStatus::Error;
		return false;
	}

	bool bMissingData = false;
	TArray<FValueWithId> ResponseValues;
	ResponseValues.Reserve(Values.Num());
	for (const FValueWithId& Value : Values)
	{
		const ECachePolicy ValuePolicy = Policy.GetValuePolicy(Value.GetId());
		if (!EnumHasAnyFlags(CacheStorePolicy, ValuePolicy & ECachePolicy::Query))
		{
			ResponseValues.Add(Value.RemoveData());
			continue;
		}
		bMissingData |= !Value.HasData();
		ResponseValues.Add(EnumHasAnyFlags(ValuePolicy, ECachePolicy::SkipData) ? Value.RemoveData() : Value);
	}

	if (EnumHasAnyFlags(RecordPolicy, ECachePolicy::SkipMeta))
	{
		Meta = FCbObject();
	}
	AddMetaSizes(Stats.Sizes, Meta, /*bWrite*/ false);
	for (const FValueWithId& Value : ResponseValues)
	{
		AddValueSizes(Stats.Sizes, Value, /*bWrite*/ false);
	}

	Request.SetMeta(Meta);
	Request.SetValues(ResponseValues);
	const bool bHasChunkData = LoadChunks(Request, Values, Stats);
	OutStatus = !bMissingData && bHasChunkData ? EStatus::Ok : EStatus::Error;
	return bMissingData;
}

bool FTestCacheStore::ExecuteRecover(FCacheRequest& Request, FCacheStoreRequestStats& Stats, EStatus& OutStatus) const
{
	const FCacheRecordPolicy& Policy = Request.GetPolicy();
	if (!EnumHasAnyFlags(CacheStorePolicy, Policy.GetRecordPolicy() & ECachePolicy::Query))
	{
		OutStatus = EStatus::Error;
		return false;
	}

	bool bHasValueData = true;
	for (const FValueWithId& Value : Request.GetValues())
	{
		const ECachePolicy ValuePolicy = Policy.GetValuePolicy(Value.GetId());
		if (Value.HasData() || EnumHasAnyFlags(ValuePolicy, ECachePolicy::SkipData))
		{
			continue;
		}
		FCompressedBuffer Content;
		if (EnumHasAnyFlags(CacheStorePolicy, ValuePolicy & ECachePolicy::Query))
		{
			Content = FindContent(Value.GetRawHash(), Value.GetRawSize());
		}
		if (Content)
		{
			AddValueSizes(Stats.Sizes, FValue(Content), /*bWrite*/ false);
			Request.SetValueData(Value.GetId(), Content);
		}
		else
		{
			bHasValueData = false;
		}
	}

	const bool bOk = LoadChunks(Request, Request.GetValues(), Stats) && bHasValueData;
	OutStatus = bOk ? EStatus::Ok : EStatus::Error;
	return bOk;
}

bool FTestCacheStore::ExecuteStore(FCacheRequest& Request, FCacheStoreRequestStats& Stats, EStatus& OutStatus)
{
	const ECacheStoreRequestType Type = Request.GetType();
	const FCacheKey& Key = Request.GetKey();
	const FCacheRecordPolicy& Policy = Request.GetPolicy();
	const ECachePolicy RecordPolicy = Policy.GetRecordPolicy();
	const bool bCanWriteRequest = CanWriteRequest(Request.GetOp());

	if (!EnumHasAnyFlags(CacheStorePolicy, RecordPolicy & ECachePolicy::Store))
	{
		OutStatus = !bCanWriteRequest && HoldsPopulatedValues(Request) ? EStatus::Ok : EStatus::Error;
		return false;
	}

	const bool bPartial = !bCanWriteRequest || EnumHasAnyFlags(RecordPolicy, ECachePolicy::PartialRecord);
	const bool bReplaceExisting = !EnumHasAnyFlags(CacheStorePolicy, RecordPolicy & ECachePolicy::Query);

	const TConstArrayView<FValueWithId> RequestValues = Request.GetValues();
	FCacheStatsSizes WriteSizes;
	FCbObject Meta;
	TArray<FValueWithId> Values;
	if (bReplaceExisting || !FindEntry(Type, Key, Meta, Values))
	{
		Meta = Request.GetMeta();
		Values = RequestValues;
		AddMetaSizes(WriteSizes, Meta, /*bWrite*/ true);
		for (const FValueWithId& Value : Values)
		{
			AddValueSizes(WriteSizes, Value, /*bWrite*/ true);
		}
	}
	else if (!Meta)
	{
		Meta = Request.GetMeta();
		AddMetaSizes(WriteSizes, Meta, /*bWrite*/ true);
	}

	bool bMissingData = false;
	for (FValueWithId& Value : Values)
	{
		if (Value.HasData())
		{
			continue;
		}
		const int32 RequestValueIndex = Algo::BinarySearchBy(RequestValues, Value.GetId(), &FValueWithId::GetId);
		if (RequestValues.IsValidIndex(RequestValueIndex) &&
			RequestValues[RequestValueIndex].HasData() &&
			RequestValues[RequestValueIndex].GetRawHash() == Value.GetRawHash())
		{
			Value = RequestValues[RequestValueIndex];
			AddValueSizes(WriteSizes, Value, /*bWrite*/ true);
		}
		else if (FCompressedBuffer Content = FindContent(Value.GetRawHash(), Value.GetRawSize()))
		{
			Value = FValueWithId(Value.GetId(), MoveTemp(Content));
		}
		else if (EnumHasAnyFlags(CacheStorePolicy, Policy.GetValuePolicy(Value.GetId()) & ECachePolicy::Store))
		{
			bMissingData = true;
		}
	}

	const bool bOk = !bMissingData || bPartial;
	if (bOk)
	{
		Stats.Sizes += WriteSizes;
		StoreEntry(Type, Key, Meta, Values);
	}
	if (bCanWriteRequest)
	{
		Request.SetMeta(Meta);
		Request.SetValues(Values);
	}
	OutStatus = bOk ? EStatus::Ok : EStatus::Error;
	return !bOk;
}

bool FTestCacheStore::HoldsPopulatedValues(const FCacheRequest& Request) const
{
	FCbObject Meta;
	TArray<FValueWithId> Values;
	if (!EnumHasAnyFlags(CacheStorePolicy, Request.GetPolicy().GetRecordPolicy() & ECachePolicy::Query) ||
		!FindEntry(Request.GetType(), Request.GetKey(), Meta, Values))
	{
		return false;
	}

	return Algo::AllOf(Request.GetValues(), [&Values](const FValueWithId& Value)
	{
		const FValueWithId* HeldValue = Values.FindByPredicate([&Value](const FValueWithId& Held) { return Held.GetId() == Value.GetId(); });
		return !Value.HasData() || (HeldValue && HeldValue->HasData() && HeldValue->GetRawHash() == Value.GetRawHash());
	});
}

bool FTestCacheStore::LoadChunks(FCacheRequest& Request, const TConstArrayView<FValueWithId> SourceValues, FCacheStoreRequestStats& Stats) const
{
	const FCacheRecordPolicy& Policy = Request.GetPolicy();
	const TConstArrayView<FCacheChunk> Chunks = Request.GetChunks();

	bool bHasChunkData = true;
	for (int32 ChunkIndex = 0; ChunkIndex < Chunks.Num(); ++ChunkIndex)
	{
		const FCacheChunk& Chunk = Chunks[ChunkIndex];
		const ECachePolicy ValuePolicy = Policy.GetValuePolicy(Chunk.GetId());

		if (Chunk.HasRawData() || !EnumHasAnyFlags(ValuePolicy, ECachePolicy::SkipData))
		{
			continue;
		}

		const int32 ValueIndex = Algo::BinarySearchBy(SourceValues, Chunk.GetId(), &FValueWithId::GetId);
		const FValueWithId* Value = SourceValues.IsValidIndex(ValueIndex) ? &SourceValues[ValueIndex] : nullptr;
		FCompressedBuffer Content;
		if (Value && EnumHasAnyFlags(CacheStorePolicy, ValuePolicy & ECachePolicy::Query) &&
			(Chunk.GetRawHash().IsZero() || Chunk.GetRawHash() == Value->GetRawHash()))
		{
			Content = Value->HasData() ? Value->GetData() : FindContent(Value->GetRawHash(), Value->GetRawSize());
		}
		if (!Content)
		{
			bHasChunkData = false;
			continue;
		}

		const uint64 RawOffset = FMath::Min(Value->GetRawSize(), Chunk.GetRawOffset());
		const uint64 RawSize = FMath::Min(Value->GetRawSize() - RawOffset, Chunk.GetRawSize());
		FSharedBuffer RawData = RawSize ? FCompressedBufferReader(Content).Decompress(RawOffset, RawSize) : FUniqueBuffer::Alloc(0).MoveToShared();
		if (RawData.GetSize() != RawSize || RawData.IsNull())
		{
			bHasChunkData = false;
			continue;
		}
		Stats.Sizes.LogicalRead += RawSize;
		Stats.Sizes.PhysicalRead += RawSize;
		Request.SetChunkData(ChunkIndex, MoveTemp(RawData));
	}
	return bHasChunkData;
}

bool FTestCacheStore::FindEntry(
	const ECacheStoreRequestType Type,
	const FCacheKey& Key,
	FCbObject& OutMeta,
	TArray<FValueWithId>& OutValues) const
{
	if (Type == ECacheStoreRequestType::Value)
	{
		if (!ValueMap.Contains(Key))
		{
			return false;
		}
		OutValues.Emplace(GetCacheValueId(), FindValue(Key));
		return true;
	}
	else
	{
		if (!RecordMap.Contains(Key))
		{
			return false;
		}
		OutValues = FindRecord(Key, &OutMeta);
		return true;
	}
}

void FTestCacheStore::StoreEntry(
	const ECacheStoreRequestType Type,
	const FCacheKey& Key,
	const FCbObject& Meta,
	const TConstArrayView<FValueWithId> Values)
{
	if (Type == ECacheStoreRequestType::Value)
	{
		if (!Values.IsEmpty())
		{
			AddValue(Key, Values[0]);
		}
		return;
	}
	else
	{
		FRecord& Record = RecordMap.FindOrAdd(Key);
		Record.Meta = Meta;
		Record.Values = Values;
		Record.Values.Sort();
		for (const FValueWithId& Value : Record.Values)
		{
			AddContent(Value.GetData());
		}
	}
}

ITestCacheStore* CreateTestCacheStore(const TCHAR* Name, ICacheStoreOwner& Owner, const ECacheStoreFlags Flags, const ETestCacheStoreFlags TestFlags)
{
	return new FTestCacheStore(Name, Owner, Flags, TestFlags);
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
