// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "Containers/ContainersFwd.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheTraits.h"
#include "Features/IModularFeature.h"
#include "HAL/PlatformMath.h"
#include "Math/NumericLimits.h"
#include "Misc/MonotonicTime.h"
#include "Misc/UEOps.h"
#include "Serialization/CompactBinary.h"
#include "String/StringLiteral.h"
#include "Templates/DontCopy.h"
#include "Templates/TypeHash.h"

#define UE_API DERIVEDDATACACHE_API

class FText;

namespace UE::DerivedData { class FCacheChunk; }
namespace UE::DerivedData { class FCacheRecord; }
namespace UE::DerivedData { class FCacheRequest; }
namespace UE::DerivedData { class FCacheStats; }
namespace UE::DerivedData { class FCacheStoreRequestTimer; }
namespace UE::DerivedData { class FValue; }
namespace UE::DerivedData { class ICacheStoreMaintainer; }
namespace UE::DerivedData { class ICacheStoreStats; }
namespace UE::DerivedData { struct FCacheBatchRequest; }
namespace UE::DerivedData { struct FCacheStoreFlagMasks; }
namespace UE::DerivedData { struct FCacheStoreFullRequestStats; }
namespace UE::DerivedData { enum class ECacheStoreRequestOp : uint8; }
namespace UE::DerivedData { enum class ECacheStoreRequestType : uint8; }
namespace UE::DerivedData { enum class EStatus : uint8; }

namespace UE::DerivedData
{

UE_OPS_NAMESPACE_VISIBLE()

/** Index of a cache store within its owner. */
struct FCacheStoreIndex
{
	uint32 Index = MAX_uint32;
	constexpr explicit operator bool() const { return Index != MAX_uint32; }
	[[nodiscard]] constexpr bool UEOpEquals(const FCacheStoreIndex Other) const { return Index == Other.Index; }
	[[nodiscard]] constexpr bool UEOpLessThan(const FCacheStoreIndex Other) const { return Index < Other.Index; }
	[[nodiscard]] friend uint32 GetTypeHash(const FCacheStoreIndex Self) { return ::GetTypeHash(Self.Index); }
};

/** Index of a request within its owner. */
struct FCacheRequestIndex
{
	uint32 Index = MAX_uint32;
	constexpr explicit operator bool() const { return Index != MAX_uint32; }
	[[nodiscard]] constexpr bool UEOpEquals(const FCacheRequestIndex Other) const { return Index == Other.Index; }
	[[nodiscard]] constexpr bool UEOpLessThan(const FCacheRequestIndex Other) const { return Index < Other.Index; }
	[[nodiscard]] friend uint32 GetTypeHash(const FCacheRequestIndex Self) { return ::GetTypeHash(Self.Index); }
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Interface to a store of cache records and cache values.
 *
 * Functions on this interface may be called from any thread.
 */
class ICacheStore
{
public:
	virtual ~ICacheStore() = default;

	/**
	 * Asynchronous request to put records in the cache.
	 *
	 * Behavior must match the cache record policy in each request. A few of those requirements:
	 * - Store with Query is expected *not* to overwrite an existing record.
	 * - Store without Query is permitted to overwrite an existing record.
	 * - Response must be Error if any value has unrecoverable missing data, unless the policy has PartialRecord.
	 *
	 * @param Requests     Requests with the cache records to store. Records must have a key.
	 * @param Owner        The owner to execute the request within. See IRequestOwner.
	 * @param OnComplete   A callback invoked for every request as it completes or is canceled.
	 */
	virtual void Put(
		TConstArrayView<FCachePutRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutComplete&& OnComplete) = 0;

	/**
	 * Asynchronous request to get records from the cache.
	 *
	 * Behavior must match the cache record policy in each request. A few of those requirements:
	 * - Data is required if the value policy has Query.
	 * - Data must not be in the response if the value policy has SkipData.
	 * - Response must contain values and available data if the record policy has PartialRecord.
	 * - Response must be Error if any required data is missing, even if the record policy has PartialRecord.
	 *
	 * @param Requests     Requests with the keys of the cache records to fetch.
	 * @param Owner        The owner to execute the request within. See IRequestOwner.
	 * @param OnComplete   A callback invoked for every request as it completes or is canceled.
	 */
	virtual void Get(
		TConstArrayView<FCacheGetRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetComplete&& OnComplete) = 0;

