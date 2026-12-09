// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityProxyActor.h"

#include "Algo/RemoveIf.h"
#include "ExecutionManager.h"
#include "SceneGraphUtil.h"
#include "MeshEntityComponent.h"
#include "RigidBodyComponent.h"
#include "ParticleSystemEntityComponent.h"
#include "LevelEntity.h"
#include "LevelUtils.h"
#include "LightEntityComponent.h"
#include "SimulationEntity.h"
#include "Templates/UnrealTemplate.h" // TGuardValue
#include "SoundComponent.h"
#include "ParticleSystemEntityComponent.h"
#include "TransformEntityComponent.h"
#include "UObject/OverridableManager.h"
#include "EntityPrefab.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/UObjectArchetypeHelper.h"
#include "VerseVM/VVMNames.h"

#if WITH_EDITOR
#include "CoreGlobals.h" // GIsTransacting
#include "DataStorage/Features.h"
#include "Editor.h" // GEditor
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UObjectIterator.h"
#endif

#if WITH_EDITORONLY_DATA
#include "UObject/InstanceDataObjectUtils.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityProxyActor)
#define LOCTEXT_NAMESPACE "EntityProxyActor"

#if WITH_EDITOR
namespace UE::SceneGraph
{
namespace Private
{
	constexpr bool bProxyActorsEnabledDefault = false;

	// Called when SceneGraph.EntityProxyActors.Enabled is toggled
	void OnProxyActorsEnabledChanged(IConsoleVariable* InVariable)
	{
		const bool bNowEnabled = InVariable->GetBool();

		// The cvar callback fires on every Set, even when the value is unchanged. Only react to a genuine
		//  transition.
		static bool bWasEnabled = bProxyActorsEnabledDefault;
		if (bNowEnabled != bWasEnabled)
		{
			bWasEnabled = bNowEnabled;

			if (GEditor)
			{
				GEditor->SelectNone(/*bNoteSelectionChange*/true, /*bDeselectBSPSurfs*/true);
			}

			// Let other modules (e.g. the prefab editor, which owns its own selection set) clear their selection too.
			OnEntityProxyActorsToggled().Broadcast();
		}

		for (TObjectIterator<ALevelEntity> It; It; ++It)
		{
			ALevelEntity* LevelEntity = *It;
			if (!IsValid(LevelEntity))
			{
				continue;
			}

			UWorld* World = LevelEntity->GetWorld();
			if (!World || World->bIsTearingDown)
			{
				continue;
			}

			if (bNowEnabled)
			{
				LevelEntity->SyncEntityProxies();
			}
			else // if now disabled
			{
				LevelEntity->RemoveAllProxies();
			}
		}//end for each level
	}

	bool bProxyActorsEnabled = bProxyActorsEnabledDefault;
	static FAutoConsoleVariableRef CVarProxyActorsEnabled(
		TEXT("SceneGraph.EntityProxyActors.Enabled"),
		bProxyActorsEnabled,
		TEXT("When disabled, entity proxy actors are not used. Safe to toggle while editor is "
			"running (will destroy/recreate proxies as necessary)."),
		FConsoleVariableDelegate::CreateStatic(&UE::SceneGraph::Private::OnProxyActorsEnabledChanged));
}//end UE::SceneGraph::Private

bool AreEntityProxyActorsEnabled()
{
	return UE::SceneGraph::Private::bProxyActorsEnabled;
}

FOnEntityProxyActorsToggled& OnEntityProxyActorsToggled()
{
	static FOnEntityProxyActorsToggled Delegate;
	return Delegate;
}

}//end UE::SceneGraph
#endif // WITH_EDITOR

struct FArchiveClearTransientFlag : public FArchiveUObject
{
	/**
	 * Constructor, performing serialization of root object.
	 */
	FArchiveClearTransientFlag(UObject* InRootObject)
	{
		ArIsObjectReferenceCollector = true;
		RootObject = InRootObject;
		RootObject->Serialize(*this);
	}

private:
	/** Src/ root object to serialize. */
	UObject* RootObject;

	/** Set of objects ex and implicitly referenced by root based on criteria in << operator. */
	TSet<UObject*> ReferencedObjects;

	// The serialize operator is private as we don't support changing RootObject. */
	FArchive& operator<<(UObject*& Object) override
	{
		if (Object != NULL)
		{
			bool bIsAlreadyInSet = false;
			ReferencedObjects.Add(Object, &bIsAlreadyInSet);
			if (!bIsAlreadyInSet)
			{
				// Recurse if we're or in the root object.
				if (Object == RootObject || Object->IsIn(RootObject))
				{
					Object->ClearFlags(RF_Transient);
					// Serialize object. We don't want to use the << operator here as it would call 
					// this function again instead of serializing members.
					Object->Serialize(*this);
				}
			}
		}
		return *this;
	}
};

void UEntitySceneComponent::OnRegister()
{
	Super::OnRegister();

	if (!IsTemplate())
	{
		ULevel* Level = GetComponentLevel();
		check(Level);
		LevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(Level);
	}
}

void UEntitySceneComponent::OnUnregister()
{
	Super::OnUnregister();

	LevelEntity = nullptr;
}

bool UEntitySceneComponent::AttachToComponent(USceneComponent* InParent, const FAttachmentTransformRules& AttachmentRules, FName InSocketName)
{
	bool bResult = false;
	if (bIgnoreTemporaryAttachmentChangesForActorCopyAndPaste || !bIgnoreAttachmentUponPaste)
	{
		bResult = Super::AttachToComponent(InParent, AttachmentRules, InSocketName);
	}

	bIgnoreAttachmentUponPaste = false;
	bIgnoreTemporaryAttachmentChangesForActorCopyAndPaste = false;

	return bResult;
}

