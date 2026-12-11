// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialRenderProxyDependencies.h"

#include "Async/TransactionallySafeMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Materials/IMaterialHost.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialRenderProxyDeferredWork.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "UObject/WeakObjectPtrTemplates.h"

CSV_DECLARE_CATEGORY_MODULE_EXTERN(RENDERASSETS_API, MaterialInstance);

namespace UE::MaterialInstance
{

namespace
{

// Work that arrived where it could not run (off the game thread, or while marking render state dirty was illegal), drained at frame start.
struct FDeferredRenderProxyWork
{
	// Transactionally safe: the queues are filled on the game thread inside Verse transactions.
	UE::FTransactionallySafeMutex Mutex;
	TArray<TWeakObjectPtr<UMaterialInstance>> PendingInitResources;
	TArray<TWeakObjectPtr<UMaterialInstance>> PendingDependentFlushes;
	TArray<TWeakObjectPtr<UObject>> PendingDirtyDependents;
};
FDeferredRenderProxyWork GDeferredWork;

} // namespace

void QueueFallbackProxyDependentDirty(TConstArrayView<UObject*> Dependents)
{
	UE::TUniqueLock Lock(GDeferredWork.Mutex);
	for (UObject* Dependent : Dependents)
	{
		GDeferredWork.PendingDirtyDependents.Add(Dependent);
	}
}

void DrainDeferredRenderProxyWork()
{
	TArray<TWeakObjectPtr<UMaterialInstance>> PendingInitResources;
	TArray<TWeakObjectPtr<UMaterialInstance>> PendingDependentFlushes;
	TArray<TWeakObjectPtr<UObject>> PendingDirtyDependents;
	{
		UE::TUniqueLock Lock(GDeferredWork.Mutex);
		if (GDeferredWork.PendingInitResources.IsEmpty() && GDeferredWork.PendingDependentFlushes.IsEmpty() && GDeferredWork.PendingDirtyDependents.IsEmpty())
		{
			return;
		}
		PendingInitResources = MoveTemp(GDeferredWork.PendingInitResources);
		PendingDependentFlushes = MoveTemp(GDeferredWork.PendingDependentFlushes);
		PendingDirtyDependents = MoveTemp(GDeferredWork.PendingDirtyDependents);
	}

	for (const TWeakObjectPtr<UMaterialInstance>& WeakInstance : PendingInitResources)
	{
		if (UMaterialInstance* Instance = WeakInstance.Get())
		{
			Instance->FinishDeferredRenderProxyInitialization();
		}
	}

	for (const TWeakObjectPtr<UMaterialInstance>& WeakInstance : PendingDependentFlushes)
	{
		if (UMaterialInstance* Instance = WeakInstance.Get())
		{
			Instance->FlushFallbackProxyDependents();
		}
	}

	// Frame start: the world's end-of-frame updates are not running, so marking is always legal.
	for (const TWeakObjectPtr<UObject>& WeakDependent : PendingDirtyDependents)
	{
		if (UObject* Dependent = WeakDependent.Get())
		{
			CSV_CUSTOM_STAT(MaterialInstance, DependentsDirtied, 1, ECsvCustomStatOp::Accumulate);
			UE::Materials::GetMaterialHost().MarkFallbackProxyDependentDirty(*Dependent);
		}
	}
}

namespace Private
{

void QueueDeferredRenderProxyInitialization(UMaterialInstance& Instance)
{
	UE::TUniqueLock Lock(GDeferredWork.Mutex);
	GDeferredWork.PendingInitResources.Add(&Instance);
}

void QueueDeferredFallbackDependentFlush(UMaterialInstance& Instance)
{
	UE::TUniqueLock Lock(GDeferredWork.Mutex);
	GDeferredWork.PendingDependentFlushes.Add(&Instance);
}

} // namespace Private

} // namespace UE::MaterialInstance
