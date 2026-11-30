// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityMetaDataTestComponents.h"

#include "ComponentTestSuite.entity_metadata_test_key_component.gen.ipp"
#include "ComponentTestSuite.entity_metadata_test_key_component_a.gen.ipp"
#include "ComponentTestSuite.entity_metadata_test_key_component_b.gen.ipp"
#include "ComponentTestSuite.entity_metadata_test_other_key_component.gen.ipp"

namespace verse
{
	ENTITY_METADATA_TEST_KEY_COMPONENT_IMPL()
	ENTITY_METADATA_TEST_KEY_COMPONENT_A_IMPL()
	ENTITY_METADATA_TEST_KEY_COMPONENT_B_IMPL()
	ENTITY_METADATA_TEST_OTHER_KEY_COMPONENT_IMPL()
}
