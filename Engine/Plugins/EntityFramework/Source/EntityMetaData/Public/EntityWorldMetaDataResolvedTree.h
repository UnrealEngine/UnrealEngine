// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "Delegates/IDelegateInstance.h"
#include "EntityMetaDataStore.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "EntityWorldMetaDataResolvedTree.generated.h"

#define UE_API ENTITYMETADATA_API

class UEntityWorldMetaData;

namespace UE::EntityMetaData::Read
{
class FResolvedEntityTree;
}

/**
 * The resolved entity tree of an editor world (UE::EntityMetaData::Read::FResolvedEntityTree): every entity loading the world would create,
 * with a handle per entity.
 *
 * Results:
 *   - the tree is kept up to date from UEntityWorldMetaData's change sets, usually once per frame (at most once per flush);
 *   - a consumer of the world's entities (a tool listing them, a proxy drawing them) listens to the tree instead of the store's events.
 *
 * The tree is built:
 *   - on the first GetTree or BuildTreeIfNeeded. The outliner of the editor asks for every editor world when the world's tree is created
 *     (SceneGraph.EntityMetaData.Outliner.Enabled, on by default); with it off, a world nobody asks about costs nothing;
 *   - at the store's first event when the tree is checked after each flush (Read::Private::IsVerifyResolvedTreeAfterFlushEnabled: every
 *     automation test, or SceneGraph.EntityMetaData.ResolvedTree.VerifyAfterFlush).
 *
 * Store changes are applied:
 *   - at the next core tick (a one-shot core ticker added by the first change); a core tick run inside the tree's own update leaves them for
 *     the tick after;
 *   - or at once, by FResolvedEntityTree::FlushPendingChanges.
 *
 * At a store rebuild (a Refresh), every node of a built tree is bound again by path, and the handles of the entities still there are kept:
 *   - at once when nothing listens to the tree, so that a read right after the rebuild gets the rebuilt store;
 *   - at the next flush when something listens, which broadcasts OnRebuilt.
 *
 * Lifetime:
 *   - created with UEntityWorldMetaData (the same world types and the same SceneGraph.EntityMetaData.Enabled gate), which it depends on;
 *   - created and removed with it too when a test turns the metadata on or off at run time (UE::EntityMetaData::OnEnabledChanged; the console
 *     cannot change it);
 *   - removed with its world (the world's cleanup) or with the metadata turned off. Turned off, the subsystem flushes the tree first, so a
 *     consumer gets the last changes. Turned off from a listener of the tree, the removal waits for the end of the outermost
 *     FMetaDataUseScope, so that flush runs once the tree's own flush is over, with its caller still on the stack, and broadcasts (OnChanged,
 *     or OnRebuilt after a store rebuild) only when changes arrived meanwhile. At the world's cleanup nothing is flushed, nor while the tree
 *     is updating (a flush is refused then): the changes since the last flush are dropped with the tree. Then GetTree is refused;
 *   - the tree is destroyed with the subsystem's removal, right after OnTreeRemoving. A tree pointer is not kept across anything that can
 *     remove the subsystem (a flush or a build whose listener turns the metadata off, a world's cleanup): reach the tree through the
 *     subsystem (HasTree, GetTree), or hold an FMetaDataUseScope across the use, which delays a turn-off of the metadata until it ends. A
 *     subsystem removed while its tree is updating (its build, its flush or a provider's compute on the stack: a tree listener cleaned up the
 *     world) does not destroy the tree: it leaks it, with an ensure;
 *   - a consumer learns that a tree is created from OnTreeCreated and that it goes from OnTreeRemoving, both static, for every editor world
 *     and every cause (a world loaded or cleaned up, the metadata turned on or off). In OnTreeRemoving it drops its tree pointer and its
 *     handles and removes its delegates of the tree, and reads nothing: the subsystem's final flush, when the metadata is turned off, comes
 *     before OnTreeRemoving, so its OnChanged or OnRebuilt still reaches the consumer. A consumer that starts after a world was loaded gets
 *     that world's tree from Get(World)->GetTree().
 *
 * @todo_sg_metadata fold into UEntityWorldMetaData: this subsystem only follows it (the same world types and enabled gate, created and
 * removed with it). It is separate so that the tree could be added without editing UEntityWorldMetaData; folded, it needs no store bindings
 * of its own, no empty store for a missing world metadata and no lazy build waiting on the order of the subsystems' PostInitialize
 */
