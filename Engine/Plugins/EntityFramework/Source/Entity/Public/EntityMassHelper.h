// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityHandle.h"
#include "MassCoreConcepts.h"
#include "MassCoreTypes.h"
#include "Math/MathFwd.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#define UE_API ENTITY_API

struct FMassEntityView;
class UWorld;

namespace verse
{
	class entity;
}

/**
 * Entity-level Mass helper API.
 *
 * Replaces the former verse::mass_component.
 * Each SceneGraph entity that needs a Mass representation aggregates its fragments/tags/const-shared-fragments and initialization signals
 * into a per-entity FEntityMassState (kept in a table keyed by the verse::entity, created on the first contribution).
 * The Mass entity is created when the owning entity is added to the scene and destroyed when it is removed
 * (see EnsureMassEntityCreated / DestroyMassEntity, invoked from the verse::entity lifecycle).
 *
 * The same call works in two phases, exactly like the old component:
 *   - Before the Mass entity exists (composition-building): contributions are accumulated into the pending composition.
 *     Use GetOrCreateMassState() from a contributor (mirrors the old GetOrCreateTransientComponentByType<mass_component>).
 *   - After the Mass entity exists (live mutation): contributions are applied directly to the live entity.
 * Call sites that only want to act when an aggregator already exists can guard with HasMassState() (mirrors the old GetComponentByType<mass_component>).
 *
 * Interaction with Mass processing (see SceneGraph.Mass.DeferWhileProcessing):
 *   - When the entity is added to the scene while Mass is processing (game-thread code, e.g. actor tick, running while Mass processors execute in parallel),
 *     the Mass entity handle is reserved immediately but the build is deferred to the next Mass command flush.
 *     Until then contributions keep accumulating (the build consumes the final composition),
 *     Signal() calls are queued with the initialization signals, and GetEntityView() returns an invalid view.
 *   - An active creation batch scope holds builds the same way, handle reserved and build queued until the outermost scope closes (see FScopedEntityCreationBatch below).
 *   - Live mutations and Signal() broadcasts requested while Mass is processing are routed through deferred Mass commands
 *     and applied at the next command flush, in call order relative to each other.
 *   - The bool-returning const-shared mutators cannot know their result when deferred: they optimistically return true,
 *     so do not branch on the return value.
 *     A deferred mutation that can still fail at flush time logs its result there.
 *   - All of the above is game-thread only; these helpers do not support off-game-thread callers.
 */
namespace UE::SceneGraphAPI::Mass
{
	/**
	 * Ensures the entity has a Mass aggregator state, creating it on demand.
	 * If the entity is already in the scene (a late first contribution), the Mass entity is created immediately,
	 * mirroring how a transient component created mid-lifecycle would be advanced to the owning entity's current notification state.
	 */
	UE_API void GetOrCreateMassState(TNotNull<verse::entity*> Entity);

	/** Returns true if the entity currently has a Mass aggregator state. */
	UE_API bool HasMassState(TNotNull<const verse::entity*> Entity);

	/**
	 * Returns true if Mass representation is enabled for SceneGraph entities.
	 * When false, no per-entity Mass state is allocated and contributions are dropped (see SceneGraph.CreateMassEntity).
	 */
	UE_API bool IsMassEnabled();

	/**
	 * Creates the Mass core subsystems of a world whose type creates them on request (UMassSubsystemBase::DoesCoreWaitForRequest).
	 * They exist when the call returns.
	 * The first entities added to a scene make this call, so only code that needs the core before that calls it.
	 * Game thread only, as UMassSubsystemBase::RequestCoreForWorld.
	 * @return whether the world's type waits and the world hosts the SceneGraph Mass subsystem afterwards, the entry of its Mass core
	 */
	UE_API bool RequestMassCore(TNotNull<UWorld*> World);