	/**
	 * Asynchronous request to put values in the cache.
	 *
	 * @param Requests     Requests with the cache values to store. Requests must have a key.
	 * @param Owner        The owner to execute the request within. See IRequestOwner.
	 * @param OnComplete   A callback invoked for every request as it completes or is canceled.
	 */
	virtual void PutValue(
		TConstArrayView<FCachePutValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCachePutValueComplete&& OnComplete) = 0;

	/**
	 * Asynchronous request to get values from the cache.
	 *
	 * @param Requests     Requests with the keys of the cache values to fetch.
	 * @param Owner        The owner to execute the request within. See IRequestOwner.
	 * @param OnComplete   A callback invoked for every request as it completes or is canceled.
	 */
	virtual void GetValue(
		TConstArrayView<FCacheGetValueRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetValueComplete&& OnComplete) = 0;

	/**
	 * Asynchronous request to get chunks, which are subsets of values, from records or values.
	 *
	 * @param Requests     Requests with the key, ID, offset, and size of each chunk to fetch.
	 * @param Owner        The owner to execute the request within. See IRequestOwner.
	 * @param OnComplete   A callback invoked for every request as it completes or is canceled.
	 */
	virtual void GetChunks(
		TConstArrayView<FCacheGetChunkRequest> Requests,
		IRequestOwner& Owner,
		FOnCacheGetChunkComplete&& OnComplete) = 0;

	/**
	 * Start async processing of the request.
	 *
	 * Call ICacheStoreOwner::TryStart() for the request and process it only if that returns true.
	 * See ICacheStoreOwner::TryStart() for the requirements around processing a request.
	 */
	UE_API virtual void Start(FCacheRequestIndex Request) /*= 0*/;

	/**
	 * Cancel async processing of the request.
	 *
	 * Caller guarantees that the request has returned true from ICacheStoreOwner::TryStart() before calling Cancel().
	 * Must not return until this store has completed processing by calling Complete() or TryRecoverValueData().
	 * Might be called on a started request that this store has already completed.
	 * See ICacheStoreOwner::TryStart() for the requirements around processing a request.
	 */
	UE_API virtual void Cancel(FCacheRequestIndex Request) /*= 0*/;

	/**
	 * Wait on completion of the request.
	 *
	 * The request may not have been started. Wait() must start it through ICacheStoreOwner::TryStart().
	 * Must not return until this store has completed processing by calling Complete() or TryRecoverValueData().
	 * See ICacheStoreOwner::TryStart() for the requirements around processing a request.
	 */
	UE_API virtual void Wait(FCacheRequestIndex Request) /*= 0*/;

	/**
	 * Called by the owner after its WaitForIdle() has completed in-flight requests.
	 */
	virtual void PostOwnerWaitForIdle() {}

	using ERequestOp = ECacheStoreRequestOp;
	using ERequestType = ECacheStoreRequestType;
	using FRequestStats = FCacheStoreFullRequestStats;
	using FRequestTimer = FCacheStoreRequestTimer;

	/** TEMP: Returns the owner that holds the requests that this store processes. */
	virtual ICacheStoreOwner& GetOwner() const = 0;

