// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"
#include "SimulationEntity.h"
#include "UObject/CoreNetTypes.h"
//#include "UObject/ObjectKey.h"

#include "EntityTestSuite.test_task_entity.gen.h"
#include "EntityTestSuite.test_sim_entity.gen.h"

namespace verse 
{

//------------------------------------------------------------------------
class test_task_entity : public entity
{
	TEST_TASK_ENTITY_DEF();

public:

	// Increments the member var
	ENTITYTESTSUITE_API void NativeIncrementer();

	int32* Increment = nullptr;

	// Really just used to stop verse from warning us there is no exit in the verse code
	verse::TPtr<bool> bShouldStopTask = false;
};

//------------------------------------------------------------------------
// Just like the above entity, but parented to the sim instead
class test_sim_entity : public simulation_entity
{
	TEST_SIM_ENTITY_DEF();

public:

	// Increments the member var
	ENTITYTESTSUITE_API void NativeIncrementer();

	int32* Increment = nullptr;

	// Really just used to stop verse from warning us there is no exit in the verse code
	verse::TPtr<bool> bShouldStopTask = false;
};

} // end namespace verse