	/**
	 * Adds a struct instance to the composition used to create the entity when it gets added to the scene.
	 * This is only meaningful before the Mass entity gets created.
	 * Staging the same fragment type twice with different values raises an ensure:
	 * two contributors claiming one fragment is an ownership conflict.
	 * A setter that must rewrite a staged value uses AddFragmentInstance instead.
	 * @param Fragment The initial values to use when adding the fragment type when creating the entity
	 */
	UE_API void AddInitializationFragment(TNotNull<verse::entity*> Entity, FConstStructView Fragment);

	/**
	 * Removes a fragment type staged by AddInitializationFragment from the composition used to create the entity.
	 * No-op once the Mass entity exists: a live entity keeps its fragments until its teardown drops the whole composition,
	 * so consumers reading the fragment across a same-frame component removal never observe it missing.
	 * Use RemoveElements to strip a fragment from a live entity.
	 */
	UE_API void RemoveInitializationFragment(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> FragmentType);

	/** Adds a Mass signal to emit after the entity gets created. Only meaningful before creation. */
	UE_API void AddInitializationSignal(TNotNull<verse::entity*> Entity, FName SignalName);

	/**
	 * Writes a fragment instance to the Mass entity if already created, adding the fragment when absent,
	 * or to the pending composition when the entity is not yet created.
	 * In both states the latest write wins, unlike AddInitializationFragment which reports a conflicting second staging.
	 */
	UE_API void AddFragmentInstance(TNotNull<verse::entity*> Entity, FConstStructView Fragment);

	/**
	 * Writes several fragment instances at once, in a single archetype change when the entity is live.
	 * Prefer it to repeated AddFragmentInstance calls when a component publishes more than one fragment.
	 */
	UE_API void AddFragmentInstances(TNotNull<verse::entity*> Entity, TConstArrayView<FConstStructView> Fragments);

	/**
	 * Edits one fragment of the entity in place, where AddFragmentInstance writes a whole value over it.
	 * Once the Mass entity exists the edit runs on the live fragment, deferred to the next command flush while Mass is processing.
	 * Before then it runs on the value staged for the creation.
	 * A fragment the entity does not carry yet is added default-constructed first, so the edit has a value to work on whenever it runs.
	 * Like the other contributions, the edit is dropped when Mass is disabled, the aggregator is consumed, the world has no Mass entity subsystem,
	 * or the entity is gone by the time a deferred edit reaches its flush.
	 * The edit owns what it captures: the deferred path runs it past the caller's scope.
	 */
	UE_API void ModifyFragment(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> FragmentType, TFunction<void(FStructView)> Mutation);

	/** Passed as a SignalOnChange to raise no signal. */
	inline constexpr EName NoSignalOnChange = NAME_None;

	/** Passed as bOutChanged by a caller that does not read whether the value changed. */
	inline constexpr bool* IgnoreChangedResult = nullptr;

	/** One value handed to SetFragmentsIfChanged. */
	struct FFragmentPublication
	{
		/** The value to write, read during the call only. */
		FConstStructView Fragment;

		/** Raised when the write changed the entity's value, NoSignalOnChange to raise nothing. */
		FName SignalOnChange;
	};

	/**
	 * Writes each given value over the entity's fragment of the same type when the two differ, and raises the signal given with it.
	 * The comparison runs where the write runs, against the value Mass holds at that point, so the caller keeps no copy of what it last published:
	 * the value staged for the creation before the Mass entity is built, the live fragment once it is,
	 * and the live fragment at the next command flush while Mass is processing, after the bridge mutations queued ahead of this one.
	 * A fragment the entity does not carry is left out: nothing is added and nothing is raised.
	 * A write queued behind a removal therefore does not bring the fragment back.
	 * One call raises a given signal once at most, however many of its values changed.
	 * A signal raised before the Mass entity is built is delivered with its initialization signals.
	 * The values are compared with UScriptStruct::CompareScriptStruct, which is native for a type declaring WithIdenticalViaEquality.
	 * The call is dropped, values and signals alike, when the entity has no Mass state or its creation was consumed:
	 * the root entity, a destroyed Mass entity before the re-add, or a synchronous build in flight higher up the call stack.
	 * Signal() still queues during such a build.
	 * A value whose type does not derive from FMassFragment asserts.
	 */
	UE_API void SetFragmentsIfChanged(TNotNull<verse::entity*> Entity, TConstArrayView<FFragmentPublication> Publications);

