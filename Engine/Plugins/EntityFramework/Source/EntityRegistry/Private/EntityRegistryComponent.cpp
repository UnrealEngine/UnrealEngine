// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityRegistryComponent.h"

#include "Entity.h"
#include "EntityContainer.h"
#include "EntityQueryIterator.h"
#include "EntityRegistryLogging.h"
#include "EntityRegistryUtil.h"
#include "UObject/UObjectGlobals.h"

#include "SceneGraph.entity_query_iterator_interface.gen.h"

#include "SceneGraph.entity_registry_component.gen.ipp"

namespace verse 
{
	
ENTITY_REGISTRY_COMPONENT_IMPL()

entity_registry_component::entity_registry_component()
{
	EntityContainer = CreateDefaultSubobject<UEntityContainer>(TEXT("EntityContainer"));
}

void entity_registry_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	entity_registry_component* This = (entity_registry_component*)InThis;
	Collector.AddReferencedObject(This->EntityContainer);
}

entity_registry_component* entity_registry_component::FindForEntity(TNonNullPtr<const entity> InEntity)
{
	if (!InEntity->IsInValidState())
	{
		return nullptr;
	}

	entity* Owner = InEntity->GetParentNative();
	if (!IsValid(Owner) || !Owner->IsInValidState())
	{
		return nullptr;
	}

	if (entity_registry_component* C = Owner->GetComponentByType<entity_registry_component>())
	{
		return C;
	}

	return entity_registry_component::FindForEntity(Owner);
}

entity_registry_component* entity_registry_component::CreateForEntity(TNonNullPtr<entity> InEntity)
{
	// Do not use GetOrCreateComponentByType so the creation of this component is not in the transaction buffer like the SimulationEntity
	// So creating the component explicitly without RF_Transitional
	if (!InEntity->GetComponentByType<entity_registry_component>())
	{
		entity_registry_component* EntityRegistryComponent = NewObject<entity_registry_component>(InEntity, NAME_None, RF_NoFlags);
		InEntity->AddComponentsNative({ EntityRegistryComponent });
		return EntityRegistryComponent;
	}

	return nullptr;
}

void entity_registry_component::RegisterEntity(TNonNullPtr<entity> InEntity)
{
	check(EntityContainer);
	EntityContainer->RegisterEntity(InEntity);
}

void entity_registry_component::UnregisterEntity(TNonNullPtr<entity> InEntity)
{
	check(EntityContainer);
	EntityContainer->UnregisterEntity(InEntity);
}

void entity_registry_component::RegisterComponentForEntity(TNonNullPtr<component> InComponent, TNonNullPtr<entity> InEntity)
{
	check(EntityContainer);
	EntityContainer->RegisterComponentForEntity(InComponent, InEntity);
}

void entity_registry_component::UnregisterComponentForEntity(TNonNullPtr<component> InComponent, TNonNullPtr<entity> InEntity)
{
	check(EntityContainer);
	EntityContainer->UnregisterComponentForEntity(InComponent, InEntity);
}

TArray<TNonNullPtr<entity>> entity_registry_component::FindEntities(TNonNullSubclassOf<entity> EntityClass) const
{
	// TODO: When we can have lazy generators in varse we don't have to drain this iterator right here.
	if (entity_query_iterator* It = EntityContainer->GetEntitiesOfTypeIterator(EntityClass))
	{
		return FEntityRegistryUtil::ToArray(TInterfaceInstance<entity_query_iterator_interface>(It));
	}

	return {};
}

TArray<TNonNullPtr<entity>> entity_registry_component::FindEntitiesWithComponent(TNonNullSubclassOf<component> ComponentType) const
{
	// TODO: When we can have lazy generators in varse we don't have to drain this iterator right here.
	if (entity_query_iterator* It = EntityContainer->GetEntitiesWithComponentIterator(ComponentType))
	{
		return FEntityRegistryUtil::ToArray(TInterfaceInstance<entity_query_iterator_interface>(It));
	}

	return {};
}

TArray<TNonNullPtr<component>> entity_registry_component::FindComponents(TNonNullSubclassOf<component> ComponentType) const
{
	TArray<TNonNullPtr<entity>> FoundEntities;
	EntityContainer->GetEntitiesWithComponentOfType(FoundEntities, ComponentType);

	TArray<TNonNullPtr<component>> Results;
	Results.Reserve(FoundEntities.Num()); // Guess that each entity has at least one component

	if (ComponentType == component::StaticClass())
	{
		for (entity* E : FoundEntities)
		{
			E->GetComponents(Results);
		}
	}
	else
	{
		for (entity* E : FoundEntities)
		{
			if (component* Component = E->GetComponentByType(ComponentType))
			{
				Results.Emplace(Component);
			}
			else
			{
				// Results is handed to Verse as a collection of non-null components, so skip rather than
				// emplace the null. Reaching this means the container disagrees with the entity itself.
				ENTITYREGISTRY_LOGF(Warning, "Entity %ls is registered for component type %ls but has no component of that type.", *E->GetName(), *ComponentType->GetName());
			}
		}
	}

	return Results;
}

bool entity_registry_component::DoesEntityHaveOnReceiveComponent(TNonNullPtr<const verse::entity> InEntity) const
{
	check(EntityContainer);
	// Note: This lookup is only valid if Entity is governed by this registry.
	return EntityContainer->DoesEntityHaveOnReceiveComponent(InEntity);
}

bool entity_registry_component::DoesComponentOverrideOnReceive(TNonNullPtr<const verse::component> Component) const
{
	check(EntityContainer);
	// Note: This lookup is only valid if Component is governed by this registry.
	return EntityContainer->DoesComponentOverrideOnReceive(Component);
}

} // namespace verse
