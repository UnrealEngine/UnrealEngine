// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "InterfaceInstance.h"
#include "SpatialMath/Transform.h"
#include "UpdateConnector.h"
#include "TransformElements.h"
#include "VersePointer.h"
#include "Origin.h"

#include "SceneGraph.transform_component.gen.h"
#include "TransformEntityComponent.generated.h"

class FTransformComponentBridge;
class IReplicatedMovementHandler;

namespace UE
{
	// Stored in four-bit fields on transform_component.
	enum class EPredictsTransformAccessPolicy : uint8
	{
		Default,
		BridgeDefault,
		Proceed,
		Warn,
		Skip,
		Abort,
		RuntimeError,
		BridgeDefaultAtLeastWarn,
		BridgeDefaultAtLeastSkip,
		BridgeDefaultAtLeastAbort
	};

	static_assert(static_cast<uint8>(EPredictsTransformAccessPolicy::BridgeDefaultAtLeastAbort) < (1 << 4));

	struct FTransformPredictUtils;
	struct FTransformResimulationUtils;
}

namespace verse {

/**
 */
class transform_component : public component
{
	TRANSFORM_COMPONENT_DEF();

public:

	// UObject 
	virtual void BeginDestroy() override;
	ENTITY_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;

	// component interface
	ENTITY_API virtual void OnInitializedInternal() override;
	ENTITY_API virtual void OnUninitializingInternal() override;

	ENTITY_API virtual void GetLifetimeReplicatedProps(TArray<class FLifetimeProperty>& OutLifetimeProps) const override;
	ENTITY_API virtual void GetReplicatedCustomConditionState(FCustomPropertyConditionState& OutActiveState) const override;

	/**
	 * Method to set the global transform of an entity and notifying listeners
	 * Note this method will update the local transform to parent/origin to match the global one
	 * @param NewGlobalTransform The new global transform
	 */
	ENTITY_API void SetGlobalFTransform(const FTransform& NewGlobalTransform);
	ENTITY_API  void SetGlobalTransform(FVTransform const& NewGlobalTransform);
	void SetGlobalTransform(Eaccessor, FVTransform const& NewGlobalTransform)
	{
		SetGlobalTransform(NewGlobalTransform);
	}

	/**
	 * Method to set the global transform of an entity without changing the local transform
	 * this is intended to be used in internal operations when we'll move a lot of entities 
	 * and won't do it in the proper order.
	 * 
	 * @param NewGlobalTransform The new global transform
	 */
	ENTITY_API void SetGlobalFTransformDirect(const FTransform& NewGlobalTransform);

	/**
	 * Method to get the global transform of an entity, this method will return the last computed transform
	 * @return the global transform of this entity
	 */
	ENTITY_API FTransform GetGlobalFTransformDirect() const;

	/**
	 * Method to get the global transform of an entity, this method will recompute if any of its dependant transform was changed 
	 * @return the global transform of this entity
	 */
	ENTITY_API FTransform GetGlobalFTransform() const;
	ENTITY_API FVTransform GetGlobalTransform() const;
	ENTITY_API void GetGlobalTransform(Eaccessor, FVTransform& OutGlobalTransform) const;

	/**
	 * The global and local transforms healed and returned with no <predicts> gate and no tracking:
	 * the transform graph's own reads, a dependency resolved while a transform heals, a write's read of what it composes over,
	 * and the component's own reads ahead of its gates.
	 * A presentation's read of where its entity is belongs here too, a sound placing its audio component: nothing it reads reaches predicted code.
	 * A <predicts> read of the transform itself goes through the getters above.
	 */
	ENTITY_API FVTransform GetGlobalTransformUntracked() const;
	ENTITY_API FTransform GetGlobalFTransformUntracked() const;
	ENTITY_API FVTransform GetLocalTransformUntracked() const;
	ENTITY_API FTransform GetLocalFTransformUntracked() const;

	/**
	 * Method to set the local transform of an entity and notifying listeners
	 * Note this method will update the global transform from its parent/origin
	 * @param NewLocalTransform the new local transform
	 */
	ENTITY_API void SetLocalFTransform(const FTransform& NewLocalTransform);
	ENTITY_API void SetLocalTransform(FVTransform const& NewLocalTransform);
	void SetLocalTransform(Eaccessor, FVTransform const& NewLocalTransform)
	{
		SetLocalTransform(NewLocalTransform);
	}

