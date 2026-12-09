// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"

#include "ComponentTestSuite.test_component_key_component_a.gen.h"
#include "ComponentTestSuite.test_component_key_component_b.gen.h"
#include "ComponentTestSuite.test_component_key_component_base.gen.h"

namespace verse 
{

class test_component_key_component_base : public component
{
	TEST_COMPONENT_KEY_COMPONENT_BASE_DEF()
};

class test_component_key_component_a : public test_component_key_component_base
{
	TEST_COMPONENT_KEY_COMPONENT_A_DEF()
};

class test_component_key_component_b : public test_component_key_component_base
{
	TEST_COMPONENT_KEY_COMPONENT_B_DEF()
};

}