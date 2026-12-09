// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityRegistryTestUtil.h"
#include "EntityRegistryTestSuite.entity_registry_test_entity.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_not_used_test_entity.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_test_component.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_other_test_component.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_unused_test_component.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_base_test_component.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_derived_test_component.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_replacing_test_component.gen.ipp"

namespace verse
{
	ENTITY_REGISTRY_TEST_ENTITY_IMPL()
	ENTITY_REGISTRY_NOT_USED_TEST_ENTITY_IMPL()
	ENTITY_REGISTRY_TEST_COMPONENT_IMPL()
	ENTITY_REGISTRY_OTHER_TEST_COMPONENT_IMPL()
	ENTITY_REGISTRY_UNUSED_TEST_COMPONENT_IMPL()
	ENTITY_REGISTRY_BASE_TEST_COMPONENT_IMPL()
	ENTITY_REGISTRY_DERIVED_TEST_COMPONENT_IMPL()
	ENTITY_REGISTRY_REPLACING_TEST_COMPONENT_IMPL()

	void entity_registry_replacing_test_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		// Replicates the archetype mutator's replace step (mutate_replace_components in the project-side
		// entity_archetype.verse): remove a component and add a subclass of it in the same breath, from
		// inside a component lifetime notification. The owning entity is inside a scoped operation here, so
		// entity::RemoveComponentsInternal queues the removal while entity::AddComponentsInternal still
		// notifies immediately - meaning the subclass registers before the base unregisters.
		TNotNull<entity*> OwningEntity = GetEntityChecked();
		if (component* BaseComponent = OwningEntity->GetComponentByType(entity_registry_base_test_component::StaticClass()))
		{
			UE::SceneGraphAPI::RemoveComponent(OwningEntity, BaseComponent);
			UE::SceneGraphAPI::CreateComponent(OwningEntity, entity_registry_derived_test_component::StaticClass());
		}
	}
}