	/**
	 * Method to get the local transform of an entity, this method will recompute if any of its dependant transform was changed
	 * @return the local transform of this entity
	 */
	ENTITY_API void GetLocalTransform(Eaccessor, FVTransform& OutLocalTransform) const;
	ENTITY_API FVTransform GetLocalTransform() const;
	ENTITY_API FTransform GetLocalFTransform() const;

	/**
	 * Method to get the local transform of an entity, this method will return the last computed transform
	 * @return the local transform of this entity
	 */
	ENTITY_API FTransform GetLocalFTransformDirect() const;

	/**
	 * Method to set origin other than the parent default
	 * @param NewOrigin for this entity */
	ENTITY_API void SetOrigin(TInterfaceInstance<origin> NewOrigin);
	ENTITY_API void SetOrigin(Eaccessor, TOptional<TInterfaceInstance<origin>> const& NewOrigin);

	/** Method to get the origin of an entity */
	ENTITY_API TOptional<TInterfaceInstance<origin>> GetOrigin() const;

	/** Returns the parent entity for the entity owning the transform_component, taking the origin into account. Returns null if there's no parent. */
	ENTITY_API static const entity* GetOriginParentEntity(const entity* Child);

	ENTITY_API static const transform_component* GetNearestTransformComponent(const entity* Target);

	/** Method to reset the reset of an entity and default it back to its parent */
	ENTITY_API void ResetOrigin();

	enum class EIncludeParents
	{	
		Yes, No
	};
	/** Determines if the provided Target entity has this entity as its origin. */
	ENTITY_API bool IsOriginForEntity(const entity* Target, EIncludeParents IncludeParents) const;

	/** return the transform changed connector */
	ENTITY_API const FUpdateConnector& GetTransformChangedConnector() const; 

	/**
	 * Signals the transform changed connector though the transform did not change: where it is drawn did.
	 * A render-only offset over it does that, such as the one a correction fades out of view.
	 * See UE::SceneGraphAPI::GetRenderGlobalFTransform.
	 * The signal reaches what listens to this transform and to every transform that follows it, as a move does.
	 * Whatever draws from them then reads where to draw again.
	 * The Mass render offset of the entity is evaluated again, see UE::SceneGraphAPI::Mass::MarkRenderOffsetDirty.
	 * Replication is not told: nothing it holds changed.
	 * A listener cannot tell the signal from a move.
	 * One that takes it for a write of the transform sees a write pending for as long as the offset moves.
	 * The actor transform bridge does, where it pushes entity writes to its actor.
	 */
	ENTITY_API void SignalRenderTransformChanged();

#if WITH_EDITOR
	ENTITY_API virtual void OnTearDownForReInstantiation(TNotNull<UWorld*> InWorld) override;
	ENTITY_API virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
	/**
	 * The Verse-declared name of the property holding the entity's LOCAL transform, which entity metadata records for this component (see
	 * TransformComponentMetaData.h).
	 *
	 * Results:
	 *   - the Verse name, not the reflected one (a Verse property is reflected under a mangled name), so FindPropertyByName finds nothing;
	 *   - resolve it with UE::EntityMetaData::Rules::FindPropertyByVerseName;
	 *   - compare it with a record key through UE::EntityMetaData::Rules::GetVerseNameOfRecordKey.
	 *
	 * Why local: unlike the world-space fragment staged on the Mass entity, the metadata stays valid when a parent is moved and resaved in
	 * another package: readers recompose the world transform from the parent chain.
	 */
	ENTITY_API static FName GetLocalTransformVerseName();

	/**
	 * The Verse-declared name of the property holding the entity's origin. Entity metadata does not record the origin, only whether a level
	 * saved a value for it (FEntityMetaDataComposedComponent::IsUnrecordedValueSet).
	 *
	 * Results:
	 *   - the Verse name, not the reflected one (a Verse property is reflected under a mangled name), so FindPropertyByName finds nothing;
	 *   - resolve it with UE::EntityMetaData::Rules::FindPropertyByVerseName;
	 *   - compare it with a record key through UE::EntityMetaData::Rules::GetVerseNameOfRecordKey.
	 */
	ENTITY_API static FName GetOriginVerseName();
#endif // WITH_EDITORONLY_DATA

	ENTITY_API FTransform GetDependentTransform() const;