void UEntitySceneComponent::DetachFromComponent(const FDetachmentTransformRules& DetachmentRules)
{
	if (USceneComponent* ParentSceneComponent = GetAttachParent())
	{
		if (!DetachmentRules.bCallModify)
		{
			check(!bIgnoreAttachmentUponPaste && !bIgnoreTemporaryAttachmentChangesForActorCopyAndPaste);
			bIgnoreAttachmentUponPaste = true;
			bIgnoreTemporaryAttachmentChangesForActorCopyAndPaste = true;
		}
	}

	Super::DetachFromComponent(DetachmentRules);
}

void UEntitySceneComponent::UpdateBounds()
{
	if (verse::entity* Entity = GetEntity())
	{
		FBoxSphereBounds EntityBounds;
		if (UE::SceneGraphUtil::GetEntityBounds(Entity, EntityBounds))
		{
			Bounds = EntityBounds;
		}
	}
}

void UEntitySceneComponent::OnAttachmentChanged()
{
	Super::OnAttachmentChanged();

	if (bIgnoreTemporaryAttachmentChangesForActorCopyAndPaste)
	{
		return;
	}

	if (AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(GetOwner()))
	{
		// There are some potential interaction between OnAttachmentChanged and ALevelEntity::SetEntityParent that
		//  could make us reliant on doing things a particular way in SetEntityParent to avoid breaking. We don't want
		//  such a reliance, so here are the problems and how we address them:
		// Problem 1: OnAttachmentChanged gets called before our component's relative/absolute transforms are updated,
		//  so the absolute transform does not currently agree with the relative transform given the new attachment.
		//  This can cause the component to silently ignore a SetWorldTransform call if the new relative transform
		//  happens to match the old one. This can cause us to incorrectly set child relative transforms if SetEntityParent
		//  starts with a reparenting, as the attempt to move this component is ignored, but attempts to move children
		//  succeed.
		// Problem 2: SetEntityParent uses both SceneGraphAPI::CreateEntity and SceneGraphAPI::SetTransformOnComponent.
		//  These use different notification mechanisms for the actor proxy, the former being immediate (SyncActorProxy via
		//  ALevelEntity), and the latter being deferred (UpdateTransformFromEntity). If they happen in that order, the
		//  actor proxy finds itself temporarily incorrect about its intended absolute transform, and the relative transform
		//  update that follows OnAttachmentChanged() in the scene component operates with incorrect data.
		//
		// We solve Problem 1 by temporarily putting the proxy into a coherent state by adjusting its relative transform.
		// We solve Problem 2 by doing a direct update to our transform from the entity after calling SetEntityParent

		FTransform OldRelativeTransform = GetRelativeTransform();
		FTransform NewRelativeTransform = GetAttachParent() ? GetComponentTransform().GetRelativeTransform(GetAttachParent()->GetSocketTransform(GetAttachSocketName()))
			: GetComponentTransform();
		// This is an internal call that doesn't actually update location or trigger any callbacks- it just fixes up the state
		SetRelativeTransform_Direct(NewRelativeTransform);

		verse::entity* Entity = Proxy->GetEntity();

		// Propagate the attachment change to our entity
		if (IsValid(LevelEntity) && Entity)
		{
			verse::entity* NewOwnerEntity = nullptr;
			if (UEntitySceneComponent* ParentRootProxy = Cast<UEntitySceneComponent>(GetAttachParent()))
			{
				if (const AEntityProxyActor* ParentProxy = Cast<AEntityProxyActor>(ParentRootProxy->GetOwner()))
				{
					NewOwnerEntity = ParentProxy->GetEntity();
				}
			}

			if (Entity->GetParentNative() != NewOwnerEntity)
			{
				LevelEntity->SetEntityParent(Entity, NewOwnerEntity);

				// If we are being attached to a valid parent entity, make sure we have the default components all child entities are expected to have
				if(NewOwnerEntity)
				{
					UE::SceneGraphUtil::AddChildEntityComponents(Entity);
				}
			}
		}

		// Make sure our absolute transform is up to date given the entity component
		verse::transform_component* TransformComponent = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
		if (TransformComponent && !TransformComponent->GetGlobalFTransform().Equals(Proxy->GetActorTransform()))
		{
			Proxy->SetActorTransform(TransformComponent->GetGlobalFTransform());
		}

		// Revert relative transform to what it was before. This probably doesn't matter since we usually use KeepWorldTransform 
		// on attachment/detachment, but we do it on the off chance that we ever use KeepRelativeTransform.
		SetRelativeTransform_Direct(OldRelativeTransform);
	}
}

void UEntitySceneComponent::OnActorEnableCollisionChanged()
{
	Super::OnActorEnableCollisionChanged();

	if (AEntityProxyActor* EntityProxyActor = Cast<AEntityProxyActor>(GetOwner()))
	{
		if (TObjectPtr<verse::entity> ProxyEntity = EntityProxyActor->GetEntity(); IsValid(ProxyEntity))
		{
			bool bActorEnableCollision = EntityProxyActor->GetActorEnableCollision();

			FForEachEntityHelper::ForEachEntityAndDescendants(ProxyEntity.Get(), [this, bActorEnableCollision](TNotNull<verse::entity*> InEntity)
			{
				FForEachEntityComponentHelper::ForEachComponent(InEntity, [this, bActorEnableCollision](TNotNull<verse::component*> InComponent)
				{				
					if (verse::mesh_component* Component = Cast<verse::mesh_component>(InComponent); IsValid(Component))
					{
						Component->SetCollidable(Eaccessor{}, bActorEnableCollision);
						Component->SetQueryable(Eaccessor{}, bActorEnableCollision);
					}

					return true;
				});

				return true;
			}, true);
		}
	}
}

