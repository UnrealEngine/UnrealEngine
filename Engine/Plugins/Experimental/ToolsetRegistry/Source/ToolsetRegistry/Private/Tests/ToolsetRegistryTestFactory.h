// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

#include "ToolsetRegistry/ToolsetRegistry.h"

namespace UE::ToolsetRegistry
{
	// Factory for tests that need an isolated FToolsetRegistry. Do not use in non-test code.
	struct FToolsetRegistryTestFactory
	{
		static TSharedPtr<FToolsetRegistry> CreateForTesting()
		{
			return TSharedPtr<FToolsetRegistry>(new FToolsetRegistry());
		}
	};
}