	/** TEMP: Returns the index that identifies this store within its owner. */
	virtual FCacheStoreIndex GetIndex() const = 0;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * The type of data accessed by a request.
 */
enum class ECacheStoreRequestType : uint8
{
	None = 0,
	Record,
	Value,
};

inline const TCHAR* LexToString(ECacheStoreRequestType CacheStoreRequestType)
{
	switch (CacheStoreRequestType)
	{
	case ECacheStoreRequestType::None:
		return TEXT("None");
	case ECacheStoreRequestType::Record:
		return TEXT("Record");
	case ECacheStoreRequestType::Value:
		return TEXT("Value");
	}

	checkNoEntry();
	return TEXT("Unknown value! (Update LexToString!)");
}

/**
 * The operation performed by the request.
 */
enum class ECacheStoreRequestOp : uint8
{
	None = 0,
	Put,
	Get,
	GetChunk,
};

inline const TCHAR* LexToString(ECacheStoreRequestOp CacheStoreRequestOp)
{
	switch (CacheStoreRequestOp)
	{
	case ECacheStoreRequestOp::None:
		return TEXT("None");
	case ECacheStoreRequestOp::Put:
		return TEXT("Put");
	case ECacheStoreRequestOp::Get:
		return TEXT("Get");
	case ECacheStoreRequestOp::GetChunk:
		return TEXT("GetChunk");
	}

	checkNoEntry();
	return TEXT("Unknown value! (Update LexToString!)");
}

enum class ECacheStoreFlags : uint32
{
	None            = 0,

	/** Accepts requests with a policy of QueryLocal or StoreLocal. Needs matching Query/Store flag. */
	Local           = 1 << 0,
	/** Accepts requests with a policy of QueryRemote or StoreRemote. Needs matching Query/Store flag.*/
	Remote          = 1 << 1,

	/** Accepts requests with a policy of QueryLocal or QueryRemote. Needs matching Local/Remote flag. */
	Query           = 1 << 2,
	/** Accepts requests with a policy of StoreLocal or StoreRemote. Needs matching Local/Remote flag. */
	Store           = 1 << 3,

	/** A put of a record or value contained by this cache store will not store to later cache stores. */
	StopPutStore    = 1 << 4,
	/** A get of a record or value contained by this cache store will not store to later cache stores. */
	StopGetStore    = 1 << 5,
	/** A record or value contained by this cache store will not store to later cache stores. */
	StopStore       = StopPutStore | StopGetStore,
};

ENUM_CLASS_FLAGS(ECacheStoreFlags);

class ICacheStoreOwner
{
public:
	virtual ~ICacheStoreOwner() = default;

	virtual FCacheStoreIndex Add(const FSharedString& Name, ICacheStore* CacheStore, ECacheStoreFlags Flags) = 0;
	virtual void SetFlags(FCacheStoreIndex StoreIndex, ECacheStoreFlags Flags) = 0;
	[[nodiscard]] virtual FCacheStoreFlagMasks GetFlags() const = 0;

	virtual void AddMaintainer(ICacheStoreMaintainer* Maintainer) = 0;
	virtual void RemoveMaintainer(ICacheStoreMaintainer* Maintainer) = 0;

	virtual int32 AddToAsyncTaskCounter(int32 Value) = 0;

	virtual ICacheStoreStats* CreateStats(FCacheStoreIndex StoreIndex, ECacheStoreFlags Flags, FStringView Type, FStringView Name, FStringView Path = {}) = 0;
	virtual void DestroyStats(FCacheStoreIndex StoreIndex, ICacheStoreStats* Stats) = 0;

	virtual const FCacheStats& GetCacheStats() const = 0;

	virtual bool IsShuttingDown() const = 0;
	virtual void SetShuttingDown() = 0;
	virtual void WaitForIdle() = 0;

	/** Accesses a request by index. */
	[[nodiscard]] UE_API virtual FCacheRequest& GetRequest(FCacheRequestIndex Index) /*= 0*/;

	/**
	 * Tries to start processing of the request by the store.
	 *
	 * Call this before anything that can block or that accesses the request.
	 * Returns true at most once for each time the request is sent to the store.
	 * Start() and Wait() may race on TryStart() and neither may return true
	 * if the request is canceled by the owner before TryStart() is called.
	 *
	 * The calling store must register the request with itself in a way that it can
	 * handle Cancel() and Wait() calls for the request *before* it calls TryStart()
	 * because the owner uses this call to gate Cancel() and Wait() calls.
	 *
	 * If TryStart() returns true, the store is required to process the request and
	 * then call either Complete() or TryRecoverValueData() to indicate completion.
	 *
	 * @param StoreIndex   Index of the store that is starting the request.
	 * @param RequestIndex   Index of the request that is being started.
	 * @return true if the caller must process the request, otherwise false.
	 */
	[[nodiscard]] UE_API virtual bool TryStart(FCacheStoreIndex StoreIndex, FCacheRequestIndex RequestIndex) /*= 0*/;

