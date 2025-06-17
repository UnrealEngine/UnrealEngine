// Copyright Epic Games, Inc. All Rights Reserved.
#include "TestCommon/CoreUtilities.h"
#include "TestCommon/CoreUObjectUtilities.h"
#include "Modules/ModuleManager.h"

#include <catch2/catch_test_macros.hpp>

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	InitTaskGraph();
	InitThreadPool(true);
#if WITH_COREUOBJECT
	InitCoreUObject();
#endif

	FModuleManager::LoadModulePtr<IModuleInterface>(TEXT("GlobalConfigurationData"));
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
#if WITH_COREUOBJECT
	CleanupCoreUObject();
#endif
	CleanupThreadPool();
	CleanupTaskGraph();
}
