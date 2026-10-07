// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"
#include "ToolsetRegistry/Tests/TestAssetSandbox.h"

namespace UMGToolSetTest
{
	const auto Flags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;

	/** The sandbox's name, which names its mounted root. */
	constexpr const TCHAR* SandboxName = TEXT("UMGToolSetTest");

	/** Folder, with a trailing slash, that test assets are created in while a mount point is registered. */
	static const FString TestMountPoint = FString(TEXT("/")) + SandboxName + TEXT("/");

	inline TUniquePtr<FTestAssetSandbox>& TestSandbox()
	{
		static TUniquePtr<FTestAssetSandbox> Sandbox;
		return Sandbox;
	}

	/** Mounts TestMountPoint as a fresh sandbox for test assets. */
	inline void RegisterTestMountPoint()
	{
		TestSandbox().Reset();
		TestSandbox() = MakeUnique<FTestAssetSandbox>(SandboxName);
	}

	/** Deletes the sandbox's assets and unmounts it. */
	inline void UnregisterTestMountPoint()
	{
		TestSandbox().Reset();
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
