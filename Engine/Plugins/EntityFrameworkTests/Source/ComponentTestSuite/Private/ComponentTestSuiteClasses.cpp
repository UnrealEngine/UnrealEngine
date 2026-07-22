// Copyright Epic Games, Inc. All Rights Reserved.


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