UCLASS(MinimalAPI)
class UEntityWorldMetaDataResolvedTree : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	UE_API UEntityWorldMetaDataResolvedTree();
	UE_API virtual ~UEntityWorldMetaDataResolvedTree() override;

	/** The subsystem of InWorld, or nullptr when InWorld is null, is not an editor world, or the metadata is disabled. */
	static UE_API UEntityWorldMetaDataResolvedTree* Get(const UWorld* InWorld);

	//~ Begin UWorldSubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void PreDeinitialize() override;
	UE_API virtual void Deinitialize() override;
	//~ End UWorldSubsystem interface

	/**
	 * The tree, built on first use. Null, with an ensure, once the subsystem is deinitialized (HasTree): no store event would update it.
	 *
	 * The pointer is not kept across anything that can remove the subsystem (the metadata turned off, the world cleaned up), as the tree is
	 * destroyed with it: ask the subsystem again, or hold an FMetaDataUseScope across the use, which delays a turn-off of the metadata until it
	 * ends.
	 */
	UE_API UE::EntityMetaData::Read::FResolvedEntityTree* GetTree();

	/** Whether GetTree gives a tree: false once the subsystem is deinitialized. */
	UE_API bool HasTree() const;

	/**
	 * Builds the tree when nobody did yet, which broadcasts OnRebuilt to its listeners. For a consumer that bound the tree it was given by
	 * OnTreeCreated and needs it built. Does nothing once the subsystem is deinitialized (HasTree).
	 */
	UE_API void BuildTreeIfNeeded();

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTreeCreated, UWorld* /*World*/, UE::EntityMetaData::Read::FResolvedEntityTree& /*Tree*/);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTreeRemoving, UWorld* /*World*/, UE::EntityMetaData::Read::FResolvedEntityTree& /*Tree*/);

	/**
	 * Broadcast when an editor world's tree subsystem is created (Initialize): with a world being loaded, and when a test turns the metadata on
	 * at run time. The tree is not built yet and its store may not be read yet: the handler binds the tree's OnChanged and OnRebuilt, keeps
	 * the tree, and builds it with the subsystem's GetTree or BuildTreeIfNeeded: unless the tree is checked after every flush (an automation
	 * test, or SceneGraph.EntityMetaData.ResolvedTree.VerifyAfterFlush), only these two build it, and a tree that is not built broadcasts nothing. The
	 * world's entities then arrive through OnRebuilt once the store is read. Static: bound once, for every world.
	 */
	static UE_API FOnTreeCreated& OnTreeCreated();

	/**
	 * Broadcast before an editor world's tree is released: at the world's cleanup, or when the metadata is turned off. The handler drops its
	 * handles and its pointer to the tree, and removes its delegates of the tree; it does not flush the tree or read its store (at the world's
	 * cleanup the store may be reset already). The tree is destroyed when the handlers return (leaked, with an ensure, while it is updating).
	 * Broadcast once for every tree that was created; the world is null when the subsystem has lost it by then, so a handler finds what it
	 * holds from the tree.
	 */
	static UE_API FOnTreeRemoving& OnTreeRemoving();

private:
	/**
	 * Broadcasts OnTreeRemoving, removes the flush ticker and the store bindings, and destroys the tree (leaked, with an ensure, while it is
	 * updating).
	 */
	void StopFollowingStore();

	/**
	 * Builds the tree now when it is checked after each flush (Read::Private::IsVerifyResolvedTreeAfterFlushEnabled) and nobody built it yet.
	 * True when it built it.
	 */
	bool BuildIfVerifyAfterFlushEnabled();

	void OnStoreChanging(const UE::EntityMetaData::FEntityMetaDataStore& InStore, const UE::EntityMetaData::FEntityMetaDataPendingChanges& InPending);
	void OnStoreChanged(const UE::EntityMetaData::FEntityMetaDataStore& InStore, const UE::EntityMetaData::FEntityMetaDataChanges& InChanges);
	void OnStoreRebuilt(const UE::EntityMetaData::FEntityMetaDataStore& InStore);

	/** Adds the one-shot ticker that flushes the tree at the next core tick, unless it is already added. */
	void ScheduleFlush();
	bool OnFlushTick(float InDeltaTime);

	TUniquePtr<UE::EntityMetaData::Read::FResolvedEntityTree> Tree;
	TWeakObjectPtr<UEntityWorldMetaData> WorldMetaData;

	/** The store of a tree made without world metadata: empty. */
	UE::EntityMetaData::FEntityMetaDataStore EmptyStore;

	FDelegateHandle StoreChangingHandle;
	FDelegateHandle StoreChangedHandle;
	FDelegateHandle StoreRebuiltHandle;
	FTSTicker::FDelegateHandle FlushTickHandle;
};

#undef UE_API
