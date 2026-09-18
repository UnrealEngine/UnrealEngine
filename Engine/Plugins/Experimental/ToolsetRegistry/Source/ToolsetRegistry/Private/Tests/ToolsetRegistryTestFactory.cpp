// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/ToolsetRegistryTestFactory.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ToolsetRegistry
{
	void FToolsetRegistryTestFactory::CleanupUnloadingObjectsForTesting(
		FToolsetRegistry& Registry, TArrayView<UObject*> UnloadingObjects)
	{
		Registry.OnCleanupUnloadingObjects(UnloadingObjects);
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS

