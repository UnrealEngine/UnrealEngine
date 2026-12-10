// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"

#include "ComponentTestSuite.entity_metadata_test_key_component.gen.h"
#include "ComponentTestSuite.entity_metadata_test_key_component_a.gen.h"
#include "ComponentTestSuite.entity_metadata_test_key_component_b.gen.h"
#include "ComponentTestSuite.entity_metadata_test_other_key_component.gen.h"

namespace verse
{

/** The base of the key components of the entity metadata tests: the base and the classes derived from it share one component key type. */
class entity_metadata_test_key_component : public component
{
	ENTITY_METADATA_TEST_KEY_COMPONENT_DEF()
};

class entity_metadata_test_key_component_a : public entity_metadata_test_key_component
{
	ENTITY_METADATA_TEST_KEY_COMPONENT_A_DEF()
};

class entity_metadata_test_key_component_b : public entity_metadata_test_key_component
{
	ENTITY_METADATA_TEST_KEY_COMPONENT_B_DEF()
};

/** A component of a key type of its own, with no value, for the entity metadata tests. */
class entity_metadata_test_other_key_component : public component
{
	ENTITY_METADATA_TEST_OTHER_KEY_COMPONENT_DEF()
};

}
