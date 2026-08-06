// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityContentScopeGuard.h"
#include "Engine/World.h"
#include "EntityWorldHelpers.h"
#include "TransformEntityComponent.h"
#include "SimulationEntity.h"

const verse::entity* FEntityContentScopeUtils::FindSafeContentScopeOwner(UContentScopeRepository* InRepository, const verse::entity* Entity)
{
	if (!InRepository)
	{
		return nullptr;
	}

	const verse::entity* ScopeOwner = Entity;

	// Walk the ancestry to find an entity that can serve as the basis for the content scope
	while(ScopeOwner)
	{
		// If the entity has an active content scope, then they're a safe choice
		TSharedRef<verse::FContentScope>* FoundContentScope = InRepository->Repository.Find(ScopeOwner);
		if (FoundContentScope && FoundContentScope->Get().ShouldExecuteCodeWithThisScope())
		{
			return ScopeOwner;
		}

		// No content scope is active, so next see if they have a content scope component
		if (const verse::content_scope_component* ContentScopeComponent = ScopeOwner->GetComponentByType<verse::content_scope_component>())
		{
			// The component was found, so this entity would serve as a safe scope owner
			return ScopeOwner;
		}

		ScopeOwner = ScopeOwner->GetParentNative();
	}

	// No entity in the ancestor chain is registered as a content scope owner. The entity likely isn't part of the Scene Graph yet
	// Try to find a likely simulation entity
	if (UWorld* World = UE::EntityWorldHelpers::GetWorldFromEntity(Entity))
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

	UE_LOGF(LogEntity, Warning, "Found no content scope owner in %ls's ancestry, and no logical simulation owner.", Entity ? *(Entity->GetName()) : TEXT("Unknown Entity"));
	return Entity;
}

verse::content_scope_component* FEntityContentScopeUtils::FindContentScopeComponent(const verse::entity* Entity)
{
	if (!GIsReinstancing)
	{
		return Entity->GetComponentByType<verse::content_scope_component>();
	}
	else
	{
		// When recompiling/reinstancing if the content_scope_component class itself is being replaced casts on the dead components will fail
		// If this is a dead component check to see if it's new class is a content_scope_component, then static_cast
		TArray<TNonNullPtr<verse::component>> EntityComponents;
		Entity->GetComponents(EntityComponents, EEntityIterationFlags::SkipValidCheck);
		for (TNonNullPtr<verse::component>& Component : EntityComponents)
		{
#if WITH_EDITOR
			if (Component->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists))
			{
				FTopLevelAssetPath NewPath = Component->GetClass()->GetReinstancedClassPathName();
				UClass* NewClass = !NewPath.IsNull() ? FindObject<UClass>(NewPath) : nullptr;
				if (NewClass == verse::content_scope_component::StaticClass())
				{
					return static_cast<verse::content_scope_component*>(Component.Get());
				}
			}
			else
#endif
			if (verse::content_scope_component* ContentScopeComponent = Cast<verse::content_scope_component>(Component.Get()))
			{
				return ContentScopeComponent;
			}
		}
		return nullptr;
	}
}

template<>
TContentScopeGuard<verse::entity> MakeContentScopeGuard<verse::entity>(UContentScopeRepository* InRepository, const verse::entity* Owner)
{
	return TContentScopeGuard<verse::entity>(InRepository, Owner);
}
