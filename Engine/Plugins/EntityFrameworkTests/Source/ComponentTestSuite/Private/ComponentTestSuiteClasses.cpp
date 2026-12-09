// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "ComponentTestSuiteClasses.h"

#include "ComponentTestSuite.test_component_key_component_a.gen.ipp"
#include "ComponentTestSuite.test_component_key_component_b.gen.ipp"
#include "ComponentTestSuite.test_component_key_component_base.gen.ipp"

namespace verse 
{
	TEST_COMPONENT_KEY_COMPONENT_BASE_IMPL()
	TEST_COMPONENT_KEY_COMPONENT_A_IMPL()
	TEST_COMPONENT_KEY_COMPONENT_B_IMPL()
}
