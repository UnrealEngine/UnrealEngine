// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityTestSuite.test_property_changed_mesh_component.gen.h"
#include "MeshEntityComponent.h"

namespace verse
{

class test_property_changed_mesh_component : public mesh_component
{
	TEST_PROPERTY_CHANGED_MESH_COMPONENT_DEF();
};

} // namespace verse