	/** 
	 * Used to stop replicating the LocalTransform. Useful if the transform is driven by a separate local system on the client.
	 * Note that the Origin container is still replicated.
	 */
	ENTITY_API void DisableTransformReplication();

	/** Re-enable the replication of the LocalTransform if it was previously disabled. */
	ENTITY_API void EnableTransformReplication();

	/** Server: set the owning entity's Iris server frame stamp to the movement handler frame of the current LocalTransform. Called on every LocalTransform write and when the entity starts replicating. */
	void StampReplicatedServerFrame();

	/**
	 * Client: a replicated local transform with the server frame it belongs to,
	 * carried by the <predicts> payload a server write inside a <predicts> handler travels with
	 * (SceneGraph.Predicts.ReplicateTransformAlongPayload).
	 * Iris values arrive through OnRep_LocalTransformInternal.
	 * The world's movement handler judges it by its records: landed for its history,
	 * dropped as a copy of a frame Iris already delivered or as older than a frame the object already holds,
	 * or declined as the newest, which then applies as a replicated value does.
	 * Unstamped, or with no handler to judge it, it is refused.
	 */
	ENTITY_API void ReceiveReplicatedLocalTransform(int32 ServerFrame, const FVTransform& NewLocalTransform);

	/**
	 * Applies LocalTransformInternal after something wrote it straight into the property without the RepNotify, as live edit does.
	 * VerseVM resolves no RepNotify that takes the previous value (SOL-10474), so a live edit on a VerseVM server reaches
	 * nothing else: the global transform, the physics bodies and the dependents keep the old transform.
	 * Applied as a replicated value is; nothing changes when the RepNotify already applied it.
	 */
	ENTITY_API void ApplyWrittenLocalTransform();

	/**
	 * Module startup and shutdown: the local transform as a native field of the <predicts> payload,
	 * the client listener that lands it, and the listener for the end of a client <predicts> call.
	 */
	static void RegisterPredictsTransformReplication();
	static void UnregisterPredictsTransformReplication();

	// Configure native policies while unbridged. Actor interop rules own the policies while bridged.
	ENTITY_API void SetPredictsTransformAccessPolicies(UE::EPredictsTransformAccessPolicy ReadPolicy, UE::EPredictsTransformAccessPolicy WritePolicy);
	void GetPredictsTransformAccessPolicies(UE::EPredictsTransformAccessPolicy& OutReadPolicy, UE::EPredictsTransformAccessPolicy& OutWritePolicy) const
	{
		OutReadPolicy = PredictsTransformReadPolicy;
		OutWritePolicy = PredictsTransformWritePolicy;
	}

private:
	ENTITY_API void SetGlobalFTransformUntracked(const FTransform& NewGlobalTransform, const FTransform& CurrentGlobalTransform);
	void SetLocalFTransformUntracked(const FTransform& NewLocalTransform, const FTransform& CurrentLocalTransform);
 
	friend class ::FTransformComponentBridge;

	/** Global transform of this entity (i.e., absolute) */
	TPtr<FVTransform> GlobalTransformInternal;

	/** Local transform of this entity (i.e., relative) */
	TPtr<FVTransform> LocalTransformInternal;

	FTransform LastDependentTransform = FTransform::Identity;

	/** Optional Origin of this entity, otherwise it should be relative to its parent */
	TPtr<TOptional<TInterfaceInstance<origin>>> OriginInternal;

	/** Optional Origin proxy used for replication */
	TPtr<TOptional<TInterfaceInstance<origin>>> OriginProxyInternal;

	/** Optimized connector list type, which usually has exactly 1 entry */
	using FUpdateConnectorList = TArray<FUpdateConnectorWeak, TInlineAllocator<1>>;
	
	/**
	 * Tells one dependency from another.
	 * NameTag hashes the names on the outer chain of the dependency, so a rename or a reparent of an outer changes it.
	 * IdentityTag hashes the identity of the dependency object, so it stays the same when only the names change. It is 0 when it is unknown.
	 * Do not use this as a key in a set or a map: the comparison is not transitive.
	 */
	struct FDependentTag
	{
		FDependentTag() = default;
		FDependentTag(const uint32 InNameTag, const uint32 InIdentityTag)
			: NameTag(InNameTag)
			, IdentityTag(InIdentityTag)
		{
		}

		/** The same dependency when the names are the same, or when the object is the same and only its outer names changed */
		bool operator==(const FDependentTag& Other) const
		{
			return NameTag == Other.NameTag || (IdentityTag != 0 && IdentityTag == Other.IdentityTag);
		}