	/**
	 * Adds a const shared fragment directly to the Mass entity if already created, or queues the instance into the pending composition when the entity is not yet created.
	 * While Mass is processing the mutation is deferred and the call optimistically returns true (the flush-time result is only logged) - do not branch on the return value.
	 */
	UE_API bool AddConstFragmentToShare(TNotNull<verse::entity*> Entity, FInstancedStruct&& DesiredSharedFragment);

	/**
	 * Replaces the const shared fragment directly on the Mass entity if already created,
	 * or replaces (or adds) the instance in the pending composition when the entity is not yet created.
	 * Same-value tolerant: an identical swap is absorbed (skipped live, no-op at flush when deferred), so callers need not compare first.
	 * While Mass is processing the mutation is deferred and the call returns true without waiting for it:
	 * the swap cannot fail at flush time, since the deferred command interns the value right before swapping.
	 * bOutChanged, when given, reports whether the value differed: false on a failed call or an absorbed same-value swap,
	 * and always true on the deferred path, which cannot compare at call time against the value the flush will find.
	 * A caller that signals a change passes SignalOnChange instead of branching on bOutChanged:
	 * the signal is raised where the swap runs, at the flush on the deferred path, and only when the swap replaced or added a value.
	 * A signal raised before the Mass entity is built is delivered with its initialization signals.
	 * Notification applies to a live replacement only (see FMassEntityManager::SwapConstSharedFragmentForEntity);
	 * a value pending the entity creation lands with the creation.
	 */
	UE_API bool SwapConstFragmentToShare(TNotNull<verse::entity*> Entity, FInstancedStruct&& DesiredSharedFragment, bool* bOutChanged = IgnoreChangedResult
		, EMassSharedFragmentSwapNotification Notification = EMassSharedFragmentSwapNotification::NotifyObservers, FName SignalOnChange = NoSignalOnChange);

	/**
	 * Removes the const shared fragment of the given type from the Mass entity if already created,
	 * or removes it from the pending composition when the entity is not yet created.
	 * While Mass is processing the mutation is deferred and the call optimistically returns true (the flush-time result is only logged) - do not branch on the return value.
	 * On a live entity it also returns true without removing anything between MarkMassEntityPendingDestroy and DestroyMassEntity,
	 * so the return value is never a reliable signal that the fragment is gone.
	 */
	UE_API bool RemoveConstFragmentToShare(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> FragmentType);

	/** Adds a tag directly to the Mass entity if already created, or to the pending composition otherwise. */
	UE_API void AddTag(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> DesiredTagType);

	/**
	 * Removes a tag directly from the Mass entity if already created, or from the pending composition otherwise.
	 * On a live entity this is a no-op between MarkMassEntityPendingDestroy and DestroyMassEntity.
	 */
	UE_API void RemoveTag(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> TagTypeToRemove);

	/**
	 * Removes any mix of element types (fragments, tags, shared, const shared, sparse) from the Mass entity in a single archetype change.
	 * If the entity is not yet created, removes from the pending composition.
	 * On a live entity this is a no-op between MarkMassEntityPendingDestroy and DestroyMassEntity.
	 */
	UE_API void RemoveElements(TNotNull<verse::entity*> Entity, TConstArrayView<const UScriptStruct*> ElementTypes);

	/**
	 * Signals the associated Mass entity with the provided signal.
	 * No-op (with an error log) before a Mass entity creation was requested or after it was destroyed.
	 * While a build is in flight (deferred command pending, or a synchronous build mid-creation-observers)
	 * the signal is queued and delivered once the entity is initialized.
	 * On a live entity while Mass is processing the broadcast is deferred to the next command flush.
	 */
	UE_API void Signal(TNotNull<const verse::entity*> Entity, FName SignalName);

