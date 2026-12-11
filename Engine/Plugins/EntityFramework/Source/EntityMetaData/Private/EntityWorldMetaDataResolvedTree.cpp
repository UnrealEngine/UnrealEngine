// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityWorldMetaData.h"

#include "Engine/World.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataLog.h"
#include "EntityMetaDataDump.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityMetaDataCommandUtils.h"
#include "HAL/IConsoleManager.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/Read/EntityMetaDataComponentReaders.h"
#include "Misc/StringBuilder.h"
#include "Read/EntityMetaDataNodeReaders.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "Read/EntityMetaDataResolvedEntityTreePrivate.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "StructUtils/InstancedStruct.h"

namespace UE::EntityMetaData::Private
{
	/**
	 * Writes the world's entity metadata to a dump file: the resolved entity tree, then the store.
	 *
	 * Results:
	 *   - the resolved entity tree, one block per node, parents first;
	 *   - each block: the node's resolved path, whether it has a record or is template-only, and its issues;
	 *   - then the values of every registered component reader that reads one of the node's components (Read::ForEachComponentReader);
	 *   - then the values of every registered provider (FResolvedEntityTree::ForEachRegisteredProvider);
	 *   - after the tree: the store as its packages saved it (DumpStore: every record sorted by path, with its parent, package, class, flags
	 *     and metadata, and the source of each package);
	 *   - -log also logs the store (LogStore).
	 *
	 * Example: Truck_1, an instance of a prefab P_Truck placed in a map M, and Trailer, a child entity P_Truck's template gained after map M
	 * was saved:
	 *   - Truck_1's block says "record", Trailer's says "template-only";
	 *   - each block lists the values read from its mesh component (Trailer's from P_Truck's template).
	 */
	static void DumpWorldMetaData(const TArray<FString>& InArgs, UWorld* InWorld)
	{
		UEntityWorldMetaData* MetaData = UEntityWorldMetaData::Get(InWorld);
		// A world metadata whose tree has not started (turned on at run time, still reading its world) is reported as no world metadata
		Read::FResolvedEntityTree* TreePtr = MetaData != nullptr && MetaData->HasResolvedTree() ? MetaData->GetResolvedTree() : nullptr;
		if (TreePtr == nullptr || MetaData == nullptr)
		{
			LogNoWorldMetaData(InWorld);
			return;
		}
		Read::FResolvedEntityTree& Tree = *TreePtr;
		// Held for the whole dump: a change that would reset or free what the dump reads (the metadata turned off by a tree listener during
		// the flush) waits until the dump is written
		const FMetaDataUseScope UseScope;
		// The store's changes since the last frame first, so that the dump shows the store as it is
		Tree.FlushPendingChanges();
		const FEntityMetaDataStore& Store = MetaData->GetStore();
		TStringBuilder<4096> Text;
		Text << TEXT("Resolved entity tree of ") << GetPathNameSafe(InWorld) << TEXT(": ") << Tree.Num() << TEXT(" entities, ") << Tree.NumTemplateOnly() << TEXT(" template-only\n");
		Tree.ForEachDepthFirst([&Tree, &Text](Read::FResolvedEntityId Node, int32 Depth)
		{
			const FString Indent = FString::ChrN(Depth * 2, TEXT(' '));
			Text << Indent << Tree.GetPath(Node).ToString() << (Tree.HasStoreEntity(Node) ? TEXT(" record") : TEXT(" template-only")) << TEXT(" issues=") << LexToString(Read::GetResolvedEntityIssues(Tree, Node)) << TEXT("\n");
			const FEntityMetaDataComposedRecord* Composed = Read::FindComposedRecord(Tree, Node);
			Read::ForEachComponentReader([&Text, &Indent, Composed](const Read::FComponentReader& Reader)
			{
				const UScriptStruct* Struct = Reader.GetValuesStruct ? Reader.GetValuesStruct() : nullptr;
				if (Composed == nullptr || Struct == nullptr || !Reader.FindComponent || Reader.FindComponent(*Composed) == nullptr)
				{
					return;
				}
				FInstancedStruct Values;
				Values.InitializeAs(Struct);
				FString ValuesText(TEXT("<cannot be read>"));
				if (Reader.Read(*Composed, Values.GetMutableMemory(), nullptr))
				{
					ValuesText.Reset();
					Struct->ExportText(ValuesText, Values.GetMemory(), nullptr, nullptr, PPF_None, nullptr);
				}
				Text << Indent << TEXT("  ") << Reader.Name << TEXT(" ") << ValuesText << TEXT("\n");
			});
			UE::EntityMetaData::Read::FResolvedEntityTree::ForEachRegisteredProvider([&Tree, &Text, &Indent, Node](const Read::FResolvedEntityProviderInfo& Info)
			{
				Text << Indent << TEXT("  ") << Info.Name << TEXT(" ") << Info.Describe(Tree, Node) << TEXT("\n");
			});
		});
		Text << TEXT("\n");
		DumpStore(Store, GetPathNameSafe(InWorld), Text);
		const FString Filename = WriteDumpFile(GetNameSafe(InWorld), Text);
		UE_LOGF(LogEntityMetaData, Display, "Entity metadata of '%ls': %d entities (%d template-only), %d records, dumped to '%ls'", *GetNameSafe(InWorld), Tree.Num(), Tree.NumTemplateOnly(), Store.Num(), Filename.IsEmpty() ? TEXT("<failed to write>") : *MakePlatformFullPath(Filename));

		if (InArgs.Contains(TEXT("-log")))
		{
			LogStore(Store, FString::Printf(TEXT("Entity metadata of %s"), *GetNameSafe(InWorld)));
		}
	}

