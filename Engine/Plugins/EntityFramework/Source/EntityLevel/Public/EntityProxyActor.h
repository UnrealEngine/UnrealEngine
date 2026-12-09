// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "Entity.h"
#include "UpdateConnector.h"
#include "Components/PrimitiveComponent.h"

#include "EntityProxyActor.generated.h"

#define UE_API ENTITYLEVEL_API

namespace verse
{
	class transform_component;
}

class ALevelEntity;

#if WITH_EDITOR
namespace UE::SceneGraph
{
	/**
	 * Function to determine whether legacy proxy actors are used for entities.
	 * Also a warning to developers that AEntityProxyActor is not the preferred approach.
	 * Alternative approaches:
	 * - Use typed agnostic APIs such as TEDS (preferred) or TEv1 (not-preferred)
	 * - Use verse::entity. Do note that this should only be acceptable for bespoke code.  Prevents reuse
	 *   for other object types such as InstanceStaticMeshComponent instances, AActors, UPrimitiveComponents, etc.
	 */
	bool ENTITYLEVEL_API AreEntityProxyActorsEnabled();

	DECLARE_MULTICAST_DELEGATE(FOnEntityProxyActorsToggled);

	/**
	 * Fired when the cvar controlling legacy proxy actor usage is toggled. Can be used to reset systems from other
	 * modules (e.g. clear prefab editor selection if a user needs to flip the cvar).
	 */
	ENTITYLEVEL_API FOnEntityProxyActorsToggled& OnEntityProxyActorsToggled();
}
#endif

UCLASS(MinimalAPI, collapsecategories, hidden, hidecategories = (Transform, Rendering, Tags, Activation, Cooking, Physics, LOD, AssetUserData, Collision))
class UEntitySceneComponent
	// We actually inherit from UPrimitiveComponent instead of USceneComponent because in some cases, we query
	// only the primitive components of an actor (e.g. see FActorElementEditorViewportInteractionCustomization::GetFocusBounds)
	// and inheriting from UPrimitiveComponent gives us a chance to hook into those queries.
	: public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UE_API virtual bool AttachToComponent(USceneComponent* InParent, const FAttachmentTransformRules& AttachmentRules, FName InSocketName = NAME_None) override;
	UE_API virtual void DetachFromComponent(const FDetachmentTransformRules& DetachmentRules) override;
	UE_API virtual void UpdateBounds() override;

protected:
	UE_API virtual void OnRegister() override;
	UE_API virtual void OnUnregister() override;
	UE_API virtual void OnAttachmentChanged() override;

	UE_API virtual void OnActorEnableCollisionChanged() override;

	UE_API verse::entity* GetEntity();

	UPROPERTY()
	TObjectPtr<ALevelEntity> LevelEntity;

	UPROPERTY()
	bool bIgnoreAttachmentUponPaste;

	bool bIgnoreTemporaryAttachmentChangesForActorCopyAndPaste;
};

UCLASS(MinimalAPI, Transient, collapsecategories, hidecategories = (Rendering, Replication, Collision, Input, HLOD, Actor, LOD, Cooking, WorldPartition, Networking, Physics, Transform, DataLayers))
class AEntityProxyActor : public AActor
{
	GENERATED_BODY()

public:
	UE_API AEntityProxyActor(const FObjectInitializer& ObjectInitializer);

	UE_API virtual void PostActorCreated() override;
	UE_API virtual void BeginDestroy() override;
	UE_API virtual void Destroyed() override;
	UE_API virtual void Serialize(FArchive& Ar) override;
	UE_API virtual void PreRegisterAllComponents() override;
	UE_API virtual void UnregisterAllComponents(bool bForReregister) override;

