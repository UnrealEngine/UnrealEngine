// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityRegistry.h"

#include "Engine/World.h"
#include "Entity.h"
#include "EntityRegistryComponent.h"
#include "EntityRegistryLogging.h"
#include "GameFramework/Actor.h"
#include "SimulationEntity.h"
#include "UObject/Object.h"
#include "UObject/UObjectBaseUtility.h"

#include "EntityRegistry.gen.h"
#include "EntityRegistry.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityRegistry)

IMPLEMENT_MODULE(FDefaultModuleImpl, EntityRegistry)

namespace EntityRegistry
{

	TArray<TNonNullPtr<verse::entity>> FindDescendantEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType)
	{
		TArray<TNonNullPtr<verse::entity>> Results;

		// Users seems to have found a way to pass in a null for the entity type, let's shield the code
		if (EntityType.IsNullUnsafeDoNotUse())
		{
			ENTITYREGISTRY_SERVER_ONLY_LOG(Error, TEXT("Invalid EntityType(null) passed in to %hs from entity:(%s)"), __FUNCTION__, *InEntity->GetName());
			return Results;
		}

		UClass* EntityTypeClass = EntityType.AsUEClassChecked();

		auto PerEntityRegistryFunctor = [&Results, &EntityTypeClass](TNonNullPtr<IEntityRegistryQueryHelper> EntityRegistryQueryHelper) {
			Results.Append(EntityRegistryQueryHelper->FindEntities(EntityTypeClass));
			};

		auto PerEntityFunctor = [&Results, &EntityTypeClass](TNonNullPtr<verse::entity> Entity) {
			if (Entity->IsA(EntityTypeClass))
			{
				Results.Emplace(Entity);
			}
			};

		TraverseDescendantEntityHierarchy(InEntity, PerEntityFunctor, PerEntityRegistryFunctor);

		return Results;
	}

	TArray<TNonNullPtr<verse::entity>> FindDescendantEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType)
	{
		TArray<TNonNullPtr<verse::entity>> Results;

		// Users seems to have found a way to pass in a null for the component type, let's shield the code
		if (ComponentType.IsNullUnsafeDoNotUse())
		{
			ENTITYREGISTRY_SERVER_ONLY_LOG(Error, TEXT("Invalid ComponentType(null) passed in to %hs from entity:(%s)"), __FUNCTION__, *InEntity->GetName());
			return Results;
		}

		UClass* ComponentTypeClass = ComponentType.AsUEClassChecked();

		auto PerEntityRegistryFunctor = [&Results, &ComponentTypeClass](TNonNullPtr<IEntityRegistryQueryHelper> EntityRegistryQueryHelper) {
			Results.Append(EntityRegistryQueryHelper->FindEntitiesWithComponent(ComponentTypeClass));
			};

		auto PerEntityFunctor = [&Results, &ComponentTypeClass](TNonNullPtr<verse::entity> Entity) {
			if (Entity->HasComponentOfType(ComponentTypeClass))
			{
				Results.Emplace(Entity);
			}
			};

		TraverseDescendantEntityHierarchy(InEntity, PerEntityFunctor, PerEntityRegistryFunctor);

		return Results;
	}

	TArray<TNonNullPtr<verse::component>> FindDescendantComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType)
	{
		TArray<TNonNullPtr<verse::component>> Results;

		// Users seems to have found a way to pass in a null for the component type, let's shield the code
		if (ComponentType.IsNullUnsafeDoNotUse())
		{
			ENTITYREGISTRY_SERVER_ONLY_LOG(Error, TEXT("Invalid ComponentType(null) passed in to %hs from entity:(%s)"), __FUNCTION__, *InEntity->GetName());
			return Results;
		}

		UClass* ComponentTypeClass = ComponentType.AsUEClassChecked();

		auto PerEntityRegistryFunctor = [&Results, &ComponentTypeClass](TNonNullPtr<IEntityRegistryQueryHelper> EntityRegistryQueryHelper) {
			Results.Append(EntityRegistryQueryHelper->FindComponents(ComponentTypeClass));
			};

		auto PerEntityFunctor = [&Results, &ComponentTypeClass](TNonNullPtr<verse::entity> Entity) {
			if (ComponentTypeClass == verse::component::StaticClass())
			{
				Results.Append(Entity->GetComponents());
			}
			else if (verse::component* Component = Entity->GetComponentByType(ComponentTypeClass))
			{
				Results.Emplace(Component);
			}
			};

		TraverseDescendantEntityHierarchy(InEntity, PerEntityFunctor, PerEntityRegistryFunctor);

		return Results;
	}

	TArray<TNonNullPtr<verse::entity>> FindAncestorEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType)
	{
		TArray<TNonNullPtr<verse::entity>> Results;

		// Users seems to have found a way to pass in a null for the entity type, let's shield the code
		if (EntityType.IsNullUnsafeDoNotUse())
		{
			ENTITYREGISTRY_SERVER_ONLY_LOG(Error, TEXT("Invalid EntityType(null) passed in to %hs from entity:(%s)"), __FUNCTION__, *InEntity->GetName());
			return Results;
		}

		UClass* EntityTypeClass = EntityType.AsUEClassChecked();

		auto PerEntityFunctor = [&Results, &EntityTypeClass](TNonNullPtr<verse::entity> Entity) {
			if (Entity->IsA(EntityTypeClass))
			{
				Results.Emplace(Entity);
			}
			};

		TraverseAncestorEntityHierarchy(InEntity, PerEntityFunctor);

		return Results;
	}

	TArray<TNonNullPtr<verse::entity>> FindAncestorEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType)
	{
		TArray<TNonNullPtr<verse::entity>> Results;

		// Users seems to have found a way to pass in a null for the component type, let's shield the code
		if (ComponentType.IsNullUnsafeDoNotUse())
		{
			ENTITYREGISTRY_SERVER_ONLY_LOG(Error, TEXT("Invalid ComponentType(null) passed in to %hs from entity:(%s)"), __FUNCTION__, *InEntity->GetName());
			return Results;
		}

		UClass* ComponentTypeClass = ComponentType.AsUEClassChecked();

		auto PerEntityFunctor = [&Results, &ComponentTypeClass](TNonNullPtr<verse::entity> Entity) {
			if (Entity->HasComponentOfType(ComponentTypeClass))
			{
				Results.Emplace(Entity);
			}
			};

		TraverseAncestorEntityHierarchy(InEntity, PerEntityFunctor);

		return Results;
	}

	TArray<TNonNullPtr<verse::component>> FindAncestorComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType)
	{
		TArray<TNonNullPtr<verse::component>> Results;

		// Users seems to have found a way to pass in a null for the component type, let's shield the code
		if (ComponentType.IsNullUnsafeDoNotUse())
		{
			ENTITYREGISTRY_SERVER_ONLY_LOG(Error, TEXT("Invalid ComponentType(null) passed in to %hs from entity:(%s)"), __FUNCTION__, *InEntity->GetName());
			return Results;
		}

		UClass* ComponentTypeClass = ComponentType.AsUEClassChecked();

		auto PerEntityFunctor = [&Results, &ComponentTypeClass](TNonNullPtr<verse::entity> Entity) {
			if (ComponentTypeClass == verse::component::StaticClass())
			{
				Results.Append(Entity->GetComponents());
			}
			else if (verse::component* Component = Entity->GetComponentByType(ComponentTypeClass))
			{
				Results.Emplace(Component);
			}
			};

		TraverseAncestorEntityHierarchy(InEntity, PerEntityFunctor);

		return Results;
	}

	void TraverseDescendantEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor)
	{
		// Verse code can legitimately hold an entity reference across the entity's destruction (e.g. across
		// a task suspension point). A query rooted at a garbage entity must yield no results; iterating its
		// serialized data would trip the garbage-object cast checks in FEntitySerializedDataAccess.
		if (!IsValid(InEntity.Get()))
		{
			ENTITYREGISTRY_LOG(Verbose, TEXT("Skipping descendant traversal of garbage entity (%s)"), *GetFullNameSafe(InEntity.Get()));
			return;
		}

		PerEntityFunctor(InEntity);
		if (UEntityRegistry::TryVisitDescendantEntityRegistryComponents(InEntity, PerEntityRegistryFunctor) == FForEachEntityHelper::EControlFlow::StepInto)
		{
			FForEachEntityHelper::VisitDescendants(InEntity, [&PerEntityFunctor, &PerEntityRegistryFunctor](TNonNullPtr<verse::entity> ChildEntity) {
				PerEntityFunctor(ChildEntity);
				return UEntityRegistry::TryVisitDescendantEntityRegistryComponents(ChildEntity, PerEntityRegistryFunctor);
				});
		}
	}

	void TraverseAncestorEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor)
	{
		// See TraverseDescendantEntityHierarchy: queries rooted at a garbage entity must yield no results.
		if (!IsValid(InEntity.Get()))
		{
			ENTITYREGISTRY_LOG(Verbose, TEXT("Skipping ancestor traversal of garbage entity (%s)"), *GetFullNameSafe(InEntity.Get()));
			return;
		}

		if (InEntity->GetParent().IsSet())
		{
			FForEachEntityHelper::ForEachAncestorEntity(InEntity, [&PerEntityFunctor](TNonNullPtr<verse::entity> AncestorEntity) {
				PerEntityFunctor(AncestorEntity);
				return AncestorEntity->GetParent().IsSet();
				});
		}
	}