	static FAutoConsoleCommandWithWorldAndArgs CmdDumpWorldMetaData(
		TEXT("SceneGraph.EntityMetaData.Dump"),
		TEXT("Writes the world's entity metadata to Saved/EntityMetaData: the resolved entity tree (every entity loading would create, with or without a record, its issues, the values of every registered component reader and provider), then the store as the packages saved it (every record sorted by path with its parent, package, class, flags and metadata, and the source of each package). -log also logs the store's entity tree."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&DumpWorldMetaData)
	);
}

UEntityWorldMetaData::FOnResolvedTreeCreated& UEntityWorldMetaData::OnResolvedTreeCreated()
{
	static FOnResolvedTreeCreated Event;
	return Event;
}

UEntityWorldMetaData::FOnResolvedTreeRemoving& UEntityWorldMetaData::OnResolvedTreeRemoving()
{
	static FOnResolvedTreeRemoving Event;
	return Event;
}

void UEntityWorldMetaData::StartResolvedTree()
{
	check(!ResolvedTree.IsValid());

	// Bound now, before the world metadata's first Refresh (PostInitialize) for a world being loaded: that Refresh's OnStoreRebuilt reaches
	// the tree. The tree builds lazily
	ResolvedTree = MakeUnique<UE::EntityMetaData::Read::FResolvedEntityTree>(Store, UEntityClassMetaData::Get());
	ResolvedTreeStoreChangingHandle = OnStoreChanging().AddUObject(this, &UEntityWorldMetaData::OnStoreChangingForResolvedTree);
	ResolvedTreeStoreChangedHandle = OnStoreChanged().AddUObject(this, &UEntityWorldMetaData::OnStoreChangedForResolvedTree);
	ResolvedTreeStoreRebuiltHandle = OnStoreRebuilt().AddUObject(this, &UEntityWorldMetaData::OnStoreRebuiltForResolvedTree);

	// Checking the tree after every flush needs the tree. It is built at the store's first event (BuildResolvedTreeIfVerifyAfterFlushEnabled):
	//   - the world metadata's first Refresh, for a world being loaded;
	//   - the next store change, for world metadata created when the metadata is turned on at run time (that world metadata read its world
	//     before this start).
	// Not built here: for a world being loaded the store is not read yet. A handler of OnResolvedTreeCreated may build it at once all the same (the
	// outliner of the editor does, and listens to it): that tree lists nothing until the flush that follows the store's first Refresh, so a
	// consumer reading the tree right after the load flushes it first

	if (UWorld* World = GetWorld())
	{
		OnResolvedTreeCreated().Broadcast(World, *ResolvedTree);
	}
}

