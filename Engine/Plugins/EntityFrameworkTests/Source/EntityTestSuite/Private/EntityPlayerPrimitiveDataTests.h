// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "EntityTestSuite.test_player_primitive_data_component.gen.h"
#include "EntityTestSuite.test_player_primitive_data_mesh_component.gen.h"
#include "EntityTestSuite.test_player_primitive_data_payload.gen.h"
#include "MeshEntityComponent.h"
#include "Player/VersePlayerPrimitiveDataContext.h"

namespace verse
{

class test_player_primitive_data_mesh_component : public mesh_component
{
	TEST_PLAYER_PRIMITIVE_DATA_MESH_COMPONENT_DEF();
};

class test_player_primitive_data_payload : public player_primitive_data_payload
{
	TEST_PLAYER_PRIMITIVE_DATA_PAYLOAD_DEF();

public:
	// Verse fields, replicated to the clients with the payload.
	TVal<double> Red;
	TVal<double> Green;
	TVal<double> Blue;
};

// The Verse half of this class owns the subscription, the invalidation and the compute callback;
// this native half only counts the callbacks, which lets the spec assert the server never computes.
class test_player_primitive_data_component : public component
{
	TEST_PLAYER_PRIMITIVE_DATA_COMPONENT_DEF();

public:
	int32 Cpp_ComputeCount = 0;

	// Verse API
	void OnComputed()
	{
		++Cpp_ComputeCount;
	}
};

} // namespace verse
