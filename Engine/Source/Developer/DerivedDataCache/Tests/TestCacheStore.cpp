// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "TestCacheStore.h"

#include "Algo/BinarySearch.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequest.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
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

	TConstArrayView<FCachePutRequest> GetPutRequests() const final { return PutRequests; }
	TConstArrayView<FCacheGetRequest> GetGetRequests() const final { return GetRequests; }
	TConstArrayView<FCachePutValueRequest> GetPutValueRequests() const final { return PutValueRequests; }
	TConstArrayView<FCacheGetValueRequest> GetGetValueRequests() const final { return GetValueRequests; }
	TConstArrayView<FCacheGetChunkRequest> GetGetChunkRequests() const final { return GetChunkRequests; }

	void ExecuteAsync() final;

private:
	void Put(
		TConstArrayView<FCachePutRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutComplete&& OnComplete) final;
	void Get(
		TConstArrayView<FCacheGetRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetComplete&& OnComplete) final;
	void PutValue(
		TConstArrayView<FCachePutValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutValueComplete&& OnComplete) final;
	void GetValue(
		TConstArrayView<FCacheGetValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetValueComplete&& OnComplete) final;
	void GetChunks(
		TConstArrayView<FCacheGetChunkRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetChunkComplete&& OnComplete) final;

	ICacheStoreOwner& GetOwner() const final { return StoreOwner; }
	FCacheStoreIndex GetIndex() const final { return StoreIndex; }

	void ExecuteOrQueue(IRequestOwner& Owner, TUniqueFunction<void (bool bCancel)>&& Function);

	struct FRecord
	{
		FCbObject Meta;
		mutable TArray<FValueWithId> Values;
	};

	TArray<FCachePutRequest> PutRequests;
	TArray<FCacheGetRequest> GetRequests;
	TArray<FCachePutValueRequest> PutValueRequests;
	TArray<FCacheGetValueRequest> GetValueRequests;
	TArray<FCacheGetChunkRequest> GetChunkRequests;

	TMap<FIoHash, FCompressedBuffer> ContentMap;
	TMap<FCacheKey, FRecord> RecordMap;
	TMap<FCacheKey, FValue> ValueMap;

	class FAsyncRequest;
	TArray<TRefCountPtr<FAsyncRequest>> Queue;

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
}

FTestCacheStore::~FTestCacheStore()
{
	while (!Queue.IsEmpty())
	{
		ExecuteAsync();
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
	FOnCachePutComplete&& OnComplete)
{
	const int32 Index = PutRequests.Num();
	const int32 Count = Requests.Num();
	PutRequests.Append(Requests.GetData(), Requests.Num());
	TotalRequestCount += Count;

	ExecuteOrQueue(Owner, [this, Index, Count, OnComplete = MoveTemp(OnComplete)](bool bCancel)
	{
		TConstArrayView<FCachePutRequest> Requests = MakeArrayView(PutRequests).Mid(Index, Count);

		if (bCancel)
		{
			CanceledRequestCount += Count;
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

			PRAGMA_DISABLE_DEPRECATION_WARNINGS;
			OnComplete({Request.Name, Key, ApplySkipPolicy(ResponseRecord, Request.Policy), Request.UserData, Status});
			PRAGMA_ENABLE_DEPRECATION_WARNINGS;
		}
	});
}

void FTestCacheStore::Get(
	TConstArrayView<FCacheGetRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheGetComplete&& OnComplete)
{
	const int32 Index = GetRequests.Num();
	const int32 Count = Requests.Num();
	GetRequests.Append(Requests.GetData(), Requests.Num());
	TotalRequestCount += Count;

	ExecuteOrQueue(Owner, [this, Index, Count, OnComplete = MoveTemp(OnComplete)](bool bCancel)
	{
		TConstArrayView<FCacheGetRequest> Requests = MakeArrayView(GetRequests).Mid(Index, Count);

		if (bCancel)
		{
			CanceledRequestCount += Count;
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

			OnComplete({Request.Name, RecordBuilder.Build(), Request.UserData, Status});
		}
	});
}

void FTestCacheStore::PutValue(
	TConstArrayView<FCachePutValueRequest> Requests,
	IRequestOwner& Owner,
	FOnCachePutValueComplete&& OnComplete)
{
	const int32 Index = PutValueRequests.Num();
	const int32 Count = Requests.Num();
	PutValueRequests.Append(Requests.GetData(), Requests.Num());
	TotalRequestCount += Count;

	ExecuteOrQueue(Owner, [this, Index, Count, OnComplete = MoveTemp(OnComplete)](bool bCancel)
	{
		TConstArrayView<FCachePutValueRequest> Requests = MakeArrayView(PutValueRequests).Mid(Index, Count);

		if (bCancel)
		{
			CanceledRequestCount += Count;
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

			OnComplete({Request.Name, Request.Key, ApplySkipPolicy(ResponseValue, Request.Policy), Request.UserData, Status});
		}
	});
}

void FTestCacheStore::GetValue(
	TConstArrayView<FCacheGetValueRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheGetValueComplete&& OnComplete)
{
	const int32 Index = GetValueRequests.Num();
	const int32 Count = Requests.Num();
	GetValueRequests.Append(Requests.GetData(), Requests.Num());
	TotalRequestCount += Count;

	ExecuteOrQueue(Owner, [this, Index, Count, OnComplete = MoveTemp(OnComplete)](bool bCancel)
	{
		TConstArrayView<FCacheGetValueRequest> Requests = MakeArrayView(GetValueRequests).Mid(Index, Count);

		if (bCancel)
		{
			CanceledRequestCount += Count;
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
			OnComplete({Request.Name, Request.Key, MoveTemp(Value), Request.UserData, bOk ? EStatus::Ok : EStatus::Error});
		}
	});
}

void FTestCacheStore::GetChunks(
	TConstArrayView<FCacheGetChunkRequest> Requests,
	IRequestOwner& Owner,
	FOnCacheGetChunkComplete&& OnComplete)
{
	const int32 Index = GetChunkRequests.Num();
	const int32 Count = Requests.Num();
	GetChunkRequests.Append(Requests.GetData(), Requests.Num());
	TotalRequestCount += Count;

	ExecuteOrQueue(Owner, [this, Index, Count, OnComplete = MoveTemp(OnComplete)](bool bCancel)
	{
		TConstArrayView<FCacheGetChunkRequest> Requests = MakeArrayView(GetChunkRequests).Mid(Index, Count);

		if (bCancel)
		{
			CanceledRequestCount += Count;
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
					RawSize, Value.GetRawHash(), MoveTemp(RawData), Request.UserData, Status});
			}
			else
			{
				OnComplete(Request.MakeResponse(EStatus::Error));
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

void FTestCacheStore::ExecuteAsync()
{
	TArray<TRefCountPtr<FAsyncRequest>> Requests;
	Swap(Requests, Queue);
	for (const TRefCountPtr<FAsyncRequest>& Request : Requests)
	{
		Request->Wait();
	}
}

ITestCacheStore* CreateTestCacheStore(const TCHAR* Name, ICacheStoreOwner& Owner, const ECacheStoreFlags Flags, const ETestCacheStoreFlags TestFlags)
{
	return new FTestCacheStore(Name, Owner, Flags, TestFlags);
}

} // UE::DerivedData

#endif // WITH_LOW_LEVEL_TESTS
