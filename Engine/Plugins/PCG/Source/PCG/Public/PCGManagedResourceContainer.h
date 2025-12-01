// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedResource.h"

#include "UObject/UObjectGlobals.h"
#include "UObject/WeakInterfacePtr.h"

#include "PCGManagedResourceContainer.generated.h"

class UPCGManagedResource;

USTRUCT()
struct FPCGManagedResourceContainer
{
	GENERATED_BODY()

public:
	PCG_API void SetOwner(IPCGGraphExecutionSource* InOwner);
	
	bool AreResourcesAccessible() const { return !bAreResourcesInaccessible; }
	bool IsEmpty() { return GeneratedResources.IsEmpty(); }
	
	PCG_API void AddManagedResource(UPCGManagedResource* InManagedResource);
	PCG_API void CleanupUnusedManagedResources();
	PCG_API void SetManagedResources(const TArray<TObjectPtr<UPCGManagedResource>>& InManagedResources);
	PCG_API TArray<TObjectPtr<UPCGManagedResource>> GetManagedResourcesCopy() const;
	
	const TArray<TObjectPtr<UPCGManagedResource>>& GetConstManagedResourcesNoLock() const { return GeneratedResources; }
	
	PCG_API void ForEachManagedResource(TFunctionRef<void(UPCGManagedResource*)> InFunction);
	PCG_API void ForEachConstManagedResource(TFunctionRef<void(const UPCGManagedResource*)> InFunction) const;
	PCG_API bool IsAnyObjectManagedByResource(const TArrayView<const UObject*> InObjects) const;

	void EndPlay();

	struct FCleanupTask : public FPCGManagedActorLoadingScope
	{
		TWeakInterfacePtr<IPCGGraphExecutionSource> WeakExecutionSource;
		bool bIsFirstIteration = true;
		int32 ResourceIndex = -1;
		TSet<TSoftObjectPtr<AActor>> ActorsToDelete;

		PCG_API void Abort();
		PCG_API bool Execute(bool bReleaseManagedResources);
	};
	
	PCG_API TSharedPtr<FCleanupTask> CreateCleanupTask();
	PCG_API void Cleanup(bool bReleaseManagedResources);

#if WITH_EDITOR
	void SetLoadedPreviewResourcesNoLock(const TArray<TObjectPtr<UPCGManagedResource>>& InManagedResources) { LoadedPreviewResources = InManagedResources; }
	const TArray<TObjectPtr<UPCGManagedResource>>& GetConstLoadedPreviewResourcesNoLock() const { return LoadedPreviewResources; }

	void MarkResourcesAsTransientOnLoad();
	bool ChangeTransientState(EPCGEditorDirtyMode NewEditingMode);
	bool DeletePreviewResources();

	void BeginPreviewSave(TArray<TObjectPtr<UPCGManagedResource>>& OutGeneratedCopy);
	void EndPreviewSave(const TArray<TObjectPtr<UPCGManagedResource>>& InGeneratedCopy);
#endif	

private:
	friend struct FPCGManagerResourceContainerHelper;

	void AddManagedResourceNoLock(UPCGManagedResource* InManagedResource);
	void RemoveManagedResourceNoLock(UPCGManagedResource* InManagedResource);
	void RemoveManagedResourceAtNoLock(int32 ResourceIndex);

	void AddManagedResourceInternal(UPCGManagedResource* InManagedResource, FTransactionallySafeCriticalSection* InLock);

	bool bAreResourcesInaccessible = false;

	UPROPERTY()
	TArray<TObjectPtr<UPCGManagedResource>> GeneratedResources;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TArray<TObjectPtr<UPCGManagedResource>> LoadedPreviewResources;
#endif

	IPCGGraphExecutionSource* Owner = nullptr;
};

// Gives access to NoLock methods for friend classes only
struct FPCGManagerResourceContainerHelper
{
	FPCGManagerResourceContainerHelper() = delete;
	explicit FPCGManagerResourceContainerHelper(FPCGManagedResourceContainer& InContainer)
		: Container(InContainer)
	{
	}

private:
	friend class UPCGComponent;

	void AddManagedResourceNoLock(UPCGManagedResource* InManagedResource)
	{
		Container.AddManagedResourceNoLock(InManagedResource);
	}

	void RemoveManagedResourceNoLock(UPCGManagedResource* InManagedResource)
	{
		Container.RemoveManagedResourceNoLock(InManagedResource);
	}

	void RemoveManagedResourceAtNoLock(int32 ResourceIndex)
	{
		Container.RemoveManagedResourceAtNoLock(ResourceIndex);
	}

	FPCGManagedResourceContainer& Container;
};