	private:
		uint32 NameTag = 0;
		uint32 IdentityTag = 0;
	};

	/*
	 * What a transform follows through origins, itself or through what it follows:
	 * what UE::FTransformPredictUtils judges a client <predicts> read or write by under the origin policies.
	 * On uint64 so the member packs with the bits beside it.
	 */
	enum class EOriginBasedTransform : uint64
	{
		/** No origin: a parent chain, or nothing. */
		No,
		/** Entity origins alone: a resimulation plays the followed entity back, or reads the origin where each frame recorded it. */
		EntityOrigin,
		/** An origin that is not an entity, an actor or a socket, is among them: a resimulation has no record of what it follows. */
		ActorOrigin
	};

	/**
	 * The dependency this transform composes over: its transform, the connectors that signal its changes,
	 * a tag telling one dependency from another, and what the dependency makes this transform follow through origins.
	 * An origin that is not an entity answers ActorOrigin.
	 * An entity origin answers EntityOrigin, or ActorOrigin when the entity it follows answers so.
	 * A parent hands down its own answer, and no dependency answers No.
	 * OutDependentTransformComponent is the transform component of the entity this one follows, null when it follows none.
	 */
	void GetDependentInformation(
		FTransform& OutDependentTransform,
		FUpdateConnectorList& OutDependentList,
		FDependentTag* OutDependentTag = nullptr,
		EOriginBasedTransform* OutOriginBased = nullptr,
		const transform_component** OutDependentTransformComponent = nullptr) const;
	void InitializeTransformDependency();
	void UninitializeTransformDependency();
	void UpdateTransforms(float);
	void SetOriginInternal(TInterfaceInstance<origin> NewOrigin);
	/** Rebuilds the derived OriginProxyInternal from OriginInternal, swaps its replication and reevaluates the transform */
	void OnOriginChanged();

	void AddOriginToReplication();
	void RemoveOriginFromReplication();

	void SetLocalTransformRepCondition(bool bAllowReplication);

	enum class EOriginChangedTransformBehavior
	{
		Default,
		PreserveLocalTransform,
		ForceOnTransformUpdate,
	};
	// Whether a reevaluation broadcasts TransformChanged to dependents: a reevaluation that
	// originates new information (gameplay set, origin change, replication, initialization)
	// signals; a heal consuming a signal event skips it - propagation already marked the dependent chain.
	enum class ETransformChangedSignal
	{
		Signal,
		SkipSignal,
	};

	// Originating reevaluation: recomputes and broadcasts per TransformChangedSignal
	void ReevaluateOriginAndUpdateTransform(ETransformChangedSignal TransformChangedSignal,
		EOriginChangedTransformBehavior OriginChangedTransformBehavior = EOriginChangedTransformBehavior::Default);

	// Heal: reevaluates only when FExecutionManager::NeedsUpdate reports a pending update - silently when it
	// consumes a signal event (propagation already marked the dependents), broadcasting when the node lost its
	// signal gating (the signaled-by dependency unregistered, an event the graph never announced)
	void ConditionalReevaluateOriginAndUpdateTransform();

	// Shared core; ConsumedSerial is the signal serial this reevaluation consumes, stored once it completes
	void ReevaluateOriginAndUpdateTransformInternal(ETransformChangedSignal TransformChangedSignal,
		EOriginChangedTransformBehavior OriginChangedTransformBehavior, uint64 ConsumedSerial);

	void RegisterTransformChangedConnector() const;
	void UnregisterTransformChangedConnector();

	void OnTransformUpdated(ETransformChangedSignal TransformChangedSignal = ETransformChangedSignal::Signal);

	ENTITY_API void OnRep_LocalTransformInternal(const FVTransform& PreviousLocalTransform);
	ENTITY_API void OnRep_OriginProxyInternal();

	/**
	 * Server, inside a <predicts> handler: the stamped local transform just written joins the frame's <predicts> payload
	 * (SceneGraph.Predicts.ReplicateTransformAlongPayload), so a client lands it with the vars written beside it.
	 */
	void ReplicateAlongPredictsPayload();
	/**
	 * Client: the world's movement handler when it can judge a transform stamped ServerFrame:
	 * stamps on, a handler, no replay, the component initialized, a frame above 0.
	 * Null otherwise.
	 */
	IReplicatedMovementHandler* ReplicatedMovementHandlerFor(int32 ServerFrame) const;
	/**
	 * LocalTransformInternal holds a value no handler claimed, received by a client or written without the RepNotify
	 * (ApplyWrittenLocalTransform): applied as a replicated value is, the stock path.
	 */
	void ApplyReplicatedLocalTransform();

