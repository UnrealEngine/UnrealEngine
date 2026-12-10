// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/PlatformMisc.h"
#include "Logging/LogSuppressionInterface.h"
#include "Misc/CommandLine.h"
#include "Modules/ModuleManager.h"
#include "TestCommon/Initialization.h"

#include "MassEntityLLTFixture.h"

#include "TestHarness.h"

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	FCommandLine::Append(TEXT(" -nullrhi -unattended -LogCmds=\"global Fatal, LogMass Log, LogMassEntity Log\""));

	// We need to re-process the command line because of the Append above to have it take affect
	FLogSuppressionInterface::Get().ProcessConfigAndCommandLine();

	FPlatformMisc::EngineDir();

	InitAll(true, true);

	for (const FName ModuleToLoad : {TEXT("MassEntity")})
	{
		FModuleManager::Get().LoadModule(ModuleToLoad);
	}
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
}

namespace UE::Mass::LLT
{

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Entity::CreateEntityManager", "[Mass][Entity][Smoke]")
{
	REQUIRE(EntityManager);
	// Verify fixture initialization succeeded by checking that entity operations work
	FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
	CHECK(EntityManager->IsEntityValid(Entity));
}

} // namespace UE::Mass::LLT
