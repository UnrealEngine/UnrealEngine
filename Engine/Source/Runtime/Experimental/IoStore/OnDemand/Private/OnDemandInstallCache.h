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

struct FOnDemandInstallCacheStorageUsage
{
	uint64 MaxSize = 0;
	uint64 TotalSize = 0;
	uint64 ReferencedBlockSize = 0;
};

class IOnDemandInstallCache 
	: public IIoDispatcherBackend
{
public:
	virtual										~IOnDemandInstallCache() = default;
	virtual bool								IsChunkCached(const FCasAddr& CasAddr, bool* bOutIsPendingWrite = nullptr) = 0;
	virtual TResult<bool>						PutChunk(EOnDemandInstallCasType CasType, FIoBuffer&& Chunk, const FCasAddr& CasAddr) = 0;
	virtual FResult								Purge(EOnDemandInstallCasType CasType, uint64 BytesToInstall) = 0;
	virtual FResult								PurgeAllUnreferenced(EOnDemandInstallCasType CasType, bool bDefrag, const uint64* BytesToPurge = nullptr) = 0;
	virtual FResult								DefragAll(EOnDemandInstallCasType CasType, const uint64* BytesToFree = nullptr) = 0;
	virtual FResult								EagerDefrag(EOnDemandInstallCasType CasType, TConstArrayView<FEagerDefragChunkList> ChunkHahses) = 0;
	virtual FResult								Verify() = 0;
	virtual FResult								Flush(EOnDemandInstallCasType CasType) = 0;
	virtual FResult								FlushLastAccess(const TStaticArray<bool, EOnDemandInstallCasType::Count>& bFlushCasLastAccess) = 0;
	virtual void								UpdateLastAccess(TConstArrayView<FCasAddr> CasAddrs, TStaticArray<bool, EOnDemandInstallCasType::Count>& bInOutLastAccessDirty) = 0;
	virtual FOnDemandInstallCacheUsage			GetCacheUsage() = 0;
};

struct FOnDemandInstallCasConfig
{
	EOnDemandInstallCasType Type = EOnDemandInstallCasType::None;
	FString CasSubdirectory;
	uint64	DiskQuota = 1ull << 30;
	uint64	MinBlockSize = 32 << 19;
	uint64	MaxBlockSize = 32 << 20;
	double	LastAccessGranularitySeconds = 60 * 60;
	uint32	EagerDefragBlockCount = 0;
};

struct FOnDemandInstallCacheConfig
{
	TArray<FOnDemandInstallCasConfig> CasConfig;

	FString RootDirectory;
	FString IndexedCacheStorageName;
	uint64	JournalMaxSize	= 2ull << 20;
	bool	bDropCache		= false;
};

TSharedPtr<IOnDemandInstallCache> MakeOnDemandInstallCache(
	FOnDemandIoStore& IoStore,
	const FOnDemandInstallCacheConfig& Config,
	class FDiskCacheGovernor& Governor);

} // namespace UE::IoStore
