// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/ParameterCollectionBufferStore.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIUniformBufferLayoutInitializer.h"

// The store used when rendering a collection with no FScene (holds each collection's default resource buffer).
FMaterialParameterCollectionBufferStore GDefaultParameterCollectionBufferStore;

void FMaterialParameterCollectionBufferStore::FreeEntry(FEntry&& Entry)
{
	check(IsInRenderingThread());

	FRHICommandListImmediate::Get().EnqueueLambda(
		[UniformBuffer = MoveTemp(Entry.UniformBuffer), Layout = MoveTemp(Entry.Layout)](FRHICommandListImmediate&) mutable
		{
			UniformBuffer.SafeRelease();
			Layout.SafeRelease();
		});
}

FRHIUniformBuffer* FMaterialParameterCollectionBufferStore::UpdateBuffer(const FGuid& Id, const TArray<FVector4f>& Data, bool bCreating, const FName& CollectionName)
{
	check(IsInRenderingThread());

	if (Id == FGuid() || Data.Num() == 0)
	{
		return nullptr;
	}

	FWriteScopeLock Lock(EntriesLock);

	const uint32 NewSize = Data.GetTypeSize() * Data.Num();
	FEntry& Entry = Entries.FindOrAdd(Id);
	Entry.CollectionName = CollectionName;

	const bool bValid = IsValidRef(Entry.UniformBuffer) && Entry.Layout.IsValid() && Entry.Layout->ConstantBufferSize == NewSize;

	if (!bValid)
	{
		// First resource for this StateId, or a layout change.  Create the shared uniform buffer.
		FRHIUniformBufferLayoutInitializer UniformBufferLayoutInitializer(TEXT("MaterialParameterCollection"));
		UniformBufferLayoutInitializer.ConstantBufferSize = NewSize;
		UniformBufferLayoutInitializer.ComputeHash();

		Entry.Layout = RHICreateUniformBufferLayout(UniformBufferLayoutInitializer);
		Entry.UniformBuffer = RHICreateUniformBuffer(Data.GetData(), Entry.Layout, UniformBuffer_MultiFrame);
	}
	else if (!bCreating)
	{
		// Value change update in place so the buffer identity is preserved and cached raw bindings stay valid.
		FRHICommandListImmediate::Get().UpdateUniformBuffer(Entry.UniformBuffer, Data.GetData());
	}
	// else: a second collection with the same StateId has been created, and the uniform buffer already exists.
	// This "do nothing" case only occurs for redundant loads of the collection from additional packages that
	// reference it, and are assumed to be invariant.  Editor changes that affect the layout recreate the render
	// resource with a new Guid, and so don't reach this code path.

	return Entry.UniformBuffer;
}

FRHIUniformBuffer* FMaterialParameterCollectionBufferStore::FindBuffer(const FGuid& Id) const
{
	check(IsInParallelRenderingThread());
	FReadScopeLock Lock(EntriesLock);
	const FEntry* Entry = Entries.Find(Id);
	return Entry ? Entry->UniformBuffer.GetReference() : nullptr;
}

void FMaterialParameterCollectionBufferStore::AddRef(const FGuid& Id)
{
	check(IsInRenderingThread());
	FWriteScopeLock Lock(EntriesLock);
	Entries.FindOrAdd(Id).RefCount++;
}

void FMaterialParameterCollectionBufferStore::Release(const FGuid& Id)
{
	check(IsInRenderingThread());
	FWriteScopeLock Lock(EntriesLock);

	FEntry* Entry = Entries.Find(Id);
	if (!Entry)
	{
		return;
	}

	if (--Entry->RefCount <= 0)
	{
		FreeEntry(MoveTemp(*Entry));
		Entries.Remove(Id);
	}
}

void FMaterialParameterCollectionBufferStore::RetainOnly(const TSet<FGuid>& KeepIds)
{
	check(IsInRenderingThread());
	FWriteScopeLock Lock(EntriesLock);

	for (auto It = Entries.CreateIterator(); It; ++It)
	{
		if (!KeepIds.Contains(It.Key()))
		{
			FreeEntry(MoveTemp(It.Value()));
			It.RemoveCurrent();
		}
	}
}

int32 FMaterialParameterCollectionBufferStore::Num() const
{
	FReadScopeLock Lock(EntriesLock);
	return Entries.Num();
}

FString FMaterialParameterCollectionBufferStore::GetRegisteredCollectionsDebugString() const
{
	FReadScopeLock Lock(EntriesLock);
	FString Result;
	for (const TPair<FGuid, FEntry>& Pair : Entries)
	{
		Result += FString::Printf(TEXT("\n  %s: %s (UB=0x%p, Refs=%d)"),
			*Pair.Key.ToString(),
			*Pair.Value.CollectionName.ToString(),
			Pair.Value.UniformBuffer.GetReference(),
			Pair.Value.RefCount);
	}
	return Result;
}

#if WITH_EDITOR
FRHIUniformBuffer* GetFallbackParameterCollectionBuffer()
{
	check(IsInParallelRenderingThread());

	// One shared, persistent, zero-filled buffer sized to the maximum allowed collection storage, so that binding it
	// in place of a missing collection buffer keeps any shader's indexed reads in bounds (see header). Both the buffer
	// and its layout are kept alive for the process (the buffer holds a raw pointer to the layout).
	static FCriticalSection FallbackLock;
	static FUniformBufferRHIRef FallbackBuffer;
	static FUniformBufferLayoutRHIRef FallbackLayout;

	FScopeLock Lock(&FallbackLock);
	if (!IsValidRef(FallbackBuffer))
	{
		const uint32 Size = (uint32)UMaterialParameterCollection::GetMaxVectorStorage() * sizeof(FVector4f);

		FRHIUniformBufferLayoutInitializer LayoutInitializer(TEXT("MaterialParameterCollectionFallback"));
		LayoutInitializer.ConstantBufferSize = Size;
		LayoutInitializer.ComputeHash();
		FallbackLayout = RHICreateUniformBufferLayout(LayoutInitializer);

		TArray<uint8> ZeroData;
		ZeroData.SetNumZeroed(Size);
		FallbackBuffer = RHICreateUniformBuffer(ZeroData.GetData(), FallbackLayout, UniformBuffer_MultiFrame);
	}

	return FallbackBuffer;
}
#endif