static bool IsEntityRegisterable(const TNonNullPtr<verse::entity> InEntity)
{
	if (!InEntity->IsInValidState())
	{
		return false;
	}

	verse::entity* Owner = InEntity->GetParentNative();
	if (!IsValid(Owner) || !Owner->IsInValidState())
	{
		return false;
	}

	return true;
}

} // namespace EntityRegistry

bool UEntityRegistry::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}

	const UWorld* World = Outer->GetWorld();
	if (World == nullptr)
	{
		return false;
	}

	// Never create for a client only instance
	const ENetMode Mode = World->GetNetMode();
	return Mode < NM_Client;
}

TArray<TNonNullPtr<verse::entity>> UEntityRegistry::FindDescendantEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType) const
{
	return EntityRegistry::FindDescendantEntities(InEntity, EntityType);
}

TArray<TNonNullPtr<verse::entity>> UEntityRegistry::FindDescendantEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const
{
	return EntityRegistry::FindDescendantEntitiesWithComponent(InEntity, ComponentType);
}

TArray<TNonNullPtr<verse::component>> UEntityRegistry::FindDescendantComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const
{
	return EntityRegistry::FindDescendantComponents(InEntity, ComponentType);
}

TArray<TNonNullPtr<verse::entity>> UEntityRegistry::FindAncestorEntities(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType) const
{
	return EntityRegistry::FindAncestorEntities(InEntity, EntityType);
}