verse::entity* UEntitySceneComponent::GetEntity()
{
	if (const AEntityProxyActor* ParentProxyActor = Cast<AEntityProxyActor>(GetOwner()))
	{
		verse::entity* Entity = ParentProxyActor->GetEntity();
		// IsValid() is not enough, we need to also check if the entity has been tagged as unreachable by the GC
		// As in the BeginDestroy we might start trying to communicate to an unreachable entity
		if (IsValid(Entity) && !Entity->IsUnreachable())
		{
			return Entity;
		}
	}
	return nullptr;
}

AEntityProxyActor::AEntityProxyActor(const FObjectInitializer& ObjectInitializer)
{
	RootComponent = CreateDefaultSubobject<UEntitySceneComponent>(TEXT("ProxyRootComponent"));
	// Clearing the transient flag here as it does not work well with undo/redo
	// Anyway the actor is transient so it should never be saved
	RootComponent->ClearFlags(RF_Transient);
}

UWorld* AEntityProxyActor::GetEntityWorldOrOuterWorldInternal() const 
{
	// Check for parent world pointers first. If none are found use
	// the root entities outer to find the parent.
	const verse::entity* TempEntity = GetEntity();
	while (!TempEntity->GetWorld() && TempEntity->GetOuter()->IsA<verse::entity>())
	{
		TempEntity = Cast<verse::entity>(TempEntity->GetOuter());
	}

	if (TempEntity->GetWorld())
	{
		return TempEntity->GetWorld();
	}
	else
	{
		return TempEntity->UObject::GetWorld();
	}
}

void AEntityProxyActor::PostActorCreated()
{
	Super::PostActorCreated();

#if WITH_EDITOR
	ULevel* Level = GetLevel();
	check(Level);
	LevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(Level);

	RootComponent->TransformUpdated.AddUObject(this, &AEntityProxyActor::TransformUpdated);

	// The valkyrie actor details will hide the VK button if the actor is a editor only actor, 
	// So let's set it here as we do not want it for entities
	bIsEditorOnlyActor = true;
#endif // WITH_EDITOR
}

void AEntityProxyActor::BeginDestroy()
{
	Super::BeginDestroy();

	if (UpdateActorTransformConnector.IsConnected())
	{
		if (FExecutionManager* const ExecutionManager = FExecutionManager::TryGet())
		{
			ExecutionManager->Unregister(UpdateActorTransformConnector);
		}
	}
}

void AEntityProxyActor::Destroyed()
{
	Super::Destroyed();

	RootComponent->TransformUpdated.RemoveAll(this);

	if (IsValid(Entity) && LevelEntity)
	{
		LevelEntity->DestroyEntity(GetEntity(), this);
	}
}

void AEntityProxyActor::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

#if WITH_EDITOR
	// Only here for reference replacement and for undo redo
	if (!Ar.IsPersistent())
	{
		Ar << CacheEntity;
	}
#endif // WITH_EDITOR
}

void AEntityProxyActor::PushSelectionToProxies()
{
#if WITH_EDITOR
	/* 
	 * Forward the request to the actual mesh being displayed. This function can be called by the level editor
	 * when the proxy actor is being destroyed - but the entity itself might have been destroyed first
	 * (e.g by the parent being deleted in the same action, if it is an owned entity)
	 */
	if (verse::entity* EntityPtr = GetEntity(); IsValid(EntityPtr))
	{
		UE::SceneGraphUtil::UpdateSelectionRenderData(EntityPtr);
	}
#endif // WITH_EDITOR
	Super::PushSelectionToProxies();
}

#if WITH_EDITOR
void AEntityProxyActor::PushLevelInstanceEditingStateToProxies(bool bInEditingState)
{
	/*
	 * Forward the request to the actual mesh being displayed. 
	 */
	if (IsValid(GetEntity()))
	{
		if (verse::mesh_component* StaticMeshComp = GetEntity()->GetComponentByType<verse::mesh_component>())
		{
			StaticMeshComp->SetLevelInstanceEditingState(bInEditingState);
		}
	}
}
#endif // WITH_EDITOR

void AEntityProxyActor::SetTransformFromEntitySkipChildrenUpdate(const FTransform& EntityTransform)
{
	if (GetActorTransform().Equals(EntityTransform) || bUpdatingFromEntity)
	{
		return;
	}

	// Make sure bUpdatingFromEntity is set to true for the upcoming updates (see its use in TransformUpdated).
	TGuardValue<bool> DebounceGuard(bUpdatingFromEntity, true);

	// Depending on the order in which we get transform updates from entities in a hierarchy, we can
	//  run into problems if we try to update children here, even if we debounce updates for the entire
	//  subtree. Namely suppose we first update a child. This doesn't update the parent, and when the 
	//  parent is updated, we would attempt to update the child again, moving it a second, incorrect time.
	// So, only update this entity (the children will do their own update from their entities). This
	//  is done by temporarily telling them to use absolute transforms. Note that attempting to instead
	//  do this by detaching and later reattaching them is more complicated because that issues transform
	//  calls down the hierarchy as things are detached/attached (in addition to the attachment change events).
	for (TObjectPtr<USceneComponent> Child : RootComponent->GetAttachChildren())
	{
		// Don't touch non-actor-proxy components, like static mesh component
		if (Child && Child->IsA<UEntitySceneComponent>())
		{
			Child->SetUsingAbsoluteLocation(true);
			Child->SetUsingAbsoluteRotation(true);
			Child->SetUsingAbsoluteScale(true);
		}
	}

	SetActorTransform(EntityTransform);

	// Revert children.
	for (TObjectPtr<USceneComponent> Child : RootComponent->GetAttachChildren())
	{
		if (Child && Child->IsA<UEntitySceneComponent>())
		{
			Child->SetUsingAbsoluteLocation(false);
			Child->SetUsingAbsoluteRotation(false);
			Child->SetUsingAbsoluteScale(false);
		}

		// The above calls will not update the relative transform, meaning that the relative transform
		//  will be mismatched with the absolute transform if the parent changed (which it did, because
		//  we changed it). This can cause problems when trying to update it later, because world transform
		//  changes can be ignored if the relative transform is seen as "unchanged". So, force an update to
		//  the relative transform here, but in a way that doesn't trigger any notifications (so we don't
		//  push the temporarily unchanged state to child entities).
		FTransform RelativeTM = Child->GetComponentTransform().GetRelativeTransform(GetActorTransform());
		Child->SetRelativeTransform_Direct(RelativeTM);
	}
}

