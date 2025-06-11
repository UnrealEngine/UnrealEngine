// Copyright Epic Games, Inc. All Rights Reserved.

#include "IndexedCacheStorageManager.h"
#include "IndexedCacheStorage.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Experimental/Async/ConditionVariable.h"
#include "HAL/PlatformMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "HAL/PlatformStackWalk.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeRWLock.h"

DECLARE_LOG_CATEGORY_EXTERN(LogIndexedCacheStorageManager, Display, All);
DEFINE_LOG_CATEGORY(LogIndexedCacheStorageManager);

namespace Experimental
{

class FCacheStorageMetaData
{
public:
	enum class ECacheStorageState : uint8
	{
		Deleted,
		Created,
		Mounted,
		Count
	};

	const TCHAR* LexToString(ECacheStorageState Val)
	{
		static const TCHAR* Strings[] =
		{
			TEXT("ECacheStorageState::Deleted"),
			TEXT("ECacheStorageState::Created"),
			TEXT("ECacheStorageState::Mounted"),
		};
		static_assert(int32(ECacheStorageState::Count) == UE_ARRAY_COUNT(Strings), "");

		return Strings[int32(Val)];
	}
	
	FCacheStorageMetaData(int32 InCacheIndex, const FString& InMountName, bool bCacheExists)
	: MountName(InMountName)
	, CacheIndex(InCacheIndex)
	{
		CacheStorageState = bCacheExists ? ECacheStorageState::Created : ECacheStorageState::Deleted;
	}

	bool IsValid() const
	{
		return !MountName.IsEmpty();
	}

	const FString& GetMountName() const
	{
		return MountName;
	}

	FString GetMountPath() const
	{
		FString MountedPath;
		IIndexedCacheStorage::Get().GetCacheStorageMountPath(MountedPath, MountName);
		return MountedPath;
	}

	void WaitForPredicateWhileLocked(const TFunction<bool()>& Predicate)
	{
		while (!Predicate())
		{
			ConditionVariable.Wait(Mutex);
		}
	}

	void NotifyWaitersWhileLocked()
	{
		ConditionVariable.NotifyAll();
	}

	bool CreateCacheStorage(uint64 RequestNumberOfBytes)
	{
		UE::TUniqueLock Lock(Mutex);
		 
		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("CreateCacheStorage request for %ull bytes at cache %d. Current state %s"), RequestNumberOfBytes, CacheIndex, LexToString(CacheStorageState));

		WaitForPredicateWhileLocked([this]()->bool 
		{ 
			return CacheStorageState != ECacheStorageState::Mounted;
		});;

		check(MountRefCount == 0);

		// Do not uncomment the code below: even if the cache is in 'Created' state, we might want to handle the case of a reallocation and 
		// the lower level takes care of either reuse the one we asked for (same size), or destroy and create a new one
		//if (CacheStorageState == ECacheStorageState::Created)
		//{
		//	return true;
		//}

		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("CreateCacheStorage creating cache %d with %ull bytes"), CacheIndex, RequestNumberOfBytes);
		bool bCacheExists = IIndexedCacheStorage::Get().CreateCacheStorage(RequestNumberOfBytes, CacheIndex);
		
