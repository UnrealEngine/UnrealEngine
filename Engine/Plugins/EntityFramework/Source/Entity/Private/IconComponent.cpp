// Copyright Epic Games, Inc. All Rights Reserved.

#include "IconComponent.h"

#include "Assets/AssetTypes.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EntityVerseEngineSubsystem.h"
#include "SceneGraphNetAPI.h"
#include "SimulationEntity.h"
#include "TransformEntityComponent.h"
#include "UObject/OverridableManager.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseVM/VVMNames.h"

#include "SceneGraph.icon_component.gen.ipp"

using namespace verse;

ICON_COMPONENT_IMPL();

TDelegate<void(icon_component*)> icon_component::OnFieldsChangedCallback;
TDelegate<void(icon_component*,const bool)> icon_component::OnInitializationChangedCallback;

namespace SceneGraphHelpers	// TODO move these into a shared file (separate CL - being discussed)
{
	static UWorld* GetWorldFromEntity(const verse::entity* Entity)
	{
		if (!Entity)
		{
			return nullptr;
		}

		//Entities that have been initialized should have a valid world.
		UWorld* World = Entity->GetWorld();

		// Use the root entity if possible
		if (!World)
		{
			if (const verse::entity* RootEntity = Entity->GetRootEntity())
			{
				World = RootEntity->GetWorld();
			}
		}

		//Check to see if our outer has a world
		if (!World)
		{
			const UObject* EntityOuter = Entity->GetOuter();
			World = EntityOuter ? EntityOuter->GetWorld() : nullptr;
		}

		//Fallback to checking the root entity's outer.  Should be the level.
		if (!World)
		{
			if (const verse::entity* OuterEntity = Cast<verse::entity>(Entity->GetOuter()))
			{
				const verse::entity* RootEntity = OuterEntity->GetRootEntity();
				const UObject* RootOuter = RootEntity ? RootEntity->GetOuter() : nullptr;
				World = RootOuter ? RootOuter->GetWorld() : nullptr;
			}

		}

		return World;
	}

	static verse::entity* GetContentScopeOwnerForEntity(verse::entity* Entity)
	{
		if (verse::simulation_entity* SimulationEntity = ASimulationEntity::GetSimulationEntity(Entity))
		{
			return SimulationEntity;
		}
		else if (UWorld* World = GetWorldFromEntity(Entity))
		{
			// If the Entity hasn't been added to the Simulation Entity yet, try resolving it from the World itself.
			if (Entity && World->IsGameWorld())
			{
				FVector Location = FVector::ZeroVector;
				if (const verse::transform_component* EntityTransformComponent = Entity->GetComponentByType<verse::transform_component>())
				{
					Location = EntityTransformComponent->GetGlobalFTransform().GetLocation();
				}

				if (verse::simulation_entity* SimulationEntityForLocation = ASimulationEntity::GetSimulationEntity(World, Location))
				{
					return SimulationEntityForLocation;
				}
			}
		}

		// Fallback to the old lookups if we weren't able to find the Simulation Entity directly.
		return ASimulationEntity::GetEntityOwner(Entity);
	}

#if WITH_EDITOR
	static bool IsInEditorWorld(TNonNullPtr<const verse::entity> Entity)
	{
		UWorld* World = Entity->GetWorld();
		if (World)
		{
			// If the Entity has direct knowledge of the World it's in, we can use the corresponding SceneGraphUtil API.
			return UE::SceneGraphUtil::IsAuthoringEntityData(Entity);
		}

		World = GetWorldFromEntity(Entity);
		return World && !World->IsGameWorld();
	}
#endif // WITH_EDITOR
}

texture* icon_component::GetIconNative() const
{
	if (IconPrivate.Get().IsInitialized())
	{
		return IconPrivate.Get().Get();
	}

	return nullptr;
}