TObjectPtr<verse::entity> AEntityProxyActor::GetEntity() const
{
	// This happens when pasting an entity, renaming it and then pasting again the same entity.
	// During the past we try to update the bounds but here we have a redirector as UHT does not handle verse classes directly.
	// So since a redirector is a UObject, the paste code thinks it is the right object.
	// This will be fixed during the PostDuplicate which will be called after the import.
	// So for now let's just return null entity.
	if (IsValid(Entity) && Entity.IsA(UObjectRedirector::StaticClass()))
	{
		return TObjectPtr<verse::entity>(nullptr);
	}

	// Hack until the UHT support verse objects
	checkf(!IsValid(Entity) || Entity.IsA(verse::entity::StaticClass()), TEXT("We are assuming this member is always an entity"));
	return (TObjectPtr<verse::entity>&)Entity;
}

void AEntityProxyActor::PreRegisterAllComponents()
{
	Super::PreRegisterAllComponents();

	if (verse::transform_component* TransComp = GetEntity() ? GetEntity()->GetComponentByType<verse::transform_component>() : nullptr)
	{
		if (UpdateActorTransformConnector.IsConnected())
		{
			FExecutionManager::Get().Unregister(UpdateActorTransformConnector);
		}
		TransformComponent = TransComp;

		FUpdateDependencies Deps;
		Deps.RunAfter.Add(TransComp->GetTransformChangedConnector());
		UpdateActorTransformConnector = FExecutionManager::Get().RegisterObject(this, &AEntityProxyActor::UpdateTransformFromEntity, Deps);
	}
}

void AEntityProxyActor::UnregisterAllComponents(bool bForReregister)
{
	Super::UnregisterAllComponents(bForReregister);

	// We don't try to unregister the connector when exiting since the GC could destroy the ExecutionManager first.
	if (UpdateActorTransformConnector.IsConnected() && !IsEngineExitRequested())
	{
		FExecutionManager::Get().Unregister(UpdateActorTransformConnector);
	}
	TransformComponent = nullptr;
}


#if WITH_EDITOR
UPackage* AEntityProxyActor::GetSceneOutlinerItemPackage() const
{
	return Entity ? Entity->GetExternalPackage() : Super::GetSceneOutlinerItemPackage();
}

UPackage* AEntityProxyActor::GetSceneOutlinerTopParentPackage() const
{
	return Entity ? Entity->GetPackage() : Super::GetSceneOutlinerTopParentPackage();
}

void AEntityProxyActor::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		return;
	}
	
	if (const FProperty * ChangedProperty = PropertyChangedEvent.Property)
	{
		if (ChangedProperty->GetFName() == TEXT("ActorLabel"))
		{
			// Special case during a copy&paste where the actor gets renamed but the PostDuplicate didn't run yet to fixup ptr
			// So do not sync entity in that case
			if (Entity == CacheEntity)
			{
				SyncEntityName();
			}
		}	
	}
}

void AEntityProxyActor::PostDuplicate(EDuplicateMode::Type DuplicateMode)
{
	Super::PostDuplicate(DuplicateMode);

	if (UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		ApplyEntityDuplication();
	}
}

void AEntityProxyActor::PrepareEntityDuplication()
{
	if (DuplicatedEntity)
	{
		// Destroy any previously created duplicated entity
		DuplicatedEntity->MarkAsGarbage();
		DuplicatedEntity = nullptr;
	}

	// Embedding a copy of the entity into the proxy, so that the copy actor operation copies it along.
	DuplicatedEntity = StaticDuplicateObject(Entity, this, NAME_None, RF_NoFlags);
	DuplicatedEntity->ClearFlags(RF_ArchetypeObject);
	ForEachObjectWithOuter(DuplicatedEntity, [](UObject* SubObject)
	{
		SubObject->ClearFlags(RF_ArchetypeObject);
	});

	if (FOverridableSerializationLogic::HasCapabilities(FOverridableSerializationLogic::ECapabilities::T3DSerialization))
	{
		UObject* Archetype = Entity->GetArchetype();
		// Temporary fake the archetype of this object, so we output only the overridden values
		FEditorCacheArchetypeManager::Get().CacheArchetype(DuplicatedEntity, Archetype);

		// If the archetype is not a CDO, it is not possible to keep the inheritance chain then just make as if everything was done from scratch for now.
		// @TODO We should go up the Archetype hierarchy until we hit the CDO and cumulate all the overrides.
		if (!Archetype->HasAnyFlags(RF_ClassDefaultObject))
		{
			FOverridableManager::Get().OverrideAllObjectProperties(DuplicatedEntity);
		}
	}
	else
	{
		// Make sure everything is overridden for now so that it will be restored completely
		// PS This is not working until we get the T3D protocol supporting the overridable serialization
		// Instead we will rely temporary on delta serialization and upon loading we will mark the entire object as overridden
		FOverridableManager::Get().OverrideAllObjectProperties(DuplicatedEntity);
	}

	// Save the paste parent to restore upon paste only if it is not the simulation entity,
	// otherwise this will make the simulation entity duplicated during the copying of the PIE World
	// and also during the AdvancedCopy of the CreateProjectFromTemplate
	if (UWorld* World = GetWorld())
	{
		if (verse::entity* EntityPtr = Cast<verse::entity>(Entity))
		{
			if (verse::entity* DuplicateEntityPtr = Cast<verse::entity>(DuplicatedEntity))
			{
				FEntityPasteAccess::ResetRestoreParentForPaste(*DuplicateEntityPtr);
				if (!EntityPtr->GetParentNative() || !EntityPtr->GetParentNative()->IsRootEntity())
				{
					// An entity that is a template indicates that we are copying an entity from the PrefabEditor.
					// In that case, we want to fetch only the path from the parent that is a CDO, so we can apply
					// that relative path in the target PrefabEditor.
					// Otherwise, (i.e., LevelEditor) we fetch the relative path up to the package.
					const UObject* StopOuter = GetPackage();
					if (EntityPtr->IsTemplate())
					{
						StopOuter = EntityPtr;
						while (!StopOuter->HasAnyFlags(RF_ClassDefaultObject))
						{
							StopOuter = StopOuter->GetOuter();
						}
					}

					FEntityPasteAccess::SetRestoreParentForPaste(*DuplicateEntityPtr, EntityPtr->GetParentNative()->GetPathName(StopOuter));
				}
			}
		}
	}
}

