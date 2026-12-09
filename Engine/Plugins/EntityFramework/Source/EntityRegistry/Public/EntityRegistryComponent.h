// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "EntityRegistryBase.h"

#include "SceneGraph.entity_registry_component.gen.h"

class UEntityContainer;
class UEntityRegistry;

namespace verse { class component; }
namespace verse { class component_query_iterator_interface; }
namespace verse { class entity; }
namespace verse { class entity_query_iterator_interface; }

#if WITH_AUTOMATION_WORKER
namespace FEntityRegistryComponentTest { class FEntityRegistryComponentFixture; }
#endif

namespace verse
{

class entity_registry_component : public component, public IEntityRegistryQueryHelper
{
	ENTITY_REGISTRY_COMPONENT_DEF()
public:
	entity_registry_component();

	ENTITYREGISTRY_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::entity>> FindEntities(TNonNullSubclassOf<verse::entity> EntityType) const override final;
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::entity>> FindEntitiesWithComponent(TNonNullSubclassOf<verse::component> ComponentType) const override final;
	ENTITYREGISTRY_API TArray<TNonNullPtr<verse::component>> FindComponents(TNonNullSubclassOf<verse::component> ComponentType) const override final;

	ENTITYREGISTRY_API bool DoesEntityHaveOnReceiveComponent(TNonNullPtr<const verse::entity> Entity) const;
	ENTITYREGISTRY_API bool DoesComponentOverrideOnReceive(TNonNullPtr<const verse::component> Component) const;

private:
	friend UEntityRegistry;
#if WITH_AUTOMATION_WORKER
	friend FEntityRegistryComponentTest::FEntityRegistryComponentFixture;
#endif

	static entity_registry_component* CreateForEntity(TNonNullPtr<entity> Entity);
	ENTITYREGISTRY_API static entity_registry_component* FindForEntity(TNonNullPtr<const entity> InEntity);

	// Registration
	void RegisterEntity(TNonNullPtr<entity> InEntity);
	void UnregisterEntity(TNonNullPtr<entity> InEntity);
	void RegisterComponentForEntity(TNonNullPtr<component> InComponent, TNonNullPtr<entity> InEntity);
	void UnregisterComponentForEntity(TNonNullPtr<component> InComponent, TNonNullPtr<entity> InEntity);

	TObjectPtr<UEntityContainer> EntityContainer = nullptr;
};

} // namespace verse