TArray<TNonNullPtr<verse::entity>> UEntityRegistry::FindAncestorEntitiesWithComponent(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const
{
	return EntityRegistry::FindAncestorEntitiesWithComponent(InEntity, ComponentType);
}

TArray<TNonNullPtr<verse::component>> UEntityRegistry::FindAncestorComponents(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType) const
{
	return EntityRegistry::FindAncestorComponents(InEntity, ComponentType);
}

void UEntityRegistry::TraverseDescendantEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor) const
{
	EntityRegistry::TraverseDescendantEntityHierarchy(InEntity, PerEntityFunctor, PerEntityRegistryFunctor);
}

void UEntityRegistry::TraverseAncestorEntityHierarchy(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<verse::entity>)> PerEntityFunctor) const
{
	EntityRegistry::TraverseAncestorEntityHierarchy(InEntity, PerEntityFunctor);
}

namespace EntityRegistry_SendUtils
{
	// Create cache functions based around using the governing entity_registry_component of this entity.
	// Important: We can't swap these to TFunctionRef as they capture local elements.
	TTuple<TFunction<bool(TNonNullPtr<verse::entity>)>, TFunction<bool(TNonNullPtr<verse::component>)>> CreateCacheFunctions(TNonNullPtr<verse::entity> InEntity, const verse::entity_registry_component* InEntityRegistryComponent)
	{
		// In cases where we are sending from a simulation_entity, we want to use the registry on the sim entity itself.
		// Otherwise, we will get the registry that the sim entity is a part of, which might not include what is under the
		// provided simulation entity.
		if (!InEntityRegistryComponent || InEntity->IsA<verse::simulation_entity>())
		{
			InEntityRegistryComponent = InEntity->GetComponentByType<verse::entity_registry_component>();
		}

		TWeakObjectPtr<const verse::entity_registry_component> EntityRegistryComponent = InEntityRegistryComponent;
		const auto CheckEntity = [EntityRegistryComponent](TNonNullPtr<verse::entity> Entity) -> bool
			{
				return !EntityRegistryComponent.IsValid() || Entity->IsA<verse::simulation_entity>() || EntityRegistryComponent->DoesEntityHaveOnReceiveComponent(Entity);
			};

		const auto CheckComponent = [EntityRegistryComponent](TNonNullPtr<verse::component> Component) -> bool
			{
				return !EntityRegistryComponent.IsValid() || Component->Entity->IsA<verse::simulation_entity>() || EntityRegistryComponent->DoesComponentOverrideOnReceive(Component);
			};

		return { CheckEntity, CheckComponent };
	}
}