	mutable FUpdateConnector TransformChangedConnector;
	FUpdateConnector UpdateTransformsConnector;

	FUpdateConnectorList LastDependentTransformUpdateConnectors;
	FDependentTag LastDependentTag;
	/**
	 * What the world's movement handler returned when it last tracked a client <predicts> access of this transform, 0 before any:
	 * a read within a <predicts> call whose accesses get the same id is not reported again (IReplicatedMovementHandler::TrackPredictedState).
	 */
	mutable uint32 PredictedAccessFrameId = 0;
	// Intentionally placed in the alignment hole ahead of the uint64 bitfield run below. Putting them after the run grows transform_component by 16 bytes.
	UE::EPredictsTransformAccessPolicy PredictsTransformReadPolicy:4 = UE::EPredictsTransformAccessPolicy::Default;
	UE::EPredictsTransformAccessPolicy PredictsTransformWritePolicy:4 = UE::EPredictsTransformAccessPolicy::Default;
	// Signal serial of UpdateTransformsConnector consumed by the last ReevaluateOriginAndUpdateTransform;
	// the getters and UpdateTransforms reevaluate only when FExecutionManager::NeedsUpdate reports newer.
	uint64 LastUpdateTransformsSignalSerial:56 = 0;

	uint64 bLastDependentTagSet:1 = false;
	uint64 bReevaluatingTransform:1 = false;
	/** When enabled changes to the local transform variable will no longer be replicated. Clients will instead receive the last netupdated value when they discover the component. */
	uint64 bDisableTransformReplication:1 = false;
	/** Server: the owning entity's Iris server frame stamp was last set to a frame, so a write after stamping is turned off must clear it. */
	uint64 bHasReplicatedServerFrameStamp:1 = false;

	/**
	 * What this transform follows through origins, itself or through what it follows:
	 * its own origin, an ancestor's, or that of an entity an origin follows.
	 * Derived by the reevaluation from the dependency it resolves.
	 * Not replicated: each side derives it from its own dependency.
	 */
	EOriginBasedTransform OriginBasedTransform:2 = EOriginBasedTransform::No;

	/** The client <predicts> policies on transforms: they heal a transform and read the bits the policies judge by, which no caller sees. */
	friend struct UE::FTransformPredictUtils;
	/** A client resimulation's swap of the origin proxy: it reads the one in place, writes another and has the dependency resolved again. */
	friend struct UE::FTransformResimulationUtils;
};

} // verse

namespace UE
{

/**
 * Client resimulation of a transform under an origin, for the prediction system that resimulates it and for no other caller.
 * A resimulated frame gets the origin it followed in place of the one replication left on the transform, and the present gets that one back.
 */
struct FTransformResimulationUtils
{
	/**
	 * Whether a resimulation puts entity origins back, the switch for everything here:
	 * true while SceneGraph.Predicts.OriginTransformRead lets a client <predicts> read through.
	 * False, nothing of an origin is to be recorded or put in place, and a resimulated frame reads the origin as it stands.
	 */
	ENTITY_API static bool ResimulatesEntityOrigins();

	/** The origin proxy TransformComponent composes over, null under a parent or once the proxy is garbage. */
	ENTITY_API static UObject* GetOriginProxy(const verse::transform_component& TransformComponent);

	/**
	 * Puts OriginProxy in place as the origin proxy TransformComponent composes over, null for none.
	 * The transform reads its dependency again before the call returns, with its local transform kept.
	 * Neither the origin a caller set nor what replicates is touched: on a client, replication alone writes the proxy otherwise.
	 */
	ENTITY_API static void SetOriginProxy(verse::transform_component& TransformComponent, UObject* OriginProxy);
};

} // UE

// SceneGraphAPI is the interface through which we should manipulate entities/components
// to ensure that necessary notifications are issued when called in Editor for any changes we make.
// The interface is safe to use at runtime too (mostly reverts to bare functions), but can result
// in minor performance costs in PIE, where its internal WITH_EDITOR blocks are present.
namespace UE::SceneGraphAPI
{
	/**
	 * Returns the global transform of this entity. In the case the entity does not have a transform_component, 
	 * it will return the parent global transform.
	 * @param Entity querying its global transform.
	 * @return the global transform of this entity
	 */
	ENTITY_API FTransform GetGlobalFTransform(TNotNull<const verse::entity*> Entity);