		if (bCacheExists)
		{
			CacheStorageState = ECacheStorageState::Created;
			UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("CreateCacheStorage created cache %d at %s. Current state %s"), CacheIndex, *MountName, LexToString(CacheStorageState));
		}
		else
		{
			CacheStorageState = ECacheStorageState::Deleted;
			UE_LOG(LogIndexedCacheStorageManager, Error, TEXT("CreateCacheStorage failed to create cache %d at %s. Current state %s"), CacheIndex, *MountName, LexToString(CacheStorageState));
		}

		NotifyWaitersWhileLocked();

		return bCacheExists;
	}

	void DestroyCacheStorage()
	{
		UE::TUniqueLock Lock(Mutex);
		 
		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("DestroyCacheStorage request at cache %d. Current state %s"), CacheIndex, LexToString(CacheStorageState));

		WaitForPredicateWhileLocked([this]()->bool 
		{ 
			return CacheStorageState != ECacheStorageState::Mounted;
		});;

		check(MountRefCount == 0);

		if (CacheStorageState == ECacheStorageState::Deleted)
		{
			UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("DestroyCacheStorage skipped deletion of cache %d at %s"), CacheIndex, *MountName);
			return;
		}

		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("DestroyCacheStorage deleting cache %d"), CacheIndex);
		bool bCachedDestroyed = IIndexedCacheStorage::Get().DestroyCacheStorage(CacheIndex);
		
		if (bCachedDestroyed)
		{
			CacheStorageState = ECacheStorageState::Deleted;
			UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("DestroyCacheStorage deleted cache %d at %s. Current state %s"), CacheIndex, *MountName, LexToString(CacheStorageState));
		}
		else
		{
			CacheStorageState = ECacheStorageState::Created;
			UE_LOG(LogIndexedCacheStorageManager, Error, TEXT("DestroyCacheStorage failed to delete cache %d at %s. Current state %s"), CacheIndex, *MountName, LexToString(CacheStorageState));
		}

		NotifyWaitersWhileLocked();
	}

	uint64 GetCacheStorageInfo()
	{
		UE::TUniqueLock Lock(Mutex);

		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("GetCacheStorageInfo request at cache %d. Current state %s"), CacheIndex, LexToString(CacheStorageState));

		uint64 ExistingSpace = 0;

		if (CacheStorageState == ECacheStorageState::Deleted)
		{
			UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("GetCacheStorageInfo cache %d is empty"), CacheIndex, ExistingSpace);
			return ExistingSpace;
		}
		
		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("GetCacheStorageInfo cache %d"), CacheIndex);
		IIndexedCacheStorage::Get().GetCacheStorageInfo(CacheIndex, ExistingSpace);
		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("GetCacheStorageInfo cache %d is %llu bytes"), CacheIndex, ExistingSpace);
		
		NotifyWaitersWhileLocked();

		return ExistingSpace;
	}

	FString MountCacheStorage()
	{
		UE::TUniqueLock Lock(Mutex);

		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("MountCacheStorage request at cache %d. Current state %s"), CacheIndex, LexToString(CacheStorageState));

		if (CacheStorageState == ECacheStorageState::Deleted)
		{
			check(MountRefCount == 0);
			UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("MountCacheStorage skip mount for cache %d deleted"), CacheIndex);
			return FString();
		}

		FString MountedPath = GetMountPath();
		if (CacheStorageState == ECacheStorageState::Mounted)
		{
			check(MountRefCount > 0);
			UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("MountCacheStorage skip mount for cache %d already mounted (%d)"), CacheIndex, MountRefCount);
			++MountRefCount;
			return MountedPath;
		}

		check(MountRefCount == 0);
		check(CacheStorageState == ECacheStorageState::Created);

		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("MountCacheStorage mounting cache %d at %s"), CacheIndex, *MountedPath);
		bool bMounted = IIndexedCacheStorage::Get().MountCacheStorage(MountedPath, CacheIndex, MountName);
		
		check(MountRefCount == 0);

		if (bMounted)
		{
			CacheStorageState = ECacheStorageState::Mounted;
			MountRefCount = 1;
			UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("MountCacheStorage mounted cache %d at %s. Current state %s"), CacheIndex, *MountedPath, LexToString(CacheStorageState));
		}
		else
		{
			CacheStorageState = ECacheStorageState::Created;
			UE_LOG(LogIndexedCacheStorageManager, Error, TEXT("MountCacheStorage failed to mount cache %d at %s. Current state %s"), CacheIndex, *MountedPath, LexToString(CacheStorageState));
		}

		NotifyWaitersWhileLocked();
		return (bMounted) ? MountedPath : FString();
	}


	void UnmountCacheStorage()
	{
		UE::TUniqueLock Lock(Mutex);

		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("UnmountCacheStorage request at cache %d. Current state %s"), CacheIndex, LexToString(CacheStorageState));

		if (CacheStorageState == ECacheStorageState::Deleted || CacheStorageState == ECacheStorageState::Created)
		{
			check(MountRefCount == 0);
			UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("UnmountCacheStorage skip unmount for cache %d already unmounted"), CacheIndex);
			return;
		}

		check(CacheStorageState == ECacheStorageState::Mounted);
		check(MountRefCount > 0);

		if (MountRefCount > 1)
		{
			--MountRefCount;
			UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("UnmountCacheStorage cache %d still mounted (%d)"), CacheIndex, MountRefCount);
			return;
		}

		FString MountedPath = GetMountPath();
		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("UnmountCacheStorage unmounting cache %d at %s"), CacheIndex, *MountedPath);
		IIndexedCacheStorage::Get().UnmountCacheStorage(*MountName);
		CacheStorageState = ECacheStorageState::Created;
		UE_LOG(LogIndexedCacheStorageManager, Display, TEXT("UnmountCacheStorage unmounted cache %d at %s. Current state %s"), CacheIndex, *MountedPath, LexToString(CacheStorageState));

		check(MountRefCount == 1);
		MountRefCount = 0;
		NotifyWaitersWhileLocked();
	}