bool UEntityRegistry::SendUp(TNonNullPtr<verse::entity> Entity, TInterfaceInstance<verse::scene_event> SceneEvent, const bool bOriginIsExternalSim) const
{
	const auto &[CheckEntity, CheckComponent] = EntityRegistry_SendUtils::CreateCacheFunctions(Entity, verse::entity_registry_component::FindForEntity(Entity));
	return UEntityRegistryBase::SendUp_Impl(Entity, SceneEvent, CheckEntity, CheckComponent, bOriginIsExternalSim);
}

bool UEntityRegistry::SendDown(TNonNullPtr<verse::entity> Entity, TInterfaceInstance<verse::scene_event> SceneEvent, const bool bOriginIsExternalSim) const
{
	const auto& [CheckEntity, CheckComponent] = EntityRegistry_SendUtils::CreateCacheFunctions(Entity, verse::entity_registry_component::FindForEntity(Entity));
	return UEntityRegistryBase::SendDown_Impl(Entity, SceneEvent, CheckEntity, CheckComponent, bOriginIsExternalSim);
}

void UEntityRegistry::ForEachDescendantEntityRegistryComponent(TNonNullPtr<verse::entity_registry_component> StartEntityRegistryComponent, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor)
{
	PerEntityRegistryFunctor(StartEntityRegistryComponent);

	const TArray<TNonNullPtr<verse::component>> DescendantEntityRegistries = StartEntityRegistryComponent->FindComponents(verse::entity_registry_component::StaticClass());

	for (verse::component* C : DescendantEntityRegistries)
	{
		TNonNullPtr<verse::entity_registry_component> DescendantEntityRegistry = CastChecked<verse::entity_registry_component>(C);
		ForEachDescendantEntityRegistryComponent(DescendantEntityRegistry, PerEntityRegistryFunctor);
	}
}

FForEachEntityHelper::EControlFlow UEntityRegistry::TryVisitDescendantEntityRegistryComponents(TNonNullPtr<verse::entity> InEntity, TFunctionRef<void(TNonNullPtr<IEntityRegistryQueryHelper>)> PerEntityRegistryFunctor)
{
	if (verse::entity_registry_component* StartEntityRegistryComponent = InEntity->GetComponentByType<verse::entity_registry_component>())
	{
		ForEachDescendantEntityRegistryComponent(StartEntityRegistryComponent, PerEntityRegistryFunctor);
		return FForEachEntityHelper::EControlFlow::StepOver;
	}

	return FForEachEntityHelper::EControlFlow::StepInto;
}

void UEntityRegistry::RegisterInternal(TNonNullPtr<verse::entity> Entity)
{
#if WITH_SERVER_CODE
	// TODO: Generalize even more so that we can have an entity registry for other entity types than simulation_entity
	// Perhaps define entity types in some ini file or explicitly add this component to root entities in the editor or something. 
	if (Entity->IsA<verse::simulation_entity>())
	{
		verse::entity_registry_component::CreateForEntity(Entity);
	}
#endif

	if (!EntityRegistry::IsEntityRegisterable(Entity))
	{
		ENTITYREGISTRY_SERVER_ONLY_LOG(Log, TEXT("Entity %s is not valid for registration since it either is in an invalid state or has no parent entity."), *Entity->GetName());
		return;
	}

	if (verse::entity_registry_component* EntityRegistryComponent = verse::entity_registry_component::FindForEntity(Entity))
	{
		EntityRegistryComponent->RegisterEntity(Entity);
	}
	else
	{
		ENTITYREGISTRY_SERVER_ONLY_LOG(Warning, TEXT("Found no entity_registry_component when trying to register entity %s."), *Entity->GetName());
	}
}