	/**
	 * Records a new global transform for the entity's FTransformFragment; marks before the flush coalesce into one write and one signal.
	 * Published by the next publication pass.
	 * The world's PrePhysics publication node (owned by USceneGraphMassSubsystem) publishes inside the world tick.
	 * USceneGraphTransformPublicationProcessor publishes from the Setup stage of the Mass end-of-frame pass at the world's end-of-frame point.
	 * Dropped instead when the Mass representation is replaced or destroyed first, the archetype carries no FTransformFragment,
	 * or the world has no live publication node (no subsystem, failed registration, or tearing down).
	 * Before the Mass entity exists the value replaces the pending FTransformFragment initialization value when one exists;
	 * otherwise (including the consumed state after a destroy) the mark is dropped.
	 * When SceneGraph.Mass.DeferTransformPublication is false this publishes inline per entity instead; pre-creation marks drop,
	 * and an entry queued before a runtime flip is refreshed so the pending flush republishes the latest transform.
	 * Game thread only.
	 */
	UE_API void MarkTransformDirty(TNotNull<const verse::entity*> Entity, const FTransform& NewGlobalTransform);

	/**
	 * Publishes the world's pending transforms recorded by MarkTransformDirty:
	 * writes each queued entity's FTransformFragment and raises a single batched TransformChanged signal.
	 * The world's publication node calls this every PrePhysics pass.
	 * USceneGraphTransformPublicationProcessor calls it at the start of the Setup stage of every Mass end-of-frame pass.
	 * Tests and manual flushes call it directly.
	 * While Mass is processing, the publication goes through a deferred command that the end flush of the run in flight lands.
	 * A world with no Mass entity subsystem left drops the entries.
	 * Game thread only.
	 */
	UE_API void FlushDirtyTransforms(TNotNull<UWorld*> World);

	/**
	 * Returns a view to the Mass entity associated with the SceneGraph entity.
	 * The returned view can be unset/invalid, so callers must test IsValid() before using it.
	 */
	UE_API FMassEntityView GetEntityView(TNotNull<const verse::entity*> Entity);

	//~ Templated conveniences -------------------------------------------------------------------

	template <typename TagType>
	void AddTag(TNotNull<verse::entity*> Entity)
	{
		static_assert(UE::Mass::CTag<TagType>, "Type is not derived from FMassTag.");
		AddTag(Entity, TBaseStructure<TagType>::Get());
	}

	/** Same pending-destroy window as the non-template overload. */
	template <typename TagType>
	void RemoveTag(TNotNull<verse::entity*> Entity)
	{
		static_assert(UE::Mass::CTag<TagType>, "Type is not derived from FMassTag.");
		RemoveTag(Entity, TBaseStructure<TagType>::Get());
	}

	/** Same pending-destroy window as the non-template overload, including the optimistic true. */
	template <typename FragmentType>
	bool RemoveConstFragmentToShare(TNotNull<verse::entity*> Entity)
	{
		static_assert(UE::Mass::CConstSharedFragment<FragmentType>, "Type is not derived from FMassConstSharedFragment.");
		return RemoveConstFragmentToShare(Entity, TBaseStructure<FragmentType>::Get());
	}

	/** Templated convenience for RemoveElements with compile-time types; same pending-destroy window as the non-template overload. */
	template <typename... TTypes>
	void RemoveElements(TNotNull<verse::entity*> Entity)
	{
		RemoveElements(Entity, { TBaseStructure<TTypes>::Get()... });
	}

	/** Templated convenience for AddFragmentInstances taking the fragment values directly. */
	template <UE::Mass::CFragment... TFragments>
	void AddFragmentInstances(TNotNull<verse::entity*> Entity, const TFragments&... Fragments)
	{
		AddFragmentInstances(Entity, { FConstStructView::Make(Fragments)... });
	}