private:
	const FString MountName;
	const int32 CacheIndex;
	int32 MountRefCount = 0;
	ECacheStorageState CacheStorageState = ECacheStorageState::Deleted;
	UE::FMutex Mutex;
	UE::FConditionVariable ConditionVariable;

};

using FCacheStorageMetaDataArray = TArray<TUniquePtr<FCacheStorageMetaData> >;

struct FIndexedCacheStorageMetaData
{
	FIndexedCacheStorageMetaData(FCacheStorageMetaDataArray&& InCacheStorageMetaDataArray)
	: IndexedCacheEntriesMetaData(MoveTemp(InCacheStorageMetaDataArray))
	{
	}

	const FCacheStorageMetaDataArray IndexedCacheEntriesMetaData;

};

static FIndexedCacheStorageManager* GIndexedCacheStorageManager = nullptr;

FIndexedCacheStorageManager& FIndexedCacheStorageManager::Get()
{
	static FIndexedCacheStorageManager Instance;
	UE_CALL_ONCE([&]
	{
		GIndexedCacheStorageManager = &Instance;
	}
	);
	
	return Instance;
}

void FIndexedCacheStorageManager::Initialize()
{
	uint32 NumIndexedCacheEntries = IIndexedCacheStorage::Get().GetNumIndexedCacheStorages();
	FCacheStorageMetaDataArray IndexedCacheEntriesMetaData;
	IndexedCacheEntriesMetaData.SetNum(NumIndexedCacheEntries);

	TArray<int32> CacheStorageIndices;
	IIndexedCacheStorage::Get().EnumerateCacheStorages(CacheStorageIndices);

	TArray<bool> CacheStorageAlreadyExists;
	CacheStorageAlreadyExists.SetNumZeroed(NumIndexedCacheEntries);

	for (int32 CacheStorageIndex : CacheStorageIndices)
	{
		CacheStorageAlreadyExists[CacheStorageIndex] = true;
	}


	// Takes on the pattern
	// (Name="CacheStorageName",Index=CacheStorageIndex,Mount="CacheStorageMount")
	TArray<FString> StorageConfigs;
	GConfig->GetArray(TEXT("IndexedCacheStorage"), TEXT("Storage"), StorageConfigs, GEngineIni);

	uint32 RegisteredStorages = 0;
	for (const FString& Category : StorageConfigs)
	{
		FString TrimmedCategory = Category;
		TrimmedCategory.TrimStartAndEndInline();
		if (TrimmedCategory.Left(1) == TEXT("("))
		{
			TrimmedCategory.RightChopInline(1, EAllowShrinking::No);
		}
		if (TrimmedCategory.Right(1) == TEXT(")"))
		{
			TrimmedCategory.LeftChopInline(1, EAllowShrinking::No);
		}

		// Find all custom chunks and parse
		const TCHAR* PropertyName = TEXT("Name=");
		const TCHAR* PropertyIndex = TEXT("Index=");
		const TCHAR* PropertyMount = TEXT("Mount=");
		FString StorageName;
		int32 StorageIndex;
		FString StorageMount;

		if (FParse::Value(*TrimmedCategory, PropertyName, StorageName) &&
			FParse::Value(*TrimmedCategory, PropertyIndex, StorageIndex) &&
			FParse::Value(*TrimmedCategory, PropertyMount, StorageMount))
		{
			if (StorageName.Len() == 0)
			{
				UE_LOG(LogIndexedCacheStorageManager, Error, TEXT("Found empty Name in [IndexedCacheStorage]:Storage"));
				continue;
			}

			if (StorageIndex <= 0 || StorageIndex >= (int32)NumIndexedCacheEntries)
			{
				UE_LOG(LogIndexedCacheStorageManager, Error, TEXT("Found invalid Index in [IndexedCacheStorage]:Storage: %d, max allowed = %d"), StorageIndex, NumIndexedCacheEntries-1);
				continue;
			}

			if (StorageMount.Len() == 0)
			{
				UE_LOG(LogIndexedCacheStorageManager, Error, TEXT("Found empty Mount in [IndexedCacheStorage]:Storage"));
				continue;
			}

			StorageName.ReplaceInline(TEXT("\""), TEXT(""));
			StorageMount.ReplaceInline(TEXT("\""), TEXT(""));

			int32& ExistingStorageIndex = StorageNameToStorageIndex.FindOrAdd(StorageName, 0);
			if (ExistingStorageIndex > 0)
			{
				UE_LOG(LogIndexedCacheStorageManager, Error, TEXT("Found an existing entry with name %s in [IndexedCacheStorage]:Storage"), *StorageName);
				continue;
			}
			ExistingStorageIndex = StorageIndex;

			if (IndexedCacheEntriesMetaData[StorageIndex] == nullptr)
			{
				IndexedCacheEntriesMetaData[StorageIndex] = MakeUnique<FCacheStorageMetaData>(StorageIndex, StorageMount, CacheStorageAlreadyExists[StorageIndex]);
				++RegisteredStorages;
			}
			else
			{
				const FString& ExistingName = IndexedCacheEntriesMetaData[StorageIndex]->GetMountName();
				UE_LOG(LogIndexedCacheStorageManager, Error, TEXT("Found an existing entry named %s with at cache %d for name %s in [IndexedCacheStorage]:Storage"), *ExistingName, StorageIndex, *StorageName);
			}
		}
	}
	
	bHasRegisteredEntries = (RegisteredStorages > 0);
	if (bHasRegisteredEntries)
	{
		IndexedCacheStorageMetaData = MakeUnique<FIndexedCacheStorageMetaData>(MoveTemp(IndexedCacheEntriesMetaData));
	}
}