	/**
	 * Returns where this entity is drawn: its global transform, moved by whatever render-only offset the world's movement handler shows.
	 * The offset is over the entity or over what it follows, parent or origin.
	 * See IReplicatedMovementHandler::GetRenderTransform.
	 * The global transform itself when nothing offsets it.
	 * In the case the entity does not have a transform_component, it will return where the parent is drawn.
	 * A presentation's read, with no <predicts> gate and no tracking: what it returns must not reach simulation code.
	 * Read it again when the transform changed connector is signaled.
	 * See transform_component::SignalRenderTransformChanged, which signals it while an offset moves.
	 * Game thread.
	 * @param Entity querying where it is drawn.
	 * @return the global transform this entity is drawn at
	 */
	ENTITY_API FTransform GetRenderGlobalFTransform(TNotNull<const verse::entity*> Entity);

	/**
	 * Sets the transform on the specify component. The transform is expected to be global,
	 * but this function also updates the LocalTransform. Note, however, that if the
	 * transform component is not present, it will add one to the entity outside a client <predicts> context,
	 * where the SceneGraph.Predicts.TransformAdd policy decides what the write does instead.
	 * 
	 * (handles all the changed events needed for the engine to recognize this change)
	 * 
	 * @param Entity to set the global transform on
	 * @param NewGlobalTransform the new transform value
	 * @param TransformedElements the elements of the transform to set/override
	 * @param bInteractive If true, the Pre/PostEditChange events are marked as interactive, avoiding reinitialization
	 */
	ENTITY_API void SetGlobalFTransform(TNotNull<verse::entity*> Entity, const FTransform& NewGlobalTransform, 
		const ETransformElements TransformedElements = ETransformElements::All, 
		bool bInteractive = false);

	/**
	 * Returns the local transform of this entity. In the case the entity does not have a transform_component, 
	 * it will return the identity transform
	 * @param Entity querying its local transform.
	 * @return the local transform of this entity
	 */
	ENTITY_API FTransform GetLocalFTransform(TNotNull<const verse::entity*> Entity);

	/**
	 * Sets the local transform of this entity which is either relative to its parent or to the origin if it contains a valid value.
	 * A missing transform component is added outside a client <predicts> context,
	 * where the SceneGraph.Predicts.TransformAdd policy decides what the write does instead.
	 * 
	 * (handles all the changed events needed for the engine to recognize this change)
	 * 
	 * @param Entity to set the local transform on
	 * @param NewLocalTransform the new local transform from its parent/origin
	 * @param TransformedElements the elements of the transform to set/override
	 * @param bInteractive If true, the Pre/PostEditChange events are marked as interactive, avoiding reinitialization
	 */
	ENTITY_API void SetLocalFTransform(TNotNull<verse::entity*> Entity, const FTransform& NewLocalTransform,
		const ETransformElements TransformedElements = ETransformElements::All,
		bool bInteractive = false);

	/**
	 * Returns the origin of the entity's transform if it in the case it is different from its parent
	 * @param Entity to get its origin from its transform component if any.
	 * @return the origin to this entity if any
	 */
	ENTITY_API TOptional<TInterfaceInstance<verse::origin>> GetTransformOrigin(TNotNull<const verse::entity*> Entity);

	/**
	 * Sets the transform origin for the specified entity
	 * @param Entity to set the origin on
	 * @param Origin to set for this entity
	 */
	ENTITY_API void SetTransformOrigin(TNotNull<verse::entity*> Entity, TInterfaceInstance<verse::origin> Origin);

	/**
	 * Resets the transform origin for the specified entity and makes it default to its parent.
	 * @param Entity to reset the origin on
	 */
	ENTITY_API void ResetTransformOrigin(TNotNull<verse::entity*> Entity);

	/**
	 * Adds a transform component to an entity if not already there
	 * (handles all the changed events needed for the engine to recognize this change)
	 *
	 * @param Entity to add the transform component to
	 * @param LocalTransform optional parameter to set the local transform for the newly created transform component
	 * @param Origin optional parameter to set the origin for this transform component
	 * @return the new created transform component, in the case it was not possible to add the component (like there is one already), it will return null.
	 */
	ENTITY_API verse::transform_component* AddTransformComponent(TNotNull<verse::entity*> Entity, const FTransform* LocalTransform = nullptr, TOptional<TInterfaceInstance<verse::origin>> Origin = TOptional<TInterfaceInstance<verse::origin>>());

