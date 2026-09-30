// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCacheStore.h"

#include "Algo/AnyOf.h"
#include "Algo/BinarySearch.h"
#include "Algo/IsSorted.h"
#include "Algo/Sort.h"
#include "Async/UniqueLock.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "DerivedDataCacheRecord.h"
#include "Memory/SharedBuffer.h"
#include "DerivedDataPrivate.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValue.h"
#include "Features/IModularFeatures.h"
#include "Logging/StructuredLog.h"
#include "Serialization/CompactBinary.h"
#include "Templates/SharedPointer.h"

namespace UE::DerivedData
{

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** Returns the value with the ID from values that are sorted by ID, or null if there is none. */
static const FValueWithId* FindValueWithId(const TConstArrayView<FValueWithId> Values, const FValueId& Id)
{
	const int32 ValueIndex = Algo::BinarySearchBy(Values, Id, &FValueWithId::GetId);
	return ValueIndex != INDEX_NONE ? &Values[ValueIndex] : nullptr;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void ICacheStore::Start(const TConstArrayView<FCacheRequestIndex> Requests)
{
}

void ICacheStore::Cancel(const TConstArrayView<FCacheRequestIndex> Requests)
{
}

void ICacheStore::Wait(const TConstArrayView<FCacheRequestIndex> Requests)
{
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCacheRequest& ICacheStoreOwner::GetRequest(FCacheRequestIndex Index)
{
	UE_LOGFMT(LogDerivedDataCache, Fatal, "GetRequest() is not implemented on this owner.");
}

bool ICacheStoreOwner::TryStart(FCacheStoreIndex StoreIndex, FCacheRequestIndex RequestIndex)
{
	UE_LOGFMT(LogDerivedDataCache, Fatal, "TryStart() is not implemented on this owner.");
}

bool ICacheStoreOwner::TryRecoverValueData(FCacheStoreIndex StoreIndex, FCacheRequestIndex RequestIndex)
{
	UE_LOGFMT(LogDerivedDataCache, Fatal, "TryRecoverValueData() is not implemented on this owner.");
}

void ICacheStoreOwner::Complete(FCacheStoreIndex StoreIndex, FCacheRequestIndex RequestIndex)
{
	UE_LOGFMT(LogDerivedDataCache, Fatal, "Complete() is not implemented on this owner.");
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

const FValueId& GetCacheValueId()
{
	static const FValueId Id = FValueId::FromName(ANSITEXTVIEW("$Value"));
	return Id;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

const FCbObject& FCacheRequest::GetMeta() const
{
	UE_CLOGFMT(!CanReadRequest(Op), LogDerivedDataCache, Fatal,
		"Request is not in a state that allows getting metadata for request for {Key} from '{Name}'.", Key, Name);
	return Meta;
}

void FCacheRequest::SetMeta(const FCbObject& InMeta)
{
	UE_CLOGFMT(!CanWriteRequest(Op), LogDerivedDataCache, Fatal,
		"Request is not in a state that allows setting metadata for request for {Key} from '{Name}'.", Key, Name);
	Meta = InMeta;
}

TConstArrayView<FValueWithId> FCacheRequest::GetValues() const
{
	UE_CLOGFMT(!CanReadRequest(Op), LogDerivedDataCache, Fatal,
		"Request is not in a state that allows getting values for request for {Key} from '{Name}'.", Key, Name);
	return Values;
}

static void CheckValuesForType(const FCacheRequest& Request, const TConstArrayView<FValueWithId> Values)
{
	UE_CLOGFMT(Request.GetType() == ECacheStoreRequestType::Value &&
		(Values.Num() > 1 || (Values.Num() == 1 && Values[0].GetId() != GetCacheValueId())), LogDerivedDataCache, Fatal,
		"Request accesses a cache value and was given {Count} values rather than at most one value with ID {Id} "
		"for {Key} from '{Name}'.", Values.Num(), GetCacheValueId(), Request.GetKey(), Request.GetName());
}

void FCacheRequest::SetValues(TConstArrayView<FValueWithId> InValues)
{
	UE_CLOGFMT(!CanWriteRequest(Op), LogDerivedDataCache, Fatal,
		"Request is not in a state that allows setting values for request for {Key} from '{Name}'.", Key, Name);
	CheckValuesForType(*this, InValues);

	TArray<FIoHash, TInlineAllocator<16>> ChunkValueHashes;
	if (Algo::AnyOf(Chunks, &FCacheChunk::HasRawData))
	{
		ChunkValueHashes.Reserve(Chunks.Num());
		for (const FCacheChunk& Chunk : Chunks)
		{
			const FValueWithId* Value = Chunk.HasRawData() ? FindValueWithId(Values, Chunk.Id) : nullptr;
			ChunkValueHashes.Add(Value ? Value->GetRawHash() : FIoHash());
		}
	}

	Values = InValues;

	if (UNLIKELY(!Algo::IsSorted(Values)))
	{
		Algo::Sort(Values);
	}

	// Discard RawData from any chunk that had its value change.
	for (int32 ChunkIndex = 0; ChunkIndex < ChunkValueHashes.Num(); ++ChunkIndex)
	{
		if (FCacheChunk& Chunk = Chunks[ChunkIndex]; Chunk.HasRawData())
		{
			const FValueWithId* Value = FindValueWithId(Values, Chunk.Id);
			if (!Value || Value->GetRawHash() != ChunkValueHashes[ChunkIndex])
			{
				Chunk.RawData.Reset();
			}
		}
	}
}

void FCacheRequest::SetValueData(const FValueId& Id, const FCompressedBuffer& Data)
{
	UE_CLOGFMT(!CanWriteRequestData(Op), LogDerivedDataCache, Fatal,
		"Request is not in a state that allows setting value data for request for {Key} from '{Name}'.", Key, Name);

	const int32 ValueIndex = Algo::BinarySearchBy(Values, Id, &FValueWithId::GetId);
	UE_CLOGFMT(ValueIndex == INDEX_NONE, LogDerivedDataCache, Fatal,
		"Request does not contain value {Id} for request for {Key} from '{Name}'.", Id, Key, Name);
	FValueWithId& Value = Values.GetData()[ValueIndex];
	UE_CLOGFMT(Value.GetRawHash() != Data.GetRawHash(), LogDerivedDataCache, Fatal,
		"Request contains value {Id} with raw hash {RawHash} when setting value data with raw hash {DataRawHash} for request for {Key} from '{Name}'.",
		Id, Value.GetRawHash(), Data.GetRawHash(), Key, Name);
	UE_CLOGFMT(Value.GetRawSize() != Data.GetRawSize(), LogDerivedDataCache, Fatal,
		"Request contains value {Id} with raw size {RawSize} when setting value data with raw size {DataRawSize} for request for {Key} from '{Name}'.",
		Id, Value.GetRawSize(), Data.GetRawSize(), Key, Name);
	static_cast<FValue&>(Value) = FValue(Data);
}

void FCacheRequest::SetChunkData(const int32 ChunkIndex, FSharedBuffer&& RawData)
{
	UE_CLOGFMT(!Chunks.IsValidIndex(ChunkIndex), LogDerivedDataCache, Fatal,
		"Request with {Count} chunks received invalid index {Index} for request for {Key} from '{Name}'.",
		Chunks.Num(), ChunkIndex, Key, Name);
	FCacheChunk& Chunk = Chunks[ChunkIndex];
	UE_CLOGFMT(!CanWriteRequestData(Op), LogDerivedDataCache, Fatal,
		"Request is not in a state that allows setting the raw data for chunk request for {Key}/{Id} from '{Name}'.", Key, Chunk.Id, Name);
	UE_CLOGFMT(RawData.IsNull(), LogDerivedDataCache, Fatal,
		"Request received null raw data for chunk request for {Key}/{Id} from '{Name}'.", Key, Chunk.Id, Name);
	const FValueWithId* Value = FindValueWithId(Values, Chunk.Id);
	UE_CLOGFMT(!Value || Value->GetRawHash().IsZero(), LogDerivedDataCache, Fatal,
		"Request received raw data without holding the value that contains it for chunk request for {Key}/{Id} from '{Name}'.",
		Key, Chunk.Id, Name);
	UE_CLOGFMT(!Chunk.RawHash.IsZero() && Chunk.RawHash != Value->GetRawHash(), LogDerivedDataCache, Fatal,
		"Request holds a value with raw hash {ActualRawHash} which does not match the requested raw hash {RawHash} "
		"for chunk request for {Key}/{Id} from '{Name}'.", Value->GetRawHash(), Chunk.RawHash, Key, Chunk.Id, Name);
	const uint64 RawSize = FPlatformMath::Min(Chunk.RawSize, Value->GetRawSize() - FPlatformMath::Min(Chunk.RawOffset, Value->GetRawSize()));
	UE_CLOGFMT(RawData.GetSize() != RawSize, LogDerivedDataCache, Fatal,
		"Request received raw data with raw size {ActualRawSize} which does not match the raw size {RawSize} that "
		"the chunk covers in its value for chunk request for {Key}/{Id} from '{Name}'.",
		RawData.GetSize(), RawSize, Key, Chunk.Id, Name);
	Chunk.RawData = MoveTemp(RawData);
}

EStatus FCacheRequest::GetStatus() const
{
	UE_CLOGFMT(!CanWriteRequest(Op) && !CanWriteRequestData(Op), LogDerivedDataCache, Fatal,
		"Request is not in a state that allows getting the status for request for {Key} from '{Name}'.", Key, Name);
	return Status;
}

void FCacheRequest::SetStatus(const EStatus InStatus)
{
	UE_CLOGFMT(!CanWriteRequest(Op) && !CanWriteRequestData(Op), LogDerivedDataCache, Fatal,
		"Request is not in a state that allows setting the status for request for {Key} from '{Name}'.", Key, Name);
	Status = InStatus;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCacheStoreRequestTimer::FCacheStoreRequestTimer(FCacheStoreRequestStats& OutStats)
	: Stats(OutStats)
	, StartTime(FMonotonicTimePoint::Now())
{
}

void FCacheStoreRequestTimer::Stop()
{
	if (StartTime.IsInfinity())
	{
		return;
	}
	const FMonotonicTimePoint EndTime = FMonotonicTimePoint::Now();
	const bool bIsInGameThread = IsInGameThread();
	TUniqueLock Lock(Stats.Mutex.Get());
	(bIsInGameThread ? Stats.MainThreadTime : Stats.OtherThreadTime) += EndTime - StartTime;
	Stats.StartTime = FMath::Min(Stats.StartTime, StartTime);
	Stats.EndTime = FMath::Max(Stats.EndTime, EndTime);
	StartTime = FMonotonicTimePoint::Infinity();
}

void FCacheStoreRequestStats::AddLatency(const FMonotonicTimeSpan InLatency)
{
	if (Latency > InLatency)
	{
		Latency = InLatency;
	}
}

void FCacheStoreRequestStats::AddLogicalRead(const FCacheRecord& Record)
{
	if (const FCbObject& Meta = Record.GetMeta())
	{
		LogicalReadSize += Meta.GetSize();
	}

	for (const FValueWithId& Value : Record.GetValues())
	{
		AddLogicalRead(Value);
	}
}

void FCacheStoreRequestStats::AddLogicalRead(const FValue& Value)
{
	if (Value.HasData())
	{
		LogicalReadSize += Value.GetRawSize();
	}
}

void FCacheStoreRequestStats::AddLogicalWrite(const FValue& Value)
{
	if (Value.HasData())
	{
		LogicalWriteSize += Value.GetRawSize();
	}
}

constexpr static FLazyName CacheStoryFactoryFeatureName = "CacheStoreFactory";

FCacheStoreFactory::FCacheStoreFactory()
{
	IModularFeatures::Get().RegisterModularFeature(CacheStoryFactoryFeatureName, this);
}

FCacheStoreFactory::~FCacheStoreFactory()
{
	IModularFeatures::Get().UnregisterModularFeature(CacheStoryFactoryFeatureName, this);
}

FCacheStoreFactory::FCreateFunction* FCacheStoreFactory::FindFactory(FStringView SearchName)
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	for (FCacheStoreFactory* Factory : ModularFeatures.GetModularFeatureImplementations<FCacheStoreFactory>(CacheStoryFactoryFeatureName))
	{
		if (Factory->Name.Equals(SearchName, ESearchCase::IgnoreCase))
		{
			return Factory->CreateFunction;
		}
	}
	return nullptr;
}

} // UE::DerivedData
