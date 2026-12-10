// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