void UEntityWorldMetaData::FlushResolvedTreeBeforeStop()
{
	// Removed from a live world (the metadata turned off at run time, OnEnabledChanged: the world's collection runs PreDeinitialize for a world
	// not being cleaned up), the store is still there: the changes received since the last flush are applied, and checked, before the tree
	// goes. Not in a world's cleanup: nothing here reads the store then, and the tree's own events are not broadcast (OnResolvedTreeRemoving
	// still is, by StopResolvedTree). Not while the tree is updating, when a flush is refused (StopResolvedTree reports that case)
	const UWorld* World = GetWorld();
	if (World != nullptr && !World->IsBeingCleanedUp() && ResolvedTree.IsValid() && !ResolvedTree->IsUpdating())
	{
		ResolvedTree->FlushPendingChanges();
	}
}

void UEntityWorldMetaData::StopResolvedTree()
{
	// Once per tree (PreDeinitialize, then Deinitialize, both come here): the consumers drop their handles and pointer before the tree goes.
	// Nothing is read: at a world's cleanup nothing is flushed. Broadcast even when the world metadata has lost its world, so that no consumer
	// is left with a pointer to a destroyed tree
	if (ResolvedTree.IsValid())
	{
		OnResolvedTreeRemoving().Broadcast(GetWorld(), *ResolvedTree);
	}
	FTSTicker::RemoveTicker(ResolvedTreeFlushTickHandle);
	ResolvedTreeFlushTickHandle.Reset();
	OnStoreChanging().Remove(ResolvedTreeStoreChangingHandle);
	OnStoreChanged().Remove(ResolvedTreeStoreChangedHandle);
	OnStoreRebuilt().Remove(ResolvedTreeStoreRebuiltHandle);
	ResolvedTreeStoreChangingHandle.Reset();
	ResolvedTreeStoreChangedHandle.Reset();
	ResolvedTreeStoreRebuiltHandle.Reset();
	// The tree goes with its bindings: a GetResolvedTree from now on is refused rather than given a tree no store event updates
	if (ResolvedTree.IsValid())
	{
		// A tree that is updating has its build, its flush or a provider's compute on the stack (a tree listener cleaned up the world, or the
		// metadata was turned off where no use scope defers it): destroying it would free memory those frames still use, so it is refused with
		// an ensure and that tree is never freed
		if (!ensureMsgf(!ResolvedTree->IsUpdating(), TEXT("UEntityWorldMetaData of '%s' removed while its resolved entity tree is updating (its build, its flush or a provider's compute on the stack): the tree is leaked"), *GetNameSafe(GetWorld())))
		{
			(void)ResolvedTree.Release();
		}
		ResolvedTree.Reset();
	}
}

bool UEntityWorldMetaData::HasResolvedTree() const
{
	return ResolvedTree.IsValid();
}

UE::EntityMetaData::Read::FResolvedEntityTree* UEntityWorldMetaData::GetResolvedTree()
{
	check(IsInGameThread());
	if (!ensureMsgf(ResolvedTree.IsValid(), TEXT("UEntityWorldMetaData::GetResolvedTree of '%s' before the tree started or after the world metadata's deinitialization"), *GetNameSafe(GetWorld())))
	{
		return nullptr;
	}
	BuildResolvedTreeIfNeeded();
	return ResolvedTree.Get();
}

void UEntityWorldMetaData::BuildResolvedTreeIfNeeded()
{
	check(IsInGameThread());
	if (ResolvedTree.IsValid() && !UE::EntityMetaData::Read::FResolvedEntityTreeOwnerAccess::IsBuilt(*ResolvedTree))
	{
		UE::EntityMetaData::Read::FResolvedEntityTreeOwnerAccess::Build(*ResolvedTree);
	}
}

