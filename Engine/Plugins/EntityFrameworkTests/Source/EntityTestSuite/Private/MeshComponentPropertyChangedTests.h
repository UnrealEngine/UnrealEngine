// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