void AEntityProxyActor::ApplyEntityDuplication()
{
	checkf(!CacheEntity, TEXT("Assuming the cache entity is null"));

	// Make sure to update LevelEntity in case an actor is pasted in a different map.
	if (LevelEntity == nullptr)
	{
		LevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(GetLevel());
	}

	// During duplicate, if grid snapping is enabled the duplicated proxy will be offset a bit. But since it was still attached to the original entity
	// when that happened, the original entity ends up moving due to TransformUpdated. To revert that, we manually force the original entity to sync
	// to the original proxy by calling TransformUpdated on the original proxy
	// We will later manually offset the duplicated entity after it is assigned to the duplicated proxy
	if (verse::entity* OriginalEntityPtr = Cast<verse::entity>(Entity); IsValid(OriginalEntityPtr))
	{
		if (AEntityProxyActor* OriginalProxyActor = LevelEntity->GetEntityProxyFromEntity(OriginalEntityPtr))
		{
			OriginalProxyActor->TransformUpdated(OriginalProxyActor->RootComponent, EUpdateTransformFlags::None, ETeleportType::None);
		}
	}

	// Try to use the pre duplicated entity if it exists
	if (verse::entity* DuplicatedEntityPtr = Cast<verse::entity>(DuplicatedEntity); IsValid(DuplicatedEntityPtr))
	{
		ResetProxyActor();
		DuplicatedEntity->ClearFlags(RF_Transient);
		ForEachObjectWithOuter(DuplicatedEntity, [](UObject* SubObject)
		{
			SubObject->ClearFlags(RF_Transient);
		});

		// Cache the location and rotation of the proxy before we assigned it, so we can make sure the duplicated entity is moved to the correct
		// position the proxy was at after being moved due to grid snapping during duplicate.
		// We need to cache because AssignDuplicatedEntity ends up doing the opposite and moving the proxy to the position of the duplicated entity
		FVector OriginalLocation = GetActorLocation();
		FRotator OriginalRotation = GetActorRotation();
		
		LevelEntity->AssignDuplicatedEntity(DuplicatedEntityPtr, this);

		// Now teleport the duplicated proxy to the location it is supposed to be at, which will also update the duplicated entity.
		// The end result is that the original entity and proxy are unchanged, while the duplicated entity and proxy are offset if grid snapping is enabled
		TeleportTo(OriginalLocation, OriginalRotation, false, true);
		
		if (!FOverridableSerializationLogic::HasCapabilities(FOverridableSerializationLogic::ECapabilities::T3DSerialization))
		{
			//////////////////////////////////////////////////////////////////////
			// Hack begin until we support T3D overridable serialization
			// Because we do not have yet T3D support overridable serialization, let's make this object as completely overridden.
			FOverridableManager::Get().OverrideAllObjectProperties(DuplicatedEntityPtr);
			// Hack end until we support T3D overridable serialization
			//////////////////////////////////////////////////////////////////////
			///
		}


		DuplicatedEntity = nullptr;
	}
	// Fallback to copying the Entity reference if it still exists
	else if(verse::entity* EntityPtr = Cast<verse::entity>(Entity); IsValid(EntityPtr))
	{
		ResetProxyActor();
		// Let's always duplicate the stored entity, that way it will never be reused
		LevelEntity->DuplicateEntity(EntityPtr, this);
	}

	// Make sure we always endup with an entity, even if it means it is an empty entity
	if (!IsValid(Entity))
	{
		UWorld* World = GetWorld();
		check(World);

		const FTransform& ActorTransform = GetActorTransform();

		const UE::SceneGraphUtil::FCreateEntityParams CreateEntityParams = 
			UE::SceneGraphUtil::FCreateEntityParams(World)
				.SetInitialTransform(ActorTransform)
				.SetTransformedElements(GetChangedTransformElements(ActorTransform, FTransform::Identity))
				.SetProxyActor(this);

		UE::SceneGraphUtil::CreateEntity(CreateEntityParams);
	}
}

bool AEntityProxyActor::GetReferencedContentObjects(TArray<UObject*>& Objects) const
{
	if (const TObjectPtr<verse::entity>& MyEntity = GetEntity())
	{
		// Search nested so a nested prefab browses to its own asset, not the outer prefab.
		if (UEntityPrefab* Prefab = UE::SceneGraphUtil::GetPrefab(MyEntity, /*bSearchNested=*/ true))
		{
			Objects.Emplace(Cast<UObject>(Prefab));
		}
	}

	Super::GetReferencedContentObjects(Objects);

	return true;
}