	// This gets automatically called on subsequent tick when the underlying entity changes its transform, but
	// can be explicitly called to update the transform immediately. The parameter is not used (it just exists
	// for binding to the transform connector)
	UE_API void UpdateTransformFromEntity(float);

#if WITH_EDITOR
public:
	// Special code to handle duplication of the entity
	UE_API void PrepareEntityDuplication();
	UE_API void ApplyEntityDuplication();
	UE_API virtual bool GetReferencedContentObjects(TArray<UObject*>& Objects) const override;
	UE_API virtual bool IsHiddenEd() const override;
	UE_API virtual void SetIsTemporarilyHiddenInEditor(bool bIsHidden) override;
	UE_API virtual bool IsUserManaged() const override;

protected:
	UE_API virtual UPackage* GetSceneOutlinerItemPackage() const override;
	UE_API virtual UPackage* GetSceneOutlinerTopParentPackage() const override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PostDuplicate(EDuplicateMode::Type DuplicateMode) override;
	UE_API virtual void PostEditUndo() override;
	/** Returns true if this actor is allowed to be attached to the given actor */
	UE_API virtual bool EditorCanAttachTo(const AActor* InParent, FText& OutReason) const override;
	/** Returns true if this actor is allowed to be attached from the given actor */
	UE_API virtual bool EditorCanAttachFrom(const AActor* InChild, FText& OutReason) const override;
	UE_API virtual bool EditorCanDetachFrom(const AActor* InParent, FText& OutReason) const override;
	/** Called before editor copy, true allow export */
	UE_API virtual bool ShouldExport() override;

#endif // WITH_EDITOR

protected:
	UE_API void TransformUpdated(USceneComponent* InRootComponent, EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport);

	// Allows us to debounce updates from the entity (i.e. to avoid trying to update it back accidentally)
	bool bUpdatingFromEntity = false;

	UE_API void SetTransformFromEntitySkipChildrenUpdate(const FTransform& NewTransform);

public:
	// AActor
	UE_API virtual void PushSelectionToProxies() override;
#if WITH_EDITOR
	UE_API virtual void PushLevelInstanceEditingStateToProxies(bool bInEditingState) override;
#endif

	UE_API TObjectPtr<verse::entity> GetEntity() const;
	UE_API void SetupProxyActor(TNotNull<verse::entity*> InEntity, TSet<TObjectPtr<UObject>>& OwnedObjects);
	UE_API void SyncProxyActor(TNotNull<verse::entity*> InEntity, TSet<TObjectPtr<UObject>>& OwnedObjects);
	UE_API void ResetProxyActor();
	UE_API void SyncEntityName();

	UPROPERTY(EditAnywhere, Category = "NoCategory", meta = (EditInline))
	TObjectPtr<UObject> Entity;

	// Member just to know if the entity was changed
	TObjectPtr<UObject> CacheEntity;

	UPROPERTY()
	TObjectPtr<ALevelEntity> LevelEntity;

	// This should really be TObjectPtr<verse::transform_component>, but we don't support namespaces
	// for UObject properties
	UPROPERTY()
	TObjectPtr<UObject> TransformComponent; // verse::transform_component

	FUpdateConnector UpdateActorTransformConnector;

	// This is only used during duplication to embed the entity inside this proxy.
	UPROPERTY(Instanced)
	TObjectPtr<UObject> DuplicatedEntity;

private:
	/**
	 * Special case to get the UWorld associated with the rootmost parent's Outer.
	 * This is needed for PIE checks during initialization but shouldn't otherwise 
	 * be relied upon.
	 * 
	 * DO NOT EXPORT THIS SYMBOL. WE WANT TO KEEP USAGE OF THIS HACK ISOLATED.  */
	UWorld* GetEntityWorldOrOuterWorldInternal() const;
};

UCLASS(MinimalAPI, Transient, collapsecategories, hidden, hidecategories = (Tags, Activation, Cooking, AssetUserData, Collision))
class UEntityProxyActorComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API void SetupProxyComponent(TNotNull<verse::entity*> InEntity, TNotNull<verse::component*> InEntityComponent);
	UE_API void SyncProxyComponent();
	UE_API void ResetProxyComponent();
	UE_API virtual void PostRename(UObject * OldOuter, const FName OldName) override;
	UE_API virtual void DestroyComponent(bool bPromoteChildren = false) override;

public:
	inline TObjectPtr<verse::entity>& GetEntity() const
	{
		// Hack until the UHT support verse objects
		CastChecked<verse::entity>(Entity, ECastCheckedType::NullAllowed);
		return (TObjectPtr<verse::entity>&)Entity;
	}

	inline TObjectPtr<verse::component>& GetEntityComponent() const
	{
		// Hack until the UHT support verse objects
		CastChecked<verse::component>(EntityComponent, ECastCheckedType::NullAllowed);
		return (TObjectPtr<verse::component>&)EntityComponent;
	}

	UPROPERTY()
	TObjectPtr<UObject> Entity;

	UPROPERTY(EditInstanceOnly, Category = "NoCategory", meta = (EditInline))
	TObjectPtr<UObject> EntityComponent;
};

#undef UE_API
