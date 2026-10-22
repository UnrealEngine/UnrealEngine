// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityTypes.h"
#include "Net/Core/PushModel/PushModelMacros.h"
#include "Templates/SubclassOf.h"
#include "TickEvents.h"
#include "UObject/SoftObjectPtr.h"
#include "VerseTask.h"
#include "VerseType.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#include "SceneGraph.scene_event.gen.h"
#include "SceneGraph.component.gen.h"

#include "Component.generated.h"

struct FComponentAutomationAccess;
struct FComponentEditorAccess;
struct FComponentInitializerAccess;
struct FComponentNetworkAccess;
struct FOverriddenPropertySet;

class ALevelEntity;
class FPackageStructuredMetadataContext;
class ASimulationEntity;
class UNetComponentFactory;

namespace UE::SceneGraphAPI
{
	struct FScopedEntityReferenceCleanup;
}

namespace verse
{
	class replication_component;
}

#if WITH_EDITOR
class ITransactionObjectAnnotation;
#endif

#define TRACK_SUPER_IS_CALLED DO_ENSURE

/**
 * Temporary base class to declare serializable member variables that are not yet possible to declare in verse or implement native UObject interfaces
 */
UCLASS(MinimalAPI, Abstract)
class UBaseComponent : public UBaseVerseSubobject
{
	GENERATED_BODY()
	REPLICATED_BASE_CLASS(UBaseComponent)
};

namespace verse {

class diagnostic;
class entity;

/**
 * component is meant to be composable piece of code that can be added to any entity to provide functionality
 *
 * Order of notifications on the component
 *	1. OnInitialized
 *	2. OnAddedToScene
 *	3. OnBeginSimulation
 *	4. OnEndSimulation
 *	5. OnRemovingFromScene
 *	6. OnUninitializing
 */
class component : public UBaseComponent
{
	COMPONENT_DEF()

/*************************
* VERSE API
**************************/

public:

	ENTITY_API virtual void BeginDestroy() override;

	/** Removes the component from the entity.
	  * Removed components are removed from the scene and can only be added back to the same entity.
	  * Flows through `OnEndSimulation`-> `OnRemovingFromScene`-> `OnUninitializing`.
	**/
	ENTITY_API void RemoveFromEntity();

	ENTITY_API TNonNullPtr<verse::tick_events> GetTickEvents(Eaccessor) const;

	/** Succeeds if the component is currently initialized with its parent entity.
          * After `OnInitialized` is called this call succeeds.
          * After `OnUninitializing` is called this call fails.
	**/
	ENTITY_API TOptional<EVerseTrue> IsInitialized() const;

	/** Succeeds if the component is currently in the scene.
	  * After `OnAddedToScene` is called this call succeeds.
	  * After `OnRemovingFromScene` is called this call fails.
	**/
	ENTITY_API TOptional<EVerseTrue> IsInScene() const;

	/** Succeeds if the component is currently simulating.
	  * After `OnBeginSimulation` is called this call succeeds.
	  * After `OnEndSimulation` is called this call fails.
	**/
	ENTITY_API TOptional<EVerseTrue> IsSimulating() const;

	ENTITY_API bool SendDown(TInterfaceInstance<verse::scene_event> SceneEvent);