	/**
	 * Conditionally completes processing of a request by a store,
	 * if at least one earlier store may be able to recover missing value data.
	 *
	 * If earlier stores fail to recover the value data the request will be started on the calling
	 * store as a Recover operation. Both query-class and store-class operations may recover data.
	 *
	 * Not valid until TryStart() has returned true for the combination of store and request.
	 * The calling store must not access the request after this function returns true.
	 * The calling store must call Complete() later if this function returns false.
	 *
	 * @param StoreIndex   Index of the store that is releasing ownership.
	 * @param RequestIndex   Index of the request that is being released.
	 * @return true if value recovery has started, otherwise false.
	 */
	[[nodiscard]] UE_API virtual bool TryRecoverValueData(FCacheStoreIndex StoreIndex, FCacheRequestIndex RequestIndex) /*= 0*/;

	/**
	 * Completes processing of a request by a store.
	 *
	 * Not valid until TryStart() has returned true for the combination of store and request.
	 * The calling store must not access the request after this function returns.
	 *
	 * @param StoreIndex   Index of the store that is releasing ownership.
	 * @param RequestIndex   Index of the request that is being released.
	 * @param Status   Status of the operation as processed by the store.
	 */
	UE_API virtual void Complete(FCacheStoreIndex StoreIndex, FCacheRequestIndex RequestIndex, EStatus Status) /*= 0*/;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * A bitmask of cache stores within a cache.
 *
 * Masks may contain bits beyond the number of cache stores in the cache.
 * Combine with at least one mask from FCacheStoreFlagMasks, which only contains valid stores.
 */
struct FCacheStoreMask
{
	/** Maximum number of stores in the cache. */
	static constexpr uint32 MaxStores = sizeof(uint32) * 8;

	/** Mask with bit N set for cache store index N. */
	uint32 Bits = 0;

	/** Returns a mask of no stores. */
	[[nodiscard]] static constexpr FCacheStoreMask None()
	{
		return {0};
	}

	/** Returns a mask of every store. */
	[[nodiscard]] static constexpr FCacheStoreMask All()
	{
		return {MAX_uint32};
	}

	/** Returns a mask of the store. */
	[[nodiscard]] static constexpr FCacheStoreMask Only(const FCacheStoreIndex StoreIndex)
	{
		return {uint32(1) << StoreIndex.Index};
	}

	/** Returns a mask of the stores before the store index. */
	[[nodiscard]] static constexpr FCacheStoreMask EarlierThan(const FCacheStoreIndex StoreIndex)
	{
		return {uint32((uint64(1) << StoreIndex.Index) - 1)};
	}

	/** Returns a mask of the stores after the store index. */
	[[nodiscard]] static constexpr FCacheStoreMask LaterThan(const FCacheStoreIndex StoreIndex)
	{
		return ~EarlierThan({StoreIndex.Index + 1});
	}

	/** Returns a mask of the stores after the store index, or of every store if the index is invalid. */
	[[nodiscard]] static constexpr FCacheStoreMask NextAfter(const FCacheStoreIndex StoreIndex)
	{
		return StoreIndex ? LaterThan(StoreIndex) : All();
	}

	/** Returns the first store in the mask, or an invalid index if the mask is empty. */
	[[nodiscard]] constexpr FCacheStoreIndex FindFirst() const
	{
		return Bits ? FCacheStoreIndex{FPlatformMath::CountTrailingZeros(Bits)} : FCacheStoreIndex{};
	}

	/** Returns true if the mask contains any stores. */
	[[nodiscard]] constexpr explicit operator bool() const { return Bits != 0; }

	[[nodiscard]] constexpr bool UEOpEquals(const FCacheStoreMask Other) const { return Bits == Other.Bits; }

