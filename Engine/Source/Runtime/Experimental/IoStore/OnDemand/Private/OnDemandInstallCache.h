// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoDispatcherBackend.h"
#include "IO/IoStoreOnDemand.h"
#include "IO/OnDemandError.h"
#include "IO/GenericHash.h"
#include "Templates/SharedPointer.h"

struct FIoContainerHeader; 

namespace UE::IoStore
{

class FOnDemandContentHandle;
class FOnDemandIoStore;
struct FOnDemandInstallCacheUsage;

using FSharedOnDemandContainer	= TSharedPtr<struct FOnDemandContainer, ESPMode::ThreadSafe>;
using FCasAddr					= FHash96;

template<typename Allocator>
struct TOnDemandChunkInfoList;
using FOnDemandChunkInfoList = TOnDemandChunkInfoList<FDefaultAllocator>;
using FEagerDefragChunkList = TOnDemandChunkInfoList<TInlineAllocator<64>>;

using FSharedInstallCache = TSharedPtr<class IOnDemandInstallCache>;

struct FOnDemandInstallCacheStorageUsage
{
	uint64 MaxSize = 0;
	uint64 TotalSize = 0;
	uint64 ReferencedBlockSize = 0;
};

class FInstallCacheHandle
{
public:
	virtual ~FInstallCacheHandle();
};

class FInstallCachePurgeHandle
{
private:
	EOnDemandInstallCasType CasType = EOnDemandInstallCasType::None;
	uint64 BytesToPurge = 0;

	friend class FOnDemandInstallCache;
};

class IOnDemandInstallCache
	: public IIoDispatcherBackend
{
public:
	virtual										~IOnDemandInstallCache() = default;
	virtual TUniquePtr<FInstallCacheHandle>		BeginInstall() = 0;
	virtual void								PinCachedChunks(
		FInstallCacheHandle& Handle,
		FOnDemandChunkInfoList& Chunks,
		TFunctionRef<void(int32, bool)> OnChunkFound) = 0;
	virtual FResult								PutChunk(EOnDemandInstallCasType CasType, FIoBuffer&& Chunk, const FCasAddr& CasAddr) = 0;
	virtual void								PostPutChunk(FInstallCacheHandle& Handle, EOnDemandInstallCasType CasType) = 0;
	virtual FInstallCachePurgeHandle			BeginPurge(EOnDemandInstallCasType CasType) = 0;
	virtual void								AddToPurge(FInstallCachePurgeHandle& Handle, EOnDemandInstallCasType CasType, uint64 Size) = 0;
	virtual FResult								Purge(const FInstallCachePurgeHandle& Handle) = 0;
	virtual FResult								PurgeAllUnreferenced(EOnDemandInstallCasType CasType, bool bDefrag, const uint64* BytesToPurge = nullptr) = 0;
	virtual FResult								DefragAll(EOnDemandInstallCasType CasType, const uint64* BytesToFree = nullptr) = 0;
	/**
	 * Set the disk quota, at least the configured DiskQuota, and persist it so it replaces the configured one on later starts.
	 * Shrinking purges and defrags down to the new quota first. If referenced blocks keep the cache above it, the quota is
	 * set just large enough to hold them and the purge error is returned.
	 * @param DiskQuota			The new quota, or unset for the configured DiskQuota.
	 * @param OutNewDiskQuota	The quota in effect afterwards, unchanged if it could not be persisted.
	 */
	virtual FResult								SetDiskQuota(EOnDemandInstallCasType CasType, TOptional<uint64> DiskQuota, uint64& OutOldDiskQuota, uint64& OutNewDiskQuota) = 0;
	/** The disk quota in effect, or unset if the CAS is not configured. */
	virtual TOptional<uint64>					GetDiskQuota(EOnDemandInstallCasType CasType) const = 0;
	/**
	 * Estimate what downloading DownloadSizeByCasType would do to each cache, while InFlightSizeByCasType is being
	 * downloaded for other requests. Both are indexed by EOnDemandInstallCasType. Content that must be kept, such as the
	 * cached part of the content being estimated, must be referenced when this is called.
	 */
	virtual TStaticArray<FOnDemandInstallCacheEstimate, EOnDemandInstallCasType::Count> EstimateInstall(
		const TStaticArray<uint64, EOnDemandInstallCasType::Count>& DownloadSizeByCasType,
		const TStaticArray<uint64, EOnDemandInstallCasType::Count>& InFlightSizeByCasType) = 0;
	virtual FResult								EagerDefrag(FInstallCacheHandle& Handle) = 0;
	virtual bool								IsEagerDefragRequired(FInstallCacheHandle& Handle) = 0;
	virtual FResult								ConditionallyFlushInstall(FInstallCacheHandle& Handle) = 0;
	virtual FResult								Verify() = 0;
	virtual FOnDemandInstallCacheUsage			GetCacheUsage() = 0;
};

struct FOnDemandInstallCasConfig
{
	EOnDemandInstallCasType Type = EOnDemandInstallCasType::None;
	FString CasSubdirectory;
	// Starting disk quota, and the smallest that can be set at runtime
	uint64	DiskQuota = 1ull << 30;
	// Persistent storage category whose optional quota follows the disk quotas of the CAS that name it. The General CAS's
	// category also counts the journal, which is in the cache root.
	FString	StorageCategory;
	uint64	MinBlockSize = 32 << 19;
	uint64	MaxBlockSize = 32 << 20;
	uint32	EagerDefragBlockCount = 0;
	// Seconds per count for individual iochunk timestamps. Counters are stored as int16, so
	// smaller values will lead to a smaller addressable timespan. Set to 0 to disable
	// iochunk timestamp tracking.
	uint32	ChunkCreationTimeUnitSeconds = 0;
};

struct FOnDemandInstallCacheConfig
{
	TArray<FOnDemandInstallCasConfig> CasConfig;
	// CAS used for containers mounted without EOnDemandMountOptions::GeneralCache or EOnDemandMountOptions::GfpCache.
	EOnDemandInstallCasType DefaultMountCasType = EOnDemandInstallCasType::General;

	FString IndexedCacheStorageName;
	uint64	JournalMaxSize	= 2ull << 20;
	uint64	MemoryQuota		= 4ull << 20;
	bool	bDropCache		= false;
};

TSharedPtr<IOnDemandInstallCache> MakeOnDemandInstallCache(
	FOnDemandIoStore& IoStore,
	const FOnDemandInstallCacheConfig& Config,
	FString RootDirectory,
	class IDiskCacheGovernor& Governor);

} // namespace UE::IoStore