	/** Templated convenience for ModifyFragment handing the edit a typed reference. */
	template <UE::Mass::CFragment TFragment, typename TMutation>
	void ModifyFragment(TNotNull<verse::entity*> Entity, TMutation&& Mutation)
	{
		ModifyFragment(Entity, TBaseStructure<TFragment>::Get()
			, [Mutation = Forward<TMutation>(Mutation)](const FStructView Fragment)
			{
				Mutation(Fragment.Get<TFragment>());
			});
	}

	//~ Lifecycle hooks, invoked by verse::entity ------------------------------------------------

	/**
	 * Creates the Mass entity from the accumulated composition.
	 * Called when the owning entity is added to the scene.
	 * While an FScopedEntityCreationBatch is active (and SceneGraph.Mass.BatchEntityCreation is enabled),
	 * the entity handle is reserved immediately but the build is queued with the batch and runs when the outermost scope closes.
	 * Until then the entity behaves exactly like a creation deferred while Mass is processing:
	 * contributions keep accumulating into the pending composition, Signal() calls queue with the initialization signals, and GetEntityView() returns an invalid view.
	 */
	UE_API void EnsureMassEntityCreated(TNotNull<verse::entity*> Entity);

	/**
	 * Batches the Mass entity creation of every EnsureMassEntityCreated call made while a scope is active.
	 * Queued creations flush when the outermost scope closes: they are grouped by (composition, const shared fragment values)
	 * and each group is created through a single batched Mass call, so archetype resolution and the creation observers run once per group instead of once per entity.
	 * A group's initialization signals are delivered batched per signal name, so the relative delivery order of DIFFERENT signal names on one entity is not preserved across a group.
	 * When Mass is processing at flush time the batch is pushed as one deferred create command per world instead (same contract as SceneGraph.Mass.DeferWhileProcessing),
	 * and entities destroyed between queue and flush release their reserved handle at the flush.
	 * Scopes nest - inner scopes are absorbed by the outermost - and are game-thread only.
	 * verse::entity opens one around each scene-add notification loop; SceneGraph.Mass.BatchEntityCreation=false stops scopes from collecting and restores the per-entity builds.
	 * Creation observers broadcast for the whole group before any member is finalized (Live).
	 * A creation observer may contribute to another entity that is still pending in the same flush; the mutated member then leaves its group and rebuilds,
	 * re-grouped with any other drifted members, in a later round of the same flush (cascading as needed - a drifted rebuild's observers can drift further members).
	 * Each member is still created through exactly one batched call, but the flush's broadcast count and build order are not fixed by the initial grouping.
	 * Observer broadcasts during a flush can free or replace the per-entity aggregator state:
	 * never cache a state reference across a call that can broadcast observers - re-resolve it afterwards.
	 */
	class FScopedEntityCreationBatch
	{
	public:
		UE_API FScopedEntityCreationBatch();
		UE_API ~FScopedEntityCreationBatch();

		FScopedEntityCreationBatch(const FScopedEntityCreationBatch&) = delete;
		FScopedEntityCreationBatch& operator=(const FScopedEntityCreationBatch&) = delete;

	private:
		/** Set when the scope was opened on the game thread; an off-thread scope is inert. */
		bool bOpened = false;
	};

	/**
	 * Marks the entity's Mass state as pending destroy:
	 * element removals on the built entity become no-ops until DestroyMassEntity runs (removals from a pending composition still apply).
	 * Adds are not gated - a later teardown notification in the same pass can still read them back.
	 * Called before component teardown notifications so per-component strips don't each pay an archetype move
	 * plus an observer broadcast for composition the batched destroy drops wholesale;
	 * the gated removals reach their Remove observers through the destroy's DestroyEntity pass (the EMassObservedOperation::Remove alias covers both).
	 * A mark MUST be paired with DestroyMassEntity in the same teardown pass -
	 * the destroy's tail is the only clearing site on a live state, so an unpaired mark silently gates every later removal (ensure'd on re-mark).
	 */
	UE_API void MarkMassEntityPendingDestroy(TNotNull<verse::entity*> Entity);