	/**
	 * Set the transform on the specify component. The transform is expected to be global,
	 * but this function also updates the LocalTransform. Note, however, that if the
	 * transform component is not initialized, it will be unaware of any owner transform, so
	 * the passed in transform will effectively be treated as the relative transform to keep.
	 * 
	 * (handles all the changed events needed for the engine to recognize this change)
	 * 
	 * @param TransformComp to set the transform on
	 * @param NewGlobalTransform the new transform value
	 * @param TransformedElements the elements of the transform to set/overrides
	 * @param bInteractive If true, the Pre/PostEditChange events are marked as interactive, avoiding reinitialization
	 */
	ENTITY_API void SetGlobalTransformOnComponent(TNotNull<verse::transform_component*> TransformComp, const FTransform& NewGlobalTransform,
		const ETransformElements TransformedElements = ETransformElements::All, 
		bool bInteractive = false);

	/**
	 * Set the transform on the specify component. The transform is expected to be global,
	 * and this function DOESN'T updates the LocalTransform. Note, however, that if the
	 * transform component is not initialized, it will be unaware of any owner transform, so
	 * the passed in transform will effectively be treated as the relative transform to keep.
	 *
	 * (handles all the changed events needed for the engine to recognize this change)
	 *
	 * @param TransformComp to set the transform on
	 * @param NewGlobalTransform the new transform value
	 * @param TransformedElements the elements of the transform to set/overrides
	 */
	ENTITY_API void SetGlobalTransformOnComponentDirect(TNotNull<verse::transform_component*> TransformComp, const FTransform& NewGlobalTransform);

	/**
	 * Set the local transform on the specify component. The transform is relative to entity owning the entity components belongs to.
	 * 
	 * (handles all the changed events needed for the engine to recognize this change)
	 * 
	 * @param TransformComp to set the transform on
	 * @param NewLocalTransform the new initial offset value
	 * @param TransformedElements the elements of the transform to set/overrides
	 * @param bInteractive If true, the Pre/PostEditChange events are marked as interactive, avoiding reinitialization
	 */
	ENTITY_API void SetLocalTransformOnComponent(TNotNull<verse::transform_component*> TransformComp, const FTransform& NewLocalTransform,
		const ETransformElements TransformedElements = ETransformElements::All,
		bool bInteractive = false);

#if WITH_EDITOR
	/**
	 * Fires the PreEditChange/PostEditChangeChainProperty pair for a transform_component's local transform,
	 *  despite the transform not changing. This can be used after an interactive change (which avoids entity
	 *  reinitialization) to do the appropriate reinitialization at the end.
	 */
	ENTITY_API void NotifyTransformEditComplete(TNotNull<verse::transform_component*> TransformComp);
#endif // WITH_EDITOR

	/**
	 * Sets the origin on the specified transform component.
	 * 
	 * (handles all the changed events needed for the engine to recognize this change)
	 * 
	 * @param TransformComp to set the transform on
	 * @param NewOrigin of the transform component
	 */
	ENTITY_API void SetOriginOnTransformComponent(TNotNull<verse::transform_component*> TransformComp, TInterfaceInstance<verse::origin> NewOrigin);


	/**
	 * Finds the relevant transform_component for specified entity, If the entity does not have one, it will find the first parent that has one.
	 * @param Entity we are looking for its relevant transform component.
	 * @return a transform component relevant for this entity, otherwise it returns null
	 */
	ENTITY_API const verse::transform_component* GetRelevantTransformComponent(TNotNull<const verse::entity*> Entity);
	
}

/**
 * Native BPVM implementations of /Verse.org/SceneGraph entity transform extension methods,
 * registered with VerseNative.
 * Struct operands must be passed by value: P_GET_STRUCT_REF returns a stale address for an operand that is an inline call.
 */
UCLASS()
class UEntityTransformIntrinsics : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION() static ENTITY_API FVTransform GetGlobalTransform(UObject* Entity);
	UFUNCTION() static ENTITY_API void SetGlobalTransform(UObject* Entity, FVTransform NewGlobalTransform);
};