bool AEntityProxyActor::IsHiddenEd() const
{
	using namespace UE::Editor::DataStorage;
	
	// The visibility status for entities is stored directly on the TEDS row and should be queried directly in places that need to use it, 
	// but we'll manually do so in the proxy actor for now in case some legacy code is querying this function
	const ICompatibilityProvider* StorageCompat = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	
	if (Storage && StorageCompat)
	{
		RowHandle EntityRow = StorageCompat->FindRowWithCompatibleObject(GetEntity());
		if (const FVisibleInEditorColumn* VisibilityColumn = Storage->GetColumn<FVisibleInEditorColumn>(EntityRow))
		{
			return !VisibilityColumn->bIsVisibleInEditor;
		}
	}
	
	return false;
}

void AEntityProxyActor::SetIsTemporarilyHiddenInEditor(bool bIsHidden)
{
	using namespace UE::Editor::DataStorage;
	
	// The visibility status for entities is stored directly on the TEDS row and any places setting it should update the TEDS column directly,
	// but we'll manually do so in the proxy actor for now in case some legacy code is still calling this function
	const ICompatibilityProvider* StorageCompat = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	
	if (Storage && StorageCompat)
	{
		RowHandle EntityRow = StorageCompat->FindRowWithCompatibleObject(GetEntity());
		if (FVisibleInEditorColumn* VisibilityColumn = Storage->GetColumn<FVisibleInEditorColumn>(EntityRow))
		{
			if (VisibilityColumn->bIsVisibleInEditor != !bIsHidden)
			{
				VisibilityColumn->bIsVisibleInEditor = !bIsHidden;
				Storage->AddColumn<FVisibilityChangedTag>(EntityRow);
			}
		}
	}
}


bool AEntityProxyActor::IsUserManaged() const
{
	const verse::entity* CheckEntity = GetEntity();
	if (CheckEntity && CheckEntity->HasAnyFlags(RF_ClassDefaultObject))
	{
		// Disable several operations like renames for CDOs. This is for the entity prefab editor and in-place mode which operate directly on the CDO.
		return false;
	}

	return Super::IsUserManaged();
}

void AEntityProxyActor::PostEditUndo()
{
	Super::PostEditUndo();

	if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		return;
	}
	
	// The transform delegate gets lost if you delete the actor and undo its deletion.
	if (RootComponent && !RootComponent->TransformUpdated.IsBoundToObject(this))
	{
		RootComponent->TransformUpdated.AddUObject(this, &AEntityProxyActor::TransformUpdated);
	}
}

bool AEntityProxyActor::EditorCanAttachTo(const AActor* InParent, FText& OutReason) const
{
	// Don't allow the editor to attach actors to entities through the proxy
	const AEntityProxyActor* ParentActor = Cast<const AEntityProxyActor>(InParent);
	const verse::entity* ParentEntity = ParentActor ? ParentActor->GetEntity().Get() : nullptr;
	const verse::entity* ChildEntity = GetEntity();
	if (!ParentEntity || !ChildEntity)
	{
		OutReason = LOCTEXT("EditorCanAttach_NoParentEntity", "Entities can only be attached to entities.");
		return false;
	}

	return UE::SceneGraphUtil::CanParent(ParentEntity, ChildEntity, &OutReason);
}

bool AEntityProxyActor::EditorCanAttachFrom(const AActor* InChild, FText& OutReason) const
{
	// Don't allow the editor to attach actors to entities through the proxy
	const AEntityProxyActor* ChildActor = Cast<const AEntityProxyActor>(InChild);
	const verse::entity* ChildEntity = ChildActor ? ChildActor->GetEntity().Get() : nullptr;
	const verse::entity* ParentEntity = GetEntity();
	if (!ChildEntity || !ParentEntity)
	{
		OutReason = LOCTEXT("EditorCanAttach_NoChildEntity", "Entities can only be attached to entities.");
		return false;
	}

	return UE::SceneGraphUtil::CanParent(ParentEntity, ChildEntity, &OutReason);
}

bool AEntityProxyActor::EditorCanDetachFrom(const AActor* InParent, FText& OutReason) const
{
	const verse::entity* EntityPtr = GetEntity();
	return !EntityPtr || UE::SceneGraphUtil::CanDeparent(EntityPtr, &OutReason);
}

bool AEntityProxyActor::ShouldExport()
{
	if (verse::entity* EntityPtr = GetEntity())
	{
		return UE::SceneGraphUtil::CanExportEntity(EntityPtr);
	}

	return false;
}

#endif // WITH_EDITOR

