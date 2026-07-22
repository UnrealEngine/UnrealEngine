// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Component.h"

#include "EntityTestSuite.test_preload_component.gen.h"

namespace verse
{

class test_preload_component : public component
{
	TEST_PRELOAD_COMPONENT_DEF()

public:
	test_preload_component();
};

} // verse