	[[nodiscard]] constexpr bool Contains(const FCacheStoreIndex StoreIndex) const { return Intersects(Only(StoreIndex)); }
	[[nodiscard]] constexpr bool Intersects(const FCacheStoreMask Other) const { return (Bits & Other.Bits) != 0; }

	[[nodiscard]] constexpr FCacheStoreMask operator~() const { return {~Bits}; }
	[[nodiscard]] constexpr FCacheStoreMask operator&(const FCacheStoreMask Other) const { return {Bits & Other.Bits}; }
	[[nodiscard]] constexpr FCacheStoreMask operator|(const FCacheStoreMask Other) const { return {Bits | Other.Bits}; }
	constexpr FCacheStoreMask& operator&=(const FCacheStoreMask Other) { Bits &= Other.Bits; return *this; }
	constexpr FCacheStoreMask& operator|=(const FCacheStoreMask Other) { Bits |= Other.Bits; return *this; }

private:
	struct FIterator
	{
		uint32 Bits;
		[[nodiscard]] constexpr FCacheStoreIndex operator*() const { return {FPlatformMath::CountTrailingZeros(Bits)}; }
		constexpr FIterator& operator++() { Bits &= Bits - 1; return *this; }
		[[nodiscard]] constexpr bool operator!=(const FIterator Other) const { return Bits != Other.Bits; }
	};

	[[nodiscard]] friend constexpr FIterator begin(const FCacheStoreMask& Self) { return {Self.Bits}; }
	[[nodiscard]] friend constexpr FIterator end(const FCacheStoreMask& Self) { return {0}; }
};

/**
 * Masks of which cache stores in a cache have each flag.
 *
 * Flags on the cache may change at any time. Store a snapshot if a consistent view is needed throughout an operation.
 */
struct FCacheStoreFlagMasks
{
	FCacheStoreMask Local;
	FCacheStoreMask Remote;
	FCacheStoreMask Query;
	FCacheStoreMask Store;
	FCacheStoreMask StopPutStore;
	FCacheStoreMask StopGetStore;

	/** Adds the store to the mask of each of its flags. */
	constexpr void Add(const FCacheStoreIndex StoreIndex, const ECacheStoreFlags Flags)
	{
		const FCacheStoreMask StoreMask = FCacheStoreMask::Only(StoreIndex);
		Local |= EnumHasAnyFlags(Flags, ECacheStoreFlags::Local) ? StoreMask : FCacheStoreMask::None();
		Remote |= EnumHasAnyFlags(Flags, ECacheStoreFlags::Remote) ? StoreMask : FCacheStoreMask::None();
		Query |= EnumHasAnyFlags(Flags, ECacheStoreFlags::Query) ? StoreMask : FCacheStoreMask::None();
		Store |= EnumHasAnyFlags(Flags, ECacheStoreFlags::Store) ? StoreMask : FCacheStoreMask::None();
		StopPutStore |= EnumHasAnyFlags(Flags, ECacheStoreFlags::StopPutStore) ? StoreMask : FCacheStoreMask::None();
		StopGetStore |= EnumHasAnyFlags(Flags, ECacheStoreFlags::StopGetStore) ? StoreMask : FCacheStoreMask::None();
	}

	/** Returns the mask of the stores that can be queried with the policy. */
	[[nodiscard]] constexpr FCacheStoreMask GetCanQueryMask(const ECachePolicy Policy) const
	{
		return Query & ((EnumHasAnyFlags(Policy, ECachePolicy::QueryLocal) ? Local : FCacheStoreMask::None()) |
			(EnumHasAnyFlags(Policy, ECachePolicy::QueryRemote) ? Remote : FCacheStoreMask::None()));
	}

