// Copyright Epic Games, Inc. All Rights Reserved.

#include "StorageServerPackageStore.h"
#include "IO/IoDispatcher.h"
#include "StorageServerConnection.h"
#include "Serialization/MemoryReader.h"
#include "HAL/RunnableThread.h"
#include "HAL/Event.h"

#if !UE_BUILD_SHIPPING

FStorageServerPackageStoreBackend::FStorageServerPackageStoreBackend(FStorageServerConnection& Connection)
{
	AsyncInit = MakeShared<FAsyncInitRunnable>(*this, Connection);
}

EPackageStoreEntryStatus FStorageServerPackageStoreBackend::GetPackageStoreEntry(FPackageId PackageId, FName PackageName,
	FPackageStoreEntry& OutPackageStoreEntry)
{
	// nb. the async init is highly likely to have finished by the time the first entry is requested
	if (AsyncInit.IsValid())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StorageServerPackageStoreWaitForInit);
		AsyncInit->WaitForCompletion();
		AsyncInit.Reset();
	}

	const FStoreEntry* FindEntry = StoreEntriesMap.Find(PackageId);
	if (FindEntry)
	{
		OutPackageStoreEntry.ImportedPackageIds = FindEntry->ImportedPackages;
		OutPackageStoreEntry.ShaderMapHashes = FindEntry->ShaderMapHashes;
		return EPackageStoreEntryStatus::Ok;
	}
	else
	{
		return EPackageStoreEntryStatus::Missing;
	}
}




FStorageServerPackageStoreBackend::FAsyncInitRunnable::FAsyncInitRunnable(FStorageServerPackageStoreBackend& InOwner, FStorageServerConnection& InConnection)
	: Owner(InOwner)
	, Connection(InConnection)
	, IsCompleted(FPlatformProcess::GetSynchEventFromPool(true))
{
	if (FRunnableThread::Create( this, TEXT("StorageServerPackageStoreInit"), 0, EThreadPriority::TPri_Normal) == nullptr)
	{
		IsCompleted->Trigger();
	}
}
	
FStorageServerPackageStoreBackend::FAsyncInitRunnable::~FAsyncInitRunnable()
{
	IsCompleted->Wait();
	FPlatformProcess::ReturnSynchEventToPool(IsCompleted);
}

void FStorageServerPackageStoreBackend::FAsyncInitRunnable::WaitForCompletion() const
{
	IsCompleted->Wait();
}

uint32 FStorageServerPackageStoreBackend::FAsyncInitRunnable::Run()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StorageServerPackageStoreRequest);
	Connection.PackageStoreRequest([this](FPackageStoreEntryResource&& PackageStoreEntryResource)
		{
			FStoreEntry& LocalEntry = Owner.StoreEntriesMap.FindOrAdd(PackageStoreEntryResource.GetPackageId());
			LocalEntry.ImportedPackages = MoveTemp(PackageStoreEntryResource.ImportedPackageIds);
			LocalEntry.ShaderMapHashes = MoveTemp(PackageStoreEntryResource.ShaderMapHashes);
		});

	IsCompleted->Trigger();
	return 0;
}

#endif