	/** The parent entity of this component.
	  * Components must have a parent entity pointer provided when being constructed.
          * Components cannot be moved between parents.
	**/
	TVal<TNonNullPtr<entity>> Entity{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

protected:

	// Public-customizable lifetime callbacks. Called only on the Server (authority)

	/** The component is being initialized, called when it is added to an entity */
	ENTITY_API virtual void OnInitialized();
	/** The component is being uninitialized, called when it is about to be removed from an entity */
	ENTITY_API virtual void OnUninitializing();

	/** Notification called then the component owner entity was added to a world */
	ENTITY_API virtual void OnAddedToScene();
	/** Notification called when the component owner entity is about to be removed from world */
	ENTITY_API virtual void OnRemovingFromScene();

	/** Notification called when the game simulation has started */
	ENTITY_API virtual void OnBeginSimulation();
	/** Notification called when the game simulation has ended */
	ENTITY_API virtual void OnEndSimulation();

	// Epic-internal customizable lifetime callbacks. Called on both Server and Client

	/** The component is being initialized and added to an entity. On a client the entity won't have received all replicated data yet. */
	ENTITY_API virtual void OnInitializedInternal();
	ENTITY_API virtual void OnUninitializingInternal();

	/** The component's owner entity is added to a world */
	ENTITY_API virtual void OnAddedToSceneInternal();
	ENTITY_API virtual void OnRemovingFromSceneInternal();

	/** The component is simulating gameplay. On clients this means the entity is replicated (except for loaded entities) */
	ENTITY_API virtual void OnBeginSimulationInternal();
	ENTITY_API virtual void OnEndSimulationInternal();

	ENTITY_API const UWorldExecutionSubsystem* GetExecutionSubsystem() const;

private:
	ENTITY_API void SetTickEvents(Eaccessor, TNonNullPtr<verse::tick_events> NewTickEvents);
	FVerseTask OnSimulateTask;

	static bool CanRunUserCode(const UWorld* World);

/*************************
* C++ Only APIs
**************************/
public:
	ENTITY_API component();

	/**
	 * Earliest hook on the client where this component's <predicts> sub-objects are
	 * registered. Override to subscribe ClientAddPredictsFuncRegistrationListener to them.
	 */
	ENTITY_API virtual void OnPredictsClientSetObjectID();

	inline entity* GetEntity() const
	{
		return Entity.Get().IsInitialized() ? (entity*)Entity : nullptr;
	}
	inline TNotNull<entity*> GetEntityChecked() const
	{
		return Entity;
	}

	ENTITY_API virtual UWorld* GetWorld() const override;
	inline TNotNull<UWorld*> GetWorldChecked() const
	{
		UWorld* WorldPtr = GetWorld();
		checkf(WorldPtr, TEXT("The caller is expecting the entity to be added to a valid world"));
		return WorldPtr;
	}

	/** Returns true if the component is added to an entity. This can be true even if the component isn't initialized yet. */
	ENTITY_API bool IsInEntity() const;

	/**
	 * The UFunction name that component.OnReceive is exposed under, for use with FindFunctionByName,
	 * or NAME_None if it could not be resolved. Resolved once and cached.
	 */
	ENTITY_API static FName GetOnReceiveFunctionName();

	/**
	 * Checks if the OnReceive for the provided ComponentClass is runnable. True for native implementations
	 * (they execute no Verse bytecode), Epic-scope Verse, and <predicts> overrides. Will also return true
	 * if no valid OnReceive function is found on the provided class. Game thread only. */
	ENTITY_API static bool IsOnReceiveClientRunnable(TNotNull<UClass*> ComponentClass);

	/** Whether this context requires IsOnReceiveClientRunnable to be consulted at all. */
	ENTITY_API static bool ShouldSkipUserOnReceive();

	/** Can this component support any form of replication? */
	ENTITY_API virtual bool IsSupportedForNetworking() const override;

	/** Default replication condition, only relevant if IsSupportedForNetworking = true. Use COND_Never to disable default replication. */
	ENTITY_API virtual ELifetimeCondition GetReplicationCondition() const;

#if WITH_EDITOR
	ENTITY_API virtual void OnEditorDestroy();
#endif
			
	ENTITY_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	/** Methods that are uniquely identifying the components as there can only be one in the component list. */
	ENTITY_API TSubclassOf<component> GetComponentKeyType() const;
	ENTITY_API static TSubclassOf<component> GetComponentKeyType(const TSubclassOf<component>& ComponentClass);

protected:

	//TODO: No longer needed should be deprecated
	ENTITY_API bool HasReplicatedProperties() const;
#if WITH_EDITOR
	ENTITY_API virtual void OnTearDownForReInstantiation(TNotNull<UWorld*> InWorld);
#endif // WITH_EDITOR

#if WITH_EDITOR
public:
	ENTITY_API virtual void PreEditChange(FEditPropertyChain& PropertyChainAboutToChange) override;
	ENTITY_API virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
	ENTITY_API virtual bool IsCapturingAsRootObjectForTransaction() const override;
	ENTITY_API virtual void PreEditUndo() override;
	ENTITY_API virtual void PostEditUndo() override;

	// Captures/restores the owning TEDS Field row's access state across undo
	ENTITY_API virtual TSharedPtr<ITransactionObjectAnnotation> FactoryTransactionAnnotation(const ETransactionAnnotationCreationMode InCreationMode) const override;
	ENTITY_API virtual void PostEditUndo(TSharedPtr<ITransactionObjectAnnotation> TransactionAnnotation) override;
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
public:
	/**
	 * Called from the owning entity's GetPackageStructuredMetadata while the package is saved in the editor. Add plain structs that
	 * describe this component to the entity's package structured metadata, so the entity can be represented (for example rendered)
	 * without loading the package. Entries are keyed by the entity, not by the component, and the entity may add each struct type
	 * once: components must not add the same struct type (one component per final_super type keeps them apart). The default adds nothing.
	 * @see UObject::GetPackageStructuredMetadata
	 */
	ENTITY_API virtual void GetEntityPackageStructuredMetadata(FPackageStructuredMetadataContext& Context) const;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
public:
	// Hide this component in editor
	virtual void SetHiddenInEditor(bool bHidden) { }
	virtual void SetRenderAsSelected(bool bSelected) { }

	/** Subscribes the IsOnReceiveClientRunnable cache to class reinstantiation. Editor only. */
	static void RegisterClassHandlers();
	static void UnregisterClassHandlers();

	static FDelegateHandle ObjectsReInstantiatedHandle;
#endif

private:
	friend class UFortSimulationLifetimeComponent; // @TODO (fredrik.lindh): Remove this after fixing replication.
	friend ALevelEntity; // Temporary until the World handles the Entities
	friend ASimulationEntity; // Temporary until the World handles the Entities
	friend entity;
	friend FComponentAutomationAccess;
	friend FComponentEditorAccess;
	friend FComponentInitializerAccess;

	/**
	 * Notify this component is being initialized
	 * @param Owner the owner entity of this component
	 * @return false if this component is not allowed to run a client context
	 */
	ENTITY_API bool NotifyInitialized(TNotNull<entity*> Owner);
	/** Notify this component is being uninitialized */
	ENTITY_API void NotifyUninitializing();

	/** Notify this component that the owner entity is being added to world */
	ENTITY_API void NotifyAddedToScene(TNotNull<UWorld*> World);
	/** Notify this component that the owner entity is being removed to world */
	ENTITY_API void NotifyRemovingFromScene(TNotNull<UWorld*> World);

	/** Notify this component that the game has started */
	ENTITY_API void NotifyBeginSimulation();
	/** Notify this component that the game has ended */
	ENTITY_API void NotifyEndSimulation();

#if WITH_EDITOR
	/** Notify that this component has been created */
	ENTITY_API void NotifyEditorCreated();
	/** Notify this component that it is about to be destroyed */
	ENTITY_API void NotifyEditorDestroy(UE::SceneGraphAPI::FScopedEntityReferenceCleanup& ReferenceCleanup);

	/** Tears down the component as it is about to be re-instantiated */
	ENTITY_API void TearDownForReInstantiation(TNotNull<UWorld*> InWorld);
#endif

	/** Needed to fix up references to verse assets */
	ENTITY_API virtual void PostLoadSubobjects(FObjectInstancingGraph* OuterInstanceGraph) override;

	ENTITY_API void InitializeEntityPropertyInternal(TNotNull<entity*> InEntity);

	/**
	 * Special case to get the UWorld associated with the rootmost parent's Outer.
	 * This is needed for PIE checks during initialization but shouldn't otherwise 
	 * be relied upon.
	 * 
	 * DO NOT EXPORT THIS SYMBOL. WE WANT TO KEEP USAGE OF THIS HACK ISOLATED.  */
	UWorld* GetWorldOrOuterWorldInternal() const;

	// diagnosable implementation.
	ENTITY_API TNonNullPtr<verse::diagnostic> GetDiagnostic();

private:
	friend FComponentNetworkAccess;
	
	/** *Client-only* Called when the component is attached by the replication system. This happens BEFORE we apply the initial replicated-data */
	ENTITY_API void OnNetAttach();
	/** *Client-only* Called when the component is no-longer attached to the replication system. This means it will no longer receive replicated data from the authority. Stable components may get re-attached and get re-netinitialized later. */
	ENTITY_API void OnNetDetach();

private:

	EEntityNotificationState NotificationState = EEntityNotificationState::Created;

	/** *Client-only* Set to true while the component is replicated and receiving data from the authority */
	bool bIsNetRelevant:1 = false;
#if TRACK_SUPER_IS_CALLED
	bool bSuperCalled:1 = false;
#endif// TRACK_SUPER_IS_CALLED
};

namespace SceneGraph
{
	/**
	 * Helper function to aide in initializing the Entity pointer for components during component field construction inside a verse class
	 * @return The Self Entity for initializing the component
	 */
	ENTITY_API TNonNullPtr<entity> GetSelfEntityForComponentInitialization();


} // SceneGraph

} // verse

#if WITH_AUTOMATION_WORKER
struct FComponentAutomationAccess
{
	inline static EEntityNotificationState GetNotificationState(TNotNull<const verse::component*> Comp)
	{
		return Comp->NotificationState;
	}
};
#endif // WITH_AUTOMATION_WORKER

#if WITH_EDITOR
struct FComponentEditorAccess
{
	inline static void EditorDestroy(TNotNull<verse::component*> Comp, UE::SceneGraphAPI::FScopedEntityReferenceCleanup& ReferenceCleanup)
	{
		if (ensureMsgf(!Comp->HasAnyFlags(RF_MirroredGarbage), TEXT("Component is already destroyed, we should not need to notify the destruction again")))
		{
			Comp->NotifyEditorDestroy(ReferenceCleanup);
		}
	}
};
#endif // WITH_EDITOR

struct FComponentInitializerAccess
{
	inline static void InitializeEntityProperty(TNotNull<verse::component*> Comp, TNotNull<verse::entity*> Entity)
	{
		Comp->InitializeEntityPropertyInternal(Entity);
	}
};

/** Gives replication classes access to some private entity functions */
struct FComponentNetworkAccess
{
private:
	friend verse::replication_component;
	friend UNetComponentFactory;	

	static void OnNetAttach(verse::component* Component)
	{
		Component->OnNetAttach();
	}

	static void OnNetDetach(verse::component* Component)
	{
		Component->OnNetDetach();
	}

	/** *Client-only* Returns true when the component is replicated and receiving data from the authority */
	static bool IsNetRelevant(verse::component* Component)
	{
		return Component->bIsNetRelevant;
	}
};