void AEntityProxyActor::TransformUpdated(USceneComponent* InRootComponent, EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport)
{
#if WITH_EDITOR
	if (GIsTransacting)
	{
		// During undo redo, trying to update the absolute transform of an entity does not work properly because the
		//  entity is uninitialized and does not have a pointer to its parent, meaning that it ends up incorrectly setting
		//  its InitialOffset, and then moving to an incorrect location during initialization.
		// Transform components should serialize their own transforms for undo/redo.
		return;
	}

	// if true the global transform will be set without updating the local transform (for moving multiple entities in a hiearchy out of order)
	bool bSetGlobalDirect = false;
#endif

	if (bUpdatingFromEntity)
	{
		// If we're getting this callback as a result of updating from an entity, one might think that the equality
		//  check below should turn things into a no-op given that it has some tolerance. However, transforms don't get
		//  propagated all at once for components: first location and rotation are propagated, and then scale (see
		//  USceneComponent::SetRelativeTransform). When both location and scale change at the same time (such as by 
		//  changing the scale of a parent), the first callback sees a partially updated component transform and compares
		//  it to a fully updated entity transform. This is a bit random in that if we happen to update the parent first,
		//  the update will come through SetRelativeScale3D, where the transform will be fully updated.
		// Note that failing to guard against this will lead to a crash due to attempting to register a node with 
		//  FExecutionManager from one of its own callbacks (during reinitialization). Also note that we're only fine
		//  using a bool on just this actor because we don't propage updates down to our children in UpdateTransformFromEntity.
		return;
	}

	// The actor transform children propagation isn't working well with scenegraph the transform propagation
	// On top of it, it is completely broken when using origins.
	if ((UpdateTransformFlags & EUpdateTransformFlags::PropagateFromParent) == EUpdateTransformFlags::PropagateFromParent)
	{
		// Only allow if the parent entity does not have a transform_component
		if (AEntityProxyActor* ParentProxy = Cast<AEntityProxyActor>(GetParentActor()))
		{
			if (IsValid(ParentProxy->TransformComponent))
			{
				return;
			}
		}
	}

#if WITH_EDITOR
	if (FLevelUtils::IsApplyingLevelTransform())
	{
		// When applying the level transform only the global transform will change (all local transforms are against the parent entity or the level_entity 
		// which also receive this transform). But we can't use SetGlobalTransformOnComponent since it also potentially changes the local transform if
		// the entities aren't updated in top to bottom order, and there's no guarantee for that ordering. So we use a method that only changes the global 
		// transform. 
		bSetGlobalDirect = true;
	}
#endif

	// We might have a dangling pointer to the transform component, but the entity pointer has been reset.
	// So checking for valid entity first before propagating transform to its component.
	// We only allow setting the transform on entities in a valid state to manipulate
	if (IsValid(Entity) && GetEntity()->IsInValidState() && IsValid(TransformComponent))
	{
		if (verse::transform_component* TransComp = CastChecked<verse::transform_component>(TransformComponent))
		{
			const FTransform& ActorTransform = GetActorTransform();
			const FTransform& EntityTransform = TransComp->GetGlobalFTransform();
			const ETransformElements TransformComponents = GetChangedTransformElements(EntityTransform, ActorTransform);
			if (TransformComponents != ETransformElements::None)
			{
#if WITH_EDITOR
				if (bSetGlobalDirect)
				{
					UE::SceneGraphAPI::SetGlobalTransformOnComponentDirect(TransComp, ActorTransform);
				}
				else
#endif
				{
					UE::SceneGraphAPI::SetGlobalTransformOnComponent(TransComp, ActorTransform, TransformComponents);
				}
				
			}
		}
	}
}

void AEntityProxyActor::UpdateTransformFromEntity(float)
{
	if (!ensure(RootComponent))
	{
		return;
	}

	if (verse::transform_component* TransComp = Cast<verse::transform_component>(TransformComponent))
	{
		SetTransformFromEntitySkipChildrenUpdate(TransComp->GetGlobalFTransform());
	}
}

void AEntityProxyActor::SetupProxyActor(TNotNull<verse::entity*> InEntity, TSet<TObjectPtr<UObject>>& OwnedObjects)
{
	Modify(/*bAlwaysMarkDirty*/false);
	checkf(!Entity, TEXT("Expecting the entity to not be set at this point"));
	Entity = InEntity;
	CacheEntity = InEntity;
	SyncProxyActor(InEntity, OwnedObjects);
}

void AEntityProxyActor::SyncProxyActor(TNotNull<verse::entity*> InEntity, TSet<TObjectPtr<UObject>>& OwnedObjects)
{
	// Post duplicated object are in invalid state, skip them for now. They will be patched in the PostDuplicate
	if (Entity && Entity != CacheEntity)
	{
		return;
	}

	checkf(!Entity || InEntity == Entity, TEXT("Expecting to have an entity"));
	checkf(!CacheEntity || CacheEntity == Entity, TEXT("Expecting the entity to be equal to the cache entity"));

	// If we already have an entity, we want to sync the actor proxy to the entity's name and not the other way around
	const bool bSyncEntityNameToProxyActor = !Entity;

	Entity = InEntity;
	CacheEntity = InEntity;

	if(bSyncEntityNameToProxyActor)
	{
		SyncEntityName(); // Set the entity's name to the actor proxy's name
	}
	else // Set the actor proxy's label to the entity's name
	{
#if WITH_EDITOR
		bool bIsVerseName = false;
		const FString VerseName = Verse::Names::UEPropToVerseName(Entity->GetFName(), &bIsVerseName);
		SetActorLabel(VerseName);
#endif
	}

	if (UpdateActorTransformConnector.IsConnected())
	{
		FExecutionManager::Get().Unregister(UpdateActorTransformConnector);
	}
	if (verse::transform_component* TransComp = GetEntity()->GetComponentByType<verse::transform_component>())
	{
		TransformComponent = TransComp;
		SetTransformFromEntitySkipChildrenUpdate(TransComp->GetGlobalFTransform());

		FUpdateDependencies Deps;
		Deps.RunAfter.Add(TransComp->GetTransformChangedConnector());
		UpdateActorTransformConnector = FExecutionManager::Get().RegisterObject(this, &AEntityProxyActor::UpdateTransformFromEntity, Deps);
	}
	else
	{
		// No transform component
		TransformComponent = nullptr;
		SetTransformFromEntitySkipChildrenUpdate(UE::SceneGraphAPI::GetGlobalFTransform(GetEntity()));
	}

	TArray<UEntityProxyActorComponent*, TInlineAllocator<5>> ProxyComponents;
	GetComponents(ProxyComponents);
	FForEachEntityComponentHelper::ForEachComponent(GetEntity(), [this, &OwnedObjects, &ProxyComponents](verse::component* Component)
	{
		if (!IsValid(Component))
		{
			return true;
		}

		OwnedObjects.Add(Component);

		int32 Index = ProxyComponents.IndexOfByPredicate([&Component](UEntityProxyActorComponent* Item) { return Item->EntityComponent == Component; });
		if (Index != INDEX_NONE)
		{
			UEntityProxyActorComponent* ProxyComponent = ProxyComponents[Index];
			checkf(ProxyComponent, TEXT("Expecting a proxy compnent if it found it in the array"));
			ProxyComponent->SyncProxyComponent();
			ProxyComponents.RemoveAtSwap(Index);
		}
		// Let's not create proxy actor component for hidden components
		else if (!Component->GetClass()->HasAnyClassFlags(CLASS_Hidden))
		{
			const FString VerseName = Verse::Names::UEPropToVerseName(Component->GetFName());
			Modify(/*bAlwaysMarkDirty*/false);

			// There are some cases where the component already exist, let's just reuse it!
			UEntityProxyActorComponent* NewProxyComponent = FindObjectFast<UEntityProxyActorComponent>( this, *VerseName, EFindObjectFlags::ExactClass);
			if (!NewProxyComponent)
			{
				NewProxyComponent = NewObject<UEntityProxyActorComponent>(this, *VerseName, RF_Transactional | RF_TextExportTransient);
				checkf(NewProxyComponent, TEXT("Expecting the actor component proxy creation to have worked!"));
				if(HasActorRegisteredAllComponents())
				{
					NewProxyComponent->RegisterComponent();
				}
			}
			else
			{
				NewProxyComponent->ResetProxyComponent();
			}
			NewProxyComponent->SetupProxyComponent(GetEntity(), Component);
			// Make sure this component will be part of the editable list of component
			NewProxyComponent->CreationMethod = EComponentCreationMethod::Instance;
			// We might have reused the proxy, make sure it is not in the list anymore
			ProxyComponents.RemoveSwap(NewProxyComponent);
		}
		return true;
	}, EEntityIterationFlags::SkipValidCheck);

	if (ProxyComponents.Num())
	{
		Modify(/*bAlwaysMarkDirty*/false);
		for(UEntityProxyActorComponent* ProxyComponent : ProxyComponents)
		{
			ProxyComponent->DestroyComponent(true);
		}
	}

	// Update the bounds on the root component now that we are done syncing everything else,
	// since the proxy actor components don't contain the hooks for this info and are not scene components (just actor components).
	GetRootComponent()->UpdateBounds();

	
#if WITH_EDITOR
	UE::SceneGraphUtil::UpdateSelectionRenderData(InEntity);
#endif // WITH_EDITOR
}

