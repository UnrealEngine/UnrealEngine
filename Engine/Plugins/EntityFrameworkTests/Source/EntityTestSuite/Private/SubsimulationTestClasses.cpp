// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "SubsimulationTestClasses.h"

#include "EntityReplicationUtil.h"
#include "ReplicationEntityComponent.h"

#include "Engine/World.h"

#include "EntityTestSuite.test_task_entity.gen.ipp"
#include "EntityTestSuite.test_sim_entity.gen.ipp"

namespace verse 
{

//------------------------------------------------------------------------

TEST_TASK_ENTITY_IMPL()

void test_task_entity::NativeIncrementer()
{
	if (Increment)
	{
		*(Increment) += 1;
	}
}

//------------------------------------------------------------------------

TEST_SIM_ENTITY_IMPL()

void test_sim_entity::NativeIncrementer()
{
	if (Increment)
	{
		*(Increment) += 1;
	}
}

} // end namespace verse