bool UEntityWorldMetaData::BuildResolvedTreeIfVerifyAfterFlushEnabled()
{
	// Also a tree made before the check was turned on (an automation test started after the world was opened)
	if (ResolvedTree.IsValid() && !UE::EntityMetaData::Read::FResolvedEntityTreeOwnerAccess::IsBuilt(*ResolvedTree) && UE::EntityMetaData::Read::Private::IsVerifyResolvedTreeAfterFlushEnabled())
	{
		UE::EntityMetaData::Read::FResolvedEntityTreeOwnerAccess::Build(*ResolvedTree);
		return true;
	}
	return false;
}

void UEntityWorldMetaData::OnStoreChangingForResolvedTree(const UE::EntityMetaData::FEntityMetaDataStore& InStore, const UE::EntityMetaData::FEntityMetaDataPendingChanges& InPending)
{
	// Built before the change, so that the flush that applies it is checked too. No return when it was just built: the tree is built on the
	// store before the change, which still has to be captured and applied. Unless the build removed the world metadata: a listener of the
	// build's OnRebuilt that turns the metadata off removes it at the end of the build, and the tree went with it
	BuildResolvedTreeIfVerifyAfterFlushEnabled();
	if (!ResolvedTree.IsValid())
	{
		return;
	}
	UE::EntityMetaData::Read::FResolvedEntityTreeOwnerAccess::OnStoreChanging(*ResolvedTree, InStore, InPending);
}

void UEntityWorldMetaData::OnStoreChangedForResolvedTree(const UE::EntityMetaData::FEntityMetaDataStore& InStore, const UE::EntityMetaData::FEntityMetaDataChanges& InChanges)
{
	// A tree built now is built on the changed store: the change is already in it, and applying it again would only flush for nothing
	if (BuildResolvedTreeIfVerifyAfterFlushEnabled())
	{
		return;
	}
	UE::EntityMetaData::Read::FResolvedEntityTreeOwnerAccess::OnStoreChanged(*ResolvedTree, InStore, InChanges);
	ScheduleResolvedTreeFlush();
}

void UEntityWorldMetaData::OnStoreRebuiltForResolvedTree(const UE::EntityMetaData::FEntityMetaDataStore& InStore)
{
	// A tree built now is built on the rebuilt store: binding it again would list every node a second time and broadcast a second OnRebuilt
	if (BuildResolvedTreeIfVerifyAfterFlushEnabled())
	{
		return;
	}
	// A tree nothing listens to binds its nodes again at once (FResolvedEntityTree::OnStoreRebuilt), so that a consumer reading it right after
	// the rebuild (a Refresh) gets the store as it is; with listeners the rebind waits for the flush scheduled here
	UE::EntityMetaData::Read::FResolvedEntityTreeOwnerAccess::OnStoreRebuilt(*ResolvedTree, InStore);
	ScheduleResolvedTreeFlush();
}

void UEntityWorldMetaData::ScheduleResolvedTreeFlush()
{
	// No tree: the world metadata stopped following the store, during the flush that called this included
	if (ResolvedTreeFlushTickHandle.IsValid() || !ResolvedTree.IsValid() || !ResolvedTree->HasPendingChanges())
	{
		return;
	}
	ResolvedTreeFlushTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEntityWorldMetaData::OnResolvedTreeFlushTick));
}

bool UEntityWorldMetaData::OnResolvedTreeFlushTick(float InDeltaTime)
{
	// A core tick run inside the tree's own update (a listener that pumps the core ticker, as a modal dialog or a load can): the flush would
	// be refused, and a ticker added again would run again in that same tick without end. The ticker is kept for the next tick instead
	if (ResolvedTree->IsUpdating())
	{
		return true;
	}
	ResolvedTreeFlushTickHandle.Reset();
	ResolvedTree->FlushPendingChanges();
	// A store change made during the flush (by a listener, or by work the flush deferred) adds a new ticker, which the core ticker runs in
	// this same tick (FTSTicker::Tick also runs the tickers added during its tick): a second flush, of the changes made after this one took
	// its batch
	ScheduleResolvedTreeFlush();
	return false;
}