bool FIndexedCacheStorageManager::SupportsIndexedCacheStorage()
{
	return bHasRegisteredEntries && IIndexedCacheStorage::Get().SupportsIndexedCacheStorage();
}

int32 FIndexedCacheStorageManager::GetStorageIndex(const FString& StorageName)
{
	int32* StorageIndex = StorageNameToStorageIndex.Find(StorageName);
	return StorageIndex ? *StorageIndex : 0;
}

void FIndexedCacheStorageManager::EnumerateCacheStorages(TArray<FString>& OutCacheStorageNames)
{
	OutCacheStorageNames.Reserve(StorageNameToStorageIndex.Num());
	for (const TPair<FString, int32>& StorageNameToStorageIndexIter : StorageNameToStorageIndex)
	{
		OutCacheStorageNames.Add(StorageNameToStorageIndexIter.Key);
	}
}

bool FIndexedCacheStorageManager::CreateCacheStorage(uint64 RequestNumberOfBytes, int32 CacheIndex)
{
	FCacheStorageMetaData* CacheStorageMetaData = GetCacheStorageMetaData(CacheIndex);
	if (CacheStorageMetaData == nullptr)
	{
		UE_LOG(LogIndexedCacheStorageManager, Error, TEXT("CreateCacheStorage skip invalid cache %d"), CacheIndex);
		return false;
	}

	return CacheStorageMetaData->CreateCacheStorage(RequestNumberOfBytes);
}