	/**
	 * Destroys the Mass entity associated with the owning entity.
	 * Called when the owning entity is removed from the scene, or torn down to be replaced by reinstancing.
	 */
	UE_API void DestroyMassEntity(TNotNull<verse::entity*> Entity);

	/** Frees the per-entity Mass aggregator state. Called when the owning entity is uninitialized or destroyed. */
	UE_API void ResetMassState(TNotNull<verse::entity*> Entity);

	//~ Detached Mass entities ---------------------------------------------------------------------

	/**
	 * What a detached Mass entity is created with: the same kinds of contributions a verse::entity aggregates before its Mass entity is
	 * built, as plain values. A detached Mass entity stands for a SceneGraph entity that is not loaded (see CreateDetachedMassEntities).
	 */
	struct FDetachedMassEntityDesc
	{
		/** Fragments (FMassFragment) and their initial values, one per type. */
		TArray<FInstancedStruct> Fragments;

		/**
		 * The const shared fragments and the tags, which entities mostly have in common. Null for none. Descs that point to the same
		 * object cost one resolution of its fragments between them, where descs with their own equal copy cost one each: point the
		 * descs of entities that share them to one object.
		 */
		TSharedPtr<const struct FDetachedMassEntitySharedDesc> Shared;
	};

	/** See FDetachedMassEntityDesc::Shared. */
	struct FDetachedMassEntitySharedDesc
	{
		/** Const shared fragments (FMassConstSharedFragment), one per type. */
		TArray<FInstancedStruct> ConstSharedFragments;

		/** Tags (FMassTag). */
		TArray<const UScriptStruct*> Tags;
	};

	/**
	 * Whether CreateDetachedMassEntities would create anything now: false when Mass is disabled, World hosts no Mass entity manager, or
	 * Mass is processing. To ask before preparing descs that a refusal would throw away. Game thread only.
	 */
	UE_API bool CanCreateDetachedMassEntities(TNotNull<UWorld*> World);

	/**
	 * Creates Mass entities that no verse::entity owns, in the entity manager SceneGraph entities of World are created in, so the same
	 * processors present them. Used to present entities that are not loaded, from what their packages say about them.
	 * Built like a creation batch of verse::entity (see FScopedEntityCreationBatch): grouped by (composition, const shared fragment values),
	 * one batched Mass call per group, then one batched TransformChanged signal, which is what places a new entity's render state.
	 * A detached Mass entity carries no FVerseEntityFragment: nothing links it to an entity. The caller owns it, keeps alive what its
	 * fragments reference weakly, and destroys it with DestroyDetachedMassEntities.
	 * OutEntityHandles gets one handle per desc, unset where the entity could not be created.
	 * Returns false, creating nothing, when CanCreateDetachedMassEntities says so: unlike a verse::entity's build nothing is queued, the
	 * caller retries. Game thread only.
	 */
	UE_API bool CreateDetachedMassEntities(TNotNull<UWorld*> World, TConstArrayView<FDetachedMassEntityDesc> Descs, TArray<FMassEntityHandle>& OutEntityHandles);

	/** Destroys entities CreateDetachedMassEntities created, at the next Mass command flush. Unset and stale handles are skipped. */
	UE_API void DestroyDetachedMassEntities(TNotNull<UWorld*> World, TConstArrayView<FMassEntityHandle> EntityHandles);

	/**
	 * Writes the FTransformFragment of detached Mass entities and raises one batched TransformChanged signal, as FlushDirtyTransforms does
	 * for the entities of the world. Returns false, writing nothing, while Mass is processing: the caller retries. Game thread only.
	 */
	UE_API bool SetDetachedMassEntityTransforms(TNotNull<UWorld*> World, TConstArrayView<TPair<FMassEntityHandle, FTransform>> Transforms);

}

#undef UE_API