void UEntityRegistry::UnregisterInternal(TNonNullPtr<verse::entity> Entity)
{
	if (!EntityRegistry::IsEntityRegisterable(Entity))
	{
		ENTITYREGISTRY_SERVER_ONLY_LOG(Log, TEXT("Entity %s is not valid for unregistration since it either is in an invalid state or has no parent entity."), *Entity->GetName());
		return;
	}

	if (verse::entity_registry_component* EntityRegistryComponent = verse::entity_registry_component::FindForEntity(Entity))
	{
		EntityRegistryComponent->UnregisterEntity(Entity);
	}
	else
	{
		ENTITYREGISTRY_SERVER_ONLY_LOG(Warning, TEXT("Found no entity_registry_component when trying to unregister entity %s."), *Entity->GetName());
	}
}

void UEntityRegistry::RegisterInternal(TNonNullPtr<verse::component> Component, TNonNullPtr<verse::entity> Entity)
{
	if (!EntityRegistry::IsEntityRegisterable(Entity))
	{
		ENTITYREGISTRY_SERVER_ONLY_LOG(Log, TEXT("Entity %s is not valid for registration since it either is in an invalid state or has no parent entity."), *Entity->GetName());
		return;
	}

	if (verse::entity_registry_component* EntityRegistryComponent = verse::entity_registry_component::FindForEntity(Entity))
	{
		EntityRegistryComponent->RegisterComponentForEntity(Component, Entity);
	}
	else
	{
		ENTITYREGISTRY_SERVER_ONLY_LOG(Warning, TEXT("Found no entity_registry_component when trying to register component %s for entity %s."), *Component->GetName(), *Entity->GetName());
	}
}

void UEntityRegistry::UnregisterInternal(TNonNullPtr<verse::component> Component, TNonNullPtr<verse::entity> Entity)
{
	if (!EntityRegistry::IsEntityRegisterable(Entity))
	{
		ENTITYREGISTRY_SERVER_ONLY_LOG(Log, TEXT("Entity %s is not valid for unregistration since it either is in an invalid state or has no parent entity."), *Entity->GetName());
		return;
	}

	if (verse::entity_registry_component* EntityRegistryComponent = verse::entity_registry_component::FindForEntity(Entity))
	{
		EntityRegistryComponent->UnregisterComponentForEntity(Component, Entity);
	}
	else
	{
		ENTITYREGISTRY_SERVER_ONLY_LOG(Warning, TEXT("Found no entity_registry_component when trying to unregister component %s for entity %s."), *Component->GetName(), *Entity->GetName());
	}
}

namespace verse 
{

	namespace SceneGraph
	{

		TArray<TNonNullPtr<verse::entity>> operator_U_2eFindDescendantEntities_U(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType)
		{
			return EntityRegistry::FindDescendantEntities(InEntity, EntityType);
		}

		TArray<TNonNullPtr<verse::entity>> operator_U_2eFindDescendantEntitiesWithComponent_U(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType)
		{
			return EntityRegistry::FindDescendantEntitiesWithComponent(InEntity, ComponentType);
		}

		TArray<TNonNullPtr<verse::component>> operator_U_2eFindDescendantComponents_U(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType)
		{
			return EntityRegistry::FindDescendantComponents(InEntity, ComponentType);
		}

		TArray<TNonNullPtr<verse::entity>> operator_U_2eFindAncestorEntities_U(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::entity> EntityType)
		{
			return EntityRegistry::FindAncestorEntities(InEntity, EntityType);
		}

		TArray<TNonNullPtr<verse::entity>> operator_U_2eFindAncestorEntitiesWithComponent_U(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType)
		{
			return EntityRegistry::FindAncestorEntitiesWithComponent(InEntity, ComponentType);
		}

		TArray<TNonNullPtr<verse::entity>> operator_U_2eFindAncestorEntitiesWithComponentPredicts_U(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType)
		{
			return EntityRegistry::FindAncestorEntitiesWithComponent(InEntity, ComponentType);
		}

		TArray<TNonNullPtr<verse::component>> operator_U_2eFindAncestorComponents_U(TNonNullPtr<verse::entity> InEntity, verse::castable_subtype<verse::component> ComponentType)
		{
			return EntityRegistry::FindAncestorComponents(InEntity, ComponentType);
		}

	} // namespace SceneGraph

} // namespace verse