	/** Returns the mask of the stores that can be stored to with the policy. */
	[[nodiscard]] constexpr FCacheStoreMask GetCanStoreMask(const ECachePolicy Policy) const
	{
		return Store & ((EnumHasAnyFlags(Policy, ECachePolicy::StoreLocal) ? Local : FCacheStoreMask::None()) |
			(EnumHasAnyFlags(Policy, ECachePolicy::StoreRemote) ? Remote : FCacheStoreMask::None()));
	}
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Operations that can be performed on a cache request.
 *
 * Access to the corresponding request is documented as:
 * - r: Access to read the value(s) on the request.
 * - w: Access to write the value(s) on the request.
 * - d: Access to write data for the value(s) on the request.
 *
 * Values encode access and op class as:
 * 0bxxx'xxx
 *         ^ Access to write data for the value(s) on the request.
 *        ^  Access to write the value(s) on the request.
 *       ^   Access to read value(s) on the request.
 *     ^     Flags a query-class operation.
 *    ^      Flags a store-class operation.
 *   ^       Flags a touch-class operation.
 */
enum class ECacheStoreOp : uint8
{
	/** Construct the request from its source. Access: rwd. */
	Construct      = 0b000'111,
	/** Query the cache store to populate the request. Access: -wd. */
	Query          = 0b001'011,
	/** Query the cache store to populate value data on the request. Access: r-d. */
	Recover        = 0b001'101,
	/** Recover, with fallback to Query if recovery fails. Access: rwd. */
	RecoverOrQuery = 0b001'111,
	/** Store to the cache store from the request. Populate with existing data if the policy allows. Access: rwd. */
	Store          = 0b010'111,
	/** Store to the cache store from the request. Does not populate the request with existing data. Access: r--. */
	Replicate      = 0b010'100,
	/** Refresh the last access time of the entry without transferring or storing data. Access: r--. */
	Touch          = 0b100'100,
	/** Complete and now read-only. Access: r--. */
	Complete       = 0b000'100,
};

constexpr bool CanReadRequest(ECacheStoreOp Op)      { return !!((uint8)Op & 0b000'100); }
constexpr bool CanWriteRequest(ECacheStoreOp Op)     { return !!((uint8)Op & 0b000'010); }
constexpr bool CanWriteRequestData(ECacheStoreOp Op) { return !!((uint8)Op & 0b000'001); }

constexpr bool IsQueryOp(ECacheStoreOp Op) { return !!((uint8)Op & 0b001'000); }
constexpr bool IsStoreOp(ECacheStoreOp Op) { return !!((uint8)Op & 0b010'000); }
constexpr bool IsTouchOp(ECacheStoreOp Op) { return !!((uint8)Op & 0b100'000); }

/** Fixed ID assigned to a value accessed through the public value API. */
[[nodiscard]] UE_API const FValueId& GetCacheValueId();

/**
 * A request for a chunk, which is a subset of a value. Owned by FCacheRequest.
 */
class FCacheChunk
{
public:
	/** The ID of the value containing the chunk. */
	const FValueId& GetId() const { return Id; }
	/** The raw hash that the value containing the chunk must have, otherwise zero. */
	const FIoHash& GetRawHash() const { return RawHash; }
	/** The offset into the raw bytes of the value at which to start fetching. */
	uint64 GetRawOffset() const { return RawOffset; }
	/** The maximum number of raw bytes to fetch. */
	uint64 GetRawSize() const { return RawSize; }
	/** Whether this chunk holds raw data, which it does when satisfied. */
	bool HasRawData() const { return !!RawData; }

private:
	friend FCacheRequest;
	friend FCacheBatchRequest;

	FValueId Id;
	FIoHash RawHash;
	uint64 RawOffset = 0;
	uint64 RawSize = MAX_uint64;
	FSharedBuffer RawData;
};

/**
 * A cache request and response as used by the cache stores.
 *
 * A request accesses either a cache record or a cache value as distinguished by GetType().
 * Value requests hold at most one value, under GetCacheValueId(), have no metadata, and have a uniform policy.
 */
class FCacheRequest
{
public:
	ECacheStoreOp GetOp() const { return Op; }
	ECacheStoreRequestType GetType() const { return Type; }

	const FSharedString& GetName() const { return Name; }
	const FCacheKey& GetKey() const { return Key; }
	const FCacheRecordPolicy& GetPolicy() const { return Policy; }

	UE_API const FCbObject& GetMeta() const;    // Access: r
	UE_API void SetMeta(const FCbObject& Meta); // Access: w

	UE_API TConstArrayView<FValueWithId> GetValues() const;      // Access: r
	UE_API void SetValues(TConstArrayView<FValueWithId> Values); // Access: w

	/** Set the data on the value with Id. Value must exist. Safe to call concurrently for *different* values. */
	UE_API void SetValueData(const FValueId& Id, const FCompressedBuffer& Data); // Access: d

	/**
	 * Subsets of value data that the request expects to load.
	 *
	 * Chunks will only be requested as part of query-class operations.
	 *
	 * When the associated value policy does *not* contain SkipData, the store must populate the value
	 * data and ignore the chunk. Otherwise, the store must populate the chunk data if it is missing.
	 */
	TConstArrayView<FCacheChunk> GetChunks() const { return Chunks; }

	/**
	 * Set the data on the chunk, by index. Data must not be null.
	 *
	 * SetValues must have been called prior to SetChunkData.
	 * Request must hold the value containing the chunk.
	 * RawData must match the range that was requested.
	 * Safe to call concurrently for different chunks but not concurrently with SetValueData for the associated value.
	 */
	UE_API void SetChunkData(int32 ChunkIndex, FSharedBuffer&& RawData); // Access: d

protected:
	FSharedString Name;
	FCacheKey Key;
	FCacheRecordPolicy Policy;
	FCbObject Meta;
	TArray<FValueWithId> Values;
	TArray<FCacheChunk> Chunks;
	ECacheStoreOp Op = ECacheStoreOp::Construct;
	ECacheStoreRequestType Type = ECacheStoreRequestType::None;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

enum class ECacheStoreStatusCode : uint8
{
	None = 0,
	Warning,
	Error,
};

/** Sizes of reads from and writes to a cache store. */
struct FCacheStatsSizes
{
	/** Size of the raw data and metadata that was read from the cache store. */
	uint64 LogicalRead = 0;
	/** Size of the raw data and metadata that was written to the cache store. */
	uint64 LogicalWrite = 0;
	/** Size of the compressed data and anything else that was read from the cache store. */
	uint64 PhysicalRead = 0;
	/** Size of the compressed data and anything else that was written to the cache store. */
	uint64 PhysicalWrite = 0;
};

/** Stats reported by a cache store for one visit of one request. */
struct FCacheStoreRequestStats
{
	/** Sizes read from and written to the cache store to satisfy this request. */
	FCacheStatsSizes Sizes;
	/** Minimum latency to the cache store of any of the individual accesses needed to satisfy this request. */
	FMonotonicTimeSpan Latency = FMonotonicTimeSpan::Infinity();
	/** Approximate CPU time on the main thread that was needed to satisfy this request. */
	FMonotonicTimeSpan MainThreadTime;
	/** Approximate CPU time off the main thread that was needed to satisfy this request. */
	FMonotonicTimeSpan OtherThreadTime;
	/** Mutex that can be used by cache stores that process a request on multiple threads. */
	mutable TDontCopy<FMutex> Mutex;

	UE_API void AddLatency(FMonotonicTimeSpan Latency);

	/** Record a logical read of the metadata and values in the record. */
	UE_API void AddLogicalRead(const FCacheRecord& Record);
	/** Record a logical read of the value. Recorded as 0 if the value has no data. */
	UE_API void AddLogicalRead(const FValue& Value);
	/** Record a logical write of the value. Recorded as 0 if the value has no data. */
	UE_API void AddLogicalWrite(const FValue& Value);
};

/** Stats reported by a cache store for processing of one request. */
struct FCacheStoreFullRequestStats final : FCacheStoreRequestStats
{
	/** A name to identify this request for logging and profiling. An object path is typically sufficient. */
	FSharedString Name;
	/** Bucket that contains the data being accessed by this request. */
	FCacheBucket Bucket;
	/** Wall time at which this the cache store started processing of this request. */
	FMonotonicTimePoint StartTime = FMonotonicTimePoint::Infinity();
	/** Wall time at which this the cache store ended processing of this request. */
	FMonotonicTimePoint EndTime = FMonotonicTimePoint() - FMonotonicTimeSpan::Infinity();
	/** The type of data that was accessed by this request. */
	ECacheStoreRequestType Type = ECacheStoreRequestType::None;
	/** The operation that was performed by this request. */
	ECacheStoreRequestOp Op = ECacheStoreRequestOp::None;
	/** The status with which this request completed. */
	EStatus Status = EStatus::Ok;
};

/**
 * Updates MainThreadTime and OtherThreadTime based on its lifetime.
 *
 * Updates StartTime and EndTime when constructed with full request stats.
 */
class FCacheStoreRequestTimer final
{
public:
	UE_API explicit FCacheStoreRequestTimer(FCacheStoreRequestStats& Stats);
	UE_API explicit FCacheStoreRequestTimer(FCacheStoreFullRequestStats& Stats);
	inline ~FCacheStoreRequestTimer() { Stop(); }

	UE_API void Stop();

	FCacheStoreRequestTimer(const FCacheStoreRequestTimer&) = delete;
	FCacheStoreRequestTimer& operator=(const FCacheStoreRequestTimer&) = delete;

private:
	FCacheStoreRequestStats& Stats;
	FCacheStoreFullRequestStats* FullStats = nullptr;
	FMonotonicTimePoint StartTime;
};

/**
 * Interface to report the status of a cache store and stats for each request that it processes.
 */
class ICacheStoreStats
{
public:
	virtual ~ICacheStoreStats() = default;

	/** Returns the type name of the associated cache store. */
	virtual FStringView GetType() const = 0;
	/** Returns the name of the associated cache store in the hierarchy. */
	virtual FStringView GetName() const = 0;
	/** Returns the path to the associated cache store where applicable. */
	virtual FStringView GetPath() const = 0;

	/** Sets the flags detailing how the associated cache store operates. */
	virtual void SetFlags(ECacheStoreFlags Flags) = 0;
	/** Sets the status of the associated cache store. Persists until the next call. */
	virtual void SetStatus(ECacheStoreStatusCode StatusCode, const FText& Status) = 0;
	/** Sets a named attribute on the associated cache store. Persists until the next call. */
	virtual void SetAttribute(FStringView Key, FStringView Value) = 0;

	/** Adds stats for a single request that was processed by the associated cache store. */
	virtual void AddRequest(const FCacheStoreFullRequestStats& Stats) = 0;

	/** Adds stats for latency for a measurement that was done for the associated cache store. */
	virtual void AddLatency(FMonotonicTimePoint StartTime, FMonotonicTimePoint EndTime, FMonotonicTimeSpan Latency) = 0;

	/** Gets the average latency value for the current time in seconds. */
	virtual double GetAverageLatency() = 0;

	virtual void SetTotalPhysicalSize(uint64 TotalPhysicalSize) = 0;
};

template <typename RequestRangeType, typename OnCompleteType>
inline void CompleteWithStatus(RequestRangeType&& Requests, OnCompleteType&& OnComplete, EStatus Status)
{
	for (const auto& Request : Requests)
	{
		OnComplete(Request.MakeResponse(Status));
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

class FCacheStoreFactory : public IModularFeature
{
public:
	using FCreateFunction = bool (FStringView Name, FStringView Config, ICacheStoreOwner& Owner);
	static FCreateFunction* FindFactory(FStringView SearchName);

protected:
	UE_API FCacheStoreFactory();
	UE_API ~FCacheStoreFactory();

	FCacheStoreFactory(const FCacheStoreFactory&) = delete;
	FCacheStoreFactory& operator=(const FCacheStoreFactory&) = delete;

	FStringView Name;
	FCreateFunction* CreateFunction;
};

template <TStringLiteral InName>
class TCacheStoreFactory : public FCacheStoreFactory
{
public:
	inline explicit TCacheStoreFactory(FCreateFunction* InCreateFunction)
	{
		Name = MakeStringView(InName.Data);
		CreateFunction = InCreateFunction;
	}
};

} // UE::DerivedData

#undef UE_API
