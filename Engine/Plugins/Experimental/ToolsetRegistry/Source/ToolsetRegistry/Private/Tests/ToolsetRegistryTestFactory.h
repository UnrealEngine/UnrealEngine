// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Templates/SharedPointer.h"

#include "ToolsetRegistry/ToolsetRegistry.h"

class UObject;

namespace UE::ToolsetRegistry
{
	// Factory for tests that need an isolated FToolsetRegistry. Do not use in non-test code.
	struct FToolsetRegistryTestFactory
	{
		static TSharedPtr<FToolsetRegistry> CreateForTesting()
		{
			return TSharedPtr<FToolsetRegistry>(new FToolsetRegistry());
		}

		// Exercise cleanup on an isolated registry without unloading objects or notifying other registries.
		static TOOLSETREGISTRY_API void CleanupUnloadingObjectsForTesting(
			FToolsetRegistry& Registry, TArrayView<UObject*> UnloadingObjects);
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