void icon_component::SetIconNative(texture* NewIcon)
{
	if (NewIcon)
	{
		entity* Owner = GetEntity();
		if (!Owner)
		{
			Owner = Cast<entity>(GetOuter());
		}
		if (!ensure(Owner))
		{
			return;
		}

		// Remove the old icon from the subobject list
		if (IsInitialized())
		{
			texture* OldIcon = GetIconNative(); // Can return null when GetEntity() returns null
			if (ShouldReplicateIconData(OldIcon))
			{
				UE::Net::FSceneGraphNetAPI::RemoveReplicatedSubObject(this, OldIcon);
			}
		}

#if WITH_EDITOR
		V_DEFINE_EDIT_PROPERTY(this, IconPrivate);
		V_DEFINE_EDIT_PROPERTY(this, HasChangedFields);
		if (Owner && SceneGraphHelpers::IsInEditorWorld(Owner))
		{
			V_CALL_PRE_EDIT_CHANGE(Owner, this, IconPrivate);
			V_CALL_PRE_EDIT_CHANGE(Owner, this, HasChangedFields);
		}
#endif //WITH_EDITOR

		// Register the new icon texture so it can be replicated
		if (IsInitialized())
		{
			NewIcon = ReplicateIconData(NewIcon);
		}

		IconPrivate.Set(NewIcon, this);
		HasChangedFields.Set(true, this);
		OnFieldsChangedCallback.ExecuteIfBound(this);
		
		// If this is a CDO, we should *probably* avoid calling notifying Verse.
		if (!HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject))
		{
			// This will trigger a change notification.
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), SceneGraphHelpers::GetContentScopeOwnerForEntity(Owner));
			OnIconChanged(verse::FExecutionContext::GetActiveContext());
		}

#if WITH_EDITOR
		if (Owner && SceneGraphHelpers::IsInEditorWorld(Owner))
		{
			V_CALL_POST_EDIT_CHANGE(Owner, this, IconPrivate);
			V_CALL_POST_EDIT_CHANGE(Owner, this, HasChangedFields);
		}
#endif //WITH_EDITOR
	}
	else
	{
		SetIconNative(NewObject<verse::texture>(this, NAME_None, RF_Transactional));
	}
}

void icon_component::SetIsUsingCustomIcon(const bool bInIsUsingCustomIcon)
{
	bIsUsingCustomIcon = bInIsUsingCustomIcon;
}

bool icon_component::ShouldReplicateIconData(texture* IconTexture) const
{
	const UWorld* World = SceneGraphHelpers::GetWorldFromEntity(GetEntity());
	if (World && World->GetNetMode() == NM_Client)
	{
		return false;
	}
	return IconTexture && !IconTexture->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject);
}

texture* icon_component::ReplicateIconData(texture* IconTexture)
{
	// Never duplicate or register received client objects or templates.
	if (!ShouldReplicateIconData(IconTexture))
	{
		return IconTexture;
	}

	texture* ObjectToReplicate = IconTexture;
	if (IconTexture->GetOuter() != this)
	{
		// A name-stable source wrapper is not necessarily available on clients. Give this component its own replicated runtime wrapper.
		ObjectToReplicate = CastChecked<texture>(StaticDuplicateObject(IconTexture, this));
	}
	else if (IconTexture->IsNameStableForNetworking())
	{
		return IconTexture;
	}

	UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(this, ObjectToReplicate);

	return ObjectToReplicate;
}

void icon_component::OnRep_IconPrivate()
{
	OnFieldsChangedCallback.ExecuteIfBound(this);
}

void icon_component::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	if (!GetEntityChecked()->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject))
	{
		// Register the icon texture so it can be replicated
		texture* IconTexture = GetIconNative();
		texture* NewTexture = ReplicateIconData(IconTexture);
		if (IconTexture != NewTexture)
		{
			IconPrivate.Set(NewTexture, this);
			HasChangedFields.Set(true, this);
			OnFieldsChangedCallback.ExecuteIfBound(this);
		}
	}

	OnInitializationChangedCallback.ExecuteIfBound(this, true /* bIsInitializing */);
}

void icon_component::OnUninitializingInternal()
{
	Super::OnUninitializingInternal();

	if (!GetEntityChecked()->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject))
	{
		// Unregister the icon texture
		{
			texture* IconTexture = GetIconNative();
			if (ShouldReplicateIconData(IconTexture))
			{
				UE::Net::FSceneGraphNetAPI::RemoveReplicatedSubObject(this, IconTexture);
			}
		}
	}

	OnInitializationChangedCallback.ExecuteIfBound(this, false /* bIsInitializing */);
}

void icon_component::SetIcon(Eaccessor, TNonNullPtr<texture> InIcon)
{
	if (InIcon.IsInitialized())
	{
		SetIconNative(InIcon.Get());
	}
}
