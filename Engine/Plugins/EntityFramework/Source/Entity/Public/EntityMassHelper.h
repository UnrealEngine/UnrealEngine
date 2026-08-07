// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityHandle.h"
#include "MassCoreConcepts.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"

#define UE_API ENTITY_API

struct FMassEntityView;

namespace verse
{
	class entity;
}

/**
 * Entity-level Mass helper API.
 *
 * Replaces the former verse::mass_component. Each SceneGraph entity that needs a Mass
 * representation aggregates its fragments/tags/const-shared-fragments and initialization
 * signals into a per-entity FEntityMassState (stored on the verse::entity, created on the
 * first contribution). The Mass entity is created when the owning entity is added to the
 * scene and destroyed when it is removed (see EnsureMassEntityCreated / DestroyMassEntity,
 * invoked from the verse::entity lifecycle).
 *
 * The same call works in two phases, exactly like the old component:
 *   - Before the Mass entity exists (composition-building): contributions are accumulated
 *     into the pending composition. Use GetOrCreateMassState() from a contributor (mirrors
 *     the old GetOrCreateTransientComponentByType<mass_component>).
 *   - After the Mass entity exists (live mutation): contributions are applied directly to
 *     the live entity.
 * Call sites that only want to act when an aggregator already exists can guard with
 * HasMassState() (mirrors the old GetComponentByType<mass_component>).
 *
 * Interaction with Mass processing (see SceneGraph.Mass.DeferWhileProcessing):
 *   - When the entity is added to the scene while Mass is processing (game-thread code, e.g. actor tick, running while Mass processors execute in parallel),
 *     the Mass entity handle is reserved immediately but the build is deferred to the next Mass command flush.
 *     Until then contributions keep accumulating (the build consumes the final composition),
 *     Signal() calls are queued with the initialization signals, and GetEntityView() returns an invalid view.
 *   - Live mutations and Signal() broadcasts requested while Mass is processing are routed through deferred Mass commands
 *     and applied at the next command flush, in call order relative to each other.
 *   - The bool-returning const-shared mutators cannot know their result when deferred: they optimistically return true,
 *     so do not branch on the return value. A deferred mutation that can still fail at flush time logs its result there.
 *   - All of the above is game-thread only; these helpers do not support off-game-thread callers.
 */
namespace UE::SceneGraphAPI::Mass
{
	/**
	 * Ensures the entity has a Mass aggregator state, creating it on demand.
	 * If the entity is already in the scene (a late first contribution), the Mass entity is
	 * created immediately, mirroring how a transient component created mid-lifecycle would be
	 * advanced to the owning entity's current notification state.
	 */
	UE_API void GetOrCreateMassState(TNotNull<verse::entity*> Entity);

	/** Returns true if the entity currently has a Mass aggregator state. */
	UE_API bool HasMassState(TNotNull<const verse::entity*> Entity);

	/**
	 * Returns true if Mass representation is enabled for SceneGraph entities. When false, no per-entity
	 * Mass state is allocated and contributions are dropped (see SceneGraph.CreateMassEntity).
	 */
	UE_API bool IsMassEnabled();

	/**
	 * Adds a struct instance to the composition used to create the entity when it gets added
	 * to the scene. This is only meaningful before the Mass entity gets created.
	 * @param Fragment The initial values to use when adding the fragment type when creating the entity
	 */
	UE_API void AddInitializationFragment(TNotNull<verse::entity*> Entity, FConstStructView Fragment);

	/** Adds a Mass signal to emit after the entity gets created. Only meaningful before creation. */
	UE_API void AddInitializationSignal(TNotNull<verse::entity*> Entity, FName SignalName);

	/**
	 * Adds a fragment instance directly to the Mass entity if already created, or adds it to the
	 * pending composition when the entity is not yet created.
	 */
	UE_API void AddFragmentInstance(TNotNull<verse::entity*> Entity, FConstStructView Fragment);

	/**
	 * Adds a const shared fragment directly to the Mass entity if already created, or queues the
	 * instance into the pending composition when the entity is not yet created.
	 * While Mass is processing the mutation is deferred and the call optimistically returns true
	 * (the flush-time result is only logged) - do not branch on the return value.
	 */
	UE_API bool AddConstFragmentToShare(TNotNull<verse::entity*> Entity, FInstancedStruct&& DesiredSharedFragment);

