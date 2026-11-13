// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Debug/DebugTypes.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"

namespace UE::Editor::DataStorage::Queries
{
	struct FDirectContextEnvironment;

	class FDebugManagementContextCapability : public ImplementsContextCapability<DebugManagement>
	{
	public:
		static void EnableDebugOptions(FDirectContextEnvironment& Environment, EDebugOptions Options);
		static void DisableDebugOptions(FDirectContextEnvironment& Environment, EDebugOptions Options);
		static bool AreDebugOptionsEnabled(const FDirectContextEnvironment& Environment, EDebugOptions Options);
	};
} // namespace UE::Editor::DataStorage::Queries