void AEntityProxyActor::SyncEntityName()
{
	if (!Entity)
	{
		return;
	}
#if WITH_EDITOR
	bool bIsVerseName = false;
	const FString VerseName = Verse::Names::UEPropToVerseName(Entity->GetFName(), &bIsVerseName);
	if (GetActorLabel() != VerseName)
	{
		// Keep new name mangled if it was mangled before
		FString NewName = bIsVerseName ? Verse::Names::VerseFuncToUEName(GetActorLabel()) : GetActorLabel();

		if (Entity->Rename(*NewName, nullptr, REN_Test|REN_DontCreateRedirectors))
		{
			Entity->Rename(*NewName, nullptr, REN_DontCreateRedirectors);
		}
		else
		{
			UE_LOGF(LogEntityLevel, Error, "New name(%ls) isn't an unique, reverting back to previous name", *NewName);
			SetActorLabel(VerseName);
		}
	}
#endif // WITH_EDITOR
}

void AEntityProxyActor::ResetProxyActor()
{
	CacheEntity = nullptr;
	Entity = nullptr;
}

void UEntityProxyActorComponent::SetupProxyComponent(TNotNull<verse::entity*> InEntity, TNotNull<verse::component*> InEntityComponent)
{
	checkf(!EntityComponent, TEXT("The current component should not be set already"));
	Entity = InEntity; 
	EntityComponent = InEntityComponent;
	SyncProxyComponent();
}

void UEntityProxyActorComponent::SyncProxyComponent()
{
	if (!EntityComponent)
	{
		return;
	}
#if WITH_EDITOR
	bool bIsVerseName = false;
	const FString VerseName = Verse::Names::UEPropToVerseName(EntityComponent->GetFName(), &bIsVerseName);
	if (GetName() != VerseName)
	{
		// Keep new name mangled if it was mangled before
		FString NewName = bIsVerseName ? Verse::Names::VersePropToUEName(GetName()) : GetName();

		if (EntityComponent->Rename(*NewName, nullptr, REN_Test | REN_DontCreateRedirectors))
		{
			EntityComponent->Rename(*NewName, nullptr, REN_DontCreateRedirectors);
		}
		else
		{
			UE_LOGF(LogEntityLevel, Error, "New name(%ls) isn't an unique, keeping previous name", *NewName);
			Rename(*VerseName);
		}
	}
#endif // WITH_EDITOR
}

void UEntityProxyActorComponent::ResetProxyComponent()
{
	Entity = nullptr;
	EntityComponent = nullptr;
}

void UEntityProxyActorComponent::PostRename(UObject* OldOuter, const FName OldName)
{
	Super::PostRename(OldOuter, OldName);

	SyncProxyComponent();
}

void UEntityProxyActorComponent::DestroyComponent(bool bPromoteChildren)
{
	Modify(/*bAlwaysMarkDirty*/false);
	GetOwner()->Modify(/*bAlwaysMarkDirty*/false);

	Super::DestroyComponent(bPromoteChildren);

	// During a replace on an entity, we are destroying the components that are not mapping to the new entity.
	// So the replaced entity and the components might already be mark as garbage, so just skip this.
	if (TObjectPtr<verse::entity>& OwnEntity = GetEntity(); IsValid(OwnEntity))
	{
		// Make sure we don't destroy a component that belongs to another entity
		if (const AEntityProxyActor* ParentProxyActor = Cast<AEntityProxyActor>(GetOwner()); ParentProxyActor && (ParentProxyActor->GetEntity() == OwnEntity))
		{
			// Not using GetEntityComponent (which does a CastChecked) because the paste might
			// have pasted the wrong object here as the names of the actor component and entity component are the same.
			if (verse::component* Component = Cast<verse::component>(EntityComponent); IsValid(Component)) 
			{
				UE::SceneGraphAPI::DestroyComponent(GetEntity(), Component);
			}
		}
	}

	ResetProxyComponent();
}

#undef LOCTEXT_NAMESPACE