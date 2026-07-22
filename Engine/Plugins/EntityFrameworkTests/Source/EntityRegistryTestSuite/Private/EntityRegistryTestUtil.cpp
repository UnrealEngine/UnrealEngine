// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityRegistryTestUtil.h"
#include "EntityRegistryTestSuite.entity_registry_test_entity.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_not_used_test_entity.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_test_component.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_other_test_component.gen.ipp"
#include "EntityRegistryTestSuite.entity_registry_unused_test_component.gen.ipp"

namespace verse
{
	ENTITY_REGISTRY_TEST_ENTITY_IMPL()
	ENTITY_REGISTRY_NOT_USED_TEST_ENTITY_IMPL()
	ENTITY_REGISTRY_TEST_COMPONENT_IMPL()
	ENTITY_REGISTRY_OTHER_TEST_COMPONENT_IMPL()
	ENTITY_REGISTRY_UNUSED_TEST_COMPONENT_IMPL()
}
