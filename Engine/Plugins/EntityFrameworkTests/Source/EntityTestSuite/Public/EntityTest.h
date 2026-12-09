// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"

#include "EntityTestSuite.test_preload_component.gen.h"
#include "EntityTestSuite.test_entity_suite_component.gen.h"

namespace verse
{

class test_preload_component : public component
{
	TEST_PRELOAD_COMPONENT_DEF()

public:
	test_preload_component();
};

class test_entity_suite_component : public component
{
	TEST_ENTITY_SUITE_COMPONENT_DEF()
};

} // verse