	/**
	 * Replaces the const shared fragment directly on the Mass entity if already created, or replaces
	 * (or adds) the instance in the pending composition when the entity is not yet created.
	 * While Mass is processing the mutation is deferred and the call returns true without waiting for it:
	 * the swap cannot fail at flush time, since the value is interned before the deferred command runs.
	 */
	UE_API bool SwapConstFragmentToShare(TNotNull<verse::entity*> Entity, FInstancedStruct&& DesiredSharedFragment);

	/**
	 * Removes the const shared fragment of the given type from the Mass entity if already created,
	 * or removes it from the pending composition when the entity is not yet created.
	 * While Mass is processing the mutation is deferred and the call optimistically returns true
	 * (the flush-time result is only logged) - do not branch on the return value.
	 */
	UE_API bool RemoveConstFragmentToShare(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> FragmentType);

	/** Adds a tag directly to the Mass entity if already created, or to the pending composition otherwise. */
	UE_API void AddTag(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> DesiredTagType);

	/** Removes a tag directly from the Mass entity if already created, or from the pending composition otherwise. */
	UE_API void RemoveTag(TNotNull<verse::entity*> Entity, TNotNull<const UScriptStruct*> TagTypeToRemove);

	/**
	 * Removes any mix of element types (fragments, tags, shared, const shared, sparse) from the Mass
	 * entity in a single archetype change. If the entity is not yet created, removes from the pending
	 * composition.
	 */
	UE_API void RemoveElements(TNotNull<verse::entity*> Entity, TConstArrayView<const UScriptStruct*> ElementTypes);

	/**
	 * Signals the associated Mass entity with the provided signal.
	 * No-op (with an error log) before a Mass entity creation was requested or after it was destroyed.
	 * While a build is in flight (deferred command pending, or a synchronous build mid-creation-observers)
	 * the signal is queued and delivered right after the entity is initialized.
	 * On a live entity while Mass is processing the broadcast is deferred to the next command flush.
	 */
	UE_API void Signal(TNotNull<const verse::entity*> Entity, FName SignalName);

	/**
	 * Returns a view to the Mass entity associated with the SceneGraph entity. The returned view can be
	 * unset/invalid, so callers must test IsValid() before using it.
	 */
	UE_API FMassEntityView GetEntityView(TNotNull<const verse::entity*> Entity);

	//~ Templated conveniences -------------------------------------------------------------------

	template <typename TagType>
	void AddTag(TNotNull<verse::entity*> Entity)
	{
		static_assert(UE::Mass::CTag<TagType>, "Type is not derived from FMassTag.");
		AddTag(Entity, TBaseStructure<TagType>::Get());
	}

	template <typename TagType>
	void RemoveTag(TNotNull<verse::entity*> Entity)
	{
		static_assert(UE::Mass::CTag<TagType>, "Type is not derived from FMassTag.");
		RemoveTag(Entity, TBaseStructure<TagType>::Get());
	}

	template <typename FragmentType>
	bool RemoveConstFragmentToShare(TNotNull<verse::entity*> Entity)
	{
		static_assert(UE::Mass::CConstSharedFragment<FragmentType>, "Type is not derived from FMassConstSharedFragment.");
		return RemoveConstFragmentToShare(Entity, TBaseStructure<FragmentType>::Get());
	}

	/** Templated convenience for RemoveElements with compile-time types. */
	template <typename... TTypes>
	void RemoveElements(TNotNull<verse::entity*> Entity)
	{
		RemoveElements(Entity, { TBaseStructure<TTypes>::Get()... });
	}

	//~ Lifecycle hooks, invoked by verse::entity ------------------------------------------------

	/** Creates the Mass entity from the accumulated composition. Called when the owning entity is added to the scene. */
	UE_API void EnsureMassEntityCreated(TNotNull<verse::entity*> Entity);

	/** Destroys the Mass entity associated with the owning entity. Called when the owning entity is removed from the scene. */
	UE_API void DestroyMassEntity(TNotNull<verse::entity*> Entity);

	/** Frees the per-entity Mass aggregator state. Called when the owning entity is uninitialized or destroyed. */
	UE_API void ResetMassState(TNotNull<verse::entity*> Entity);
}

#undef UE_API