void FIndexedCacheStorageManager::DestroyCacheStorage(int32 CacheIndex)
{
	FCacheStorageMetaData* CacheStorageMetaData = GetCacheStorageMetaData(CacheIndex);
	if (CacheStorageMetaData == nullptr)
	{
		UE_LOG(LogIndexedCacheStorageManager, Error, TEXT("DestroyCacheStorage skip invalid cache %d"), CacheIndex);
		return;
	}

	CacheStorageMetaData->DestroyCacheStorage();
}

uint64 FIndexedCacheStorageManager::GetCacheStorageCapacity(int32 CacheIndex)
{
	FCacheStorageMetaData* CacheStorageMetaData = GetCacheStorageMetaData(CacheIndex);
	if (CacheStorageMetaData == nullptr)
	{
		UE_LOG(LogIndexedCacheStorageManager, Warning, TEXT("GetCacheStorageCapacity skip invalid cache %d"), CacheIndex);
		return 0;
	}

	return CacheStorageMetaData->GetCacheStorageInfo();
}

FString FIndexedCacheStorageManager::MountCacheStorage(int32 CacheIndex)
{
	FCacheStorageMetaData* CacheStorageMetaData = GetCacheStorageMetaData(CacheIndex);
	if (CacheStorageMetaData == nullptr)
	{
		UE_LOG(LogIndexedCacheStorageManager, Warning, TEXT("MountCacheStorage skip invalid cache %d"), CacheIndex);
		return FString();
	}

	return CacheStorageMetaData->MountCacheStorage();
}

void FIndexedCacheStorageManager::UnmountCacheStorage(int32 CacheIndex)
{
	FCacheStorageMetaData* CacheStorageMetaData = GetCacheStorageMetaData(CacheIndex);
	if (CacheStorageMetaData == nullptr)
	{
		UE_LOG(LogIndexedCacheStorageManager, Warning, TEXT("UnmountCacheStorage skip invalid cache %d"), CacheIndex);
		return;
	}

	return CacheStorageMetaData->UnmountCacheStorage();
}

FString FIndexedCacheStorageManager::GetMountName(int32 CacheIndex)
{
	const FCacheStorageMetaData* CacheStorageMetaData = GetCacheStorageMetaData(CacheIndex);
	if (CacheStorageMetaData == nullptr)
	{
		UE_LOG(LogIndexedCacheStorageManager, Warning, TEXT("GetMountName skip invalid cache %d"), CacheIndex);
		return FString();
	}

	return CacheStorageMetaData->GetMountName();
}

FString FIndexedCacheStorageManager::GetMountPath(int32 CacheIndex)
{
	const FCacheStorageMetaData* CacheStorageMetaData = GetCacheStorageMetaData(CacheIndex);
	if (CacheStorageMetaData == nullptr)
	{
		UE_LOG(LogIndexedCacheStorageManager, Warning, TEXT("GetMountPath skip invalid cache %d"), CacheIndex);
		return FString();
	}

	return CacheStorageMetaData->GetMountPath();
}

FCacheStorageMetaData* FIndexedCacheStorageManager::GetCacheStorageMetaData(int32 CacheIndex)
{
	// We must skip index 0 since it's mapped to GamePersistentDownloadDir()
	bool bValid = CacheIndex > 0 && IndexedCacheStorageMetaData && CacheIndex < IndexedCacheStorageMetaData->IndexedCacheEntriesMetaData.Num();
	if (!bValid)
	{
		return nullptr;
	}

	FCacheStorageMetaData* OutCacheStorageMetaData = IndexedCacheStorageMetaData->IndexedCacheEntriesMetaData[CacheIndex].Get();
	if (OutCacheStorageMetaData && OutCacheStorageMetaData->IsValid())
	{
		return OutCacheStorageMetaData;
	}

	return nullptr;
}

}
