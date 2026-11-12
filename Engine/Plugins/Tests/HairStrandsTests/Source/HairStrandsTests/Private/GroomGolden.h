// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"

class FAutomationTestBase;
class UGroomAsset;
class UGroomBindingAsset;

namespace UE::Groom::Test
{
	/**
	 * Summarizes the in-memory (no DDC) build of Groom and Binding, compares it to TestData/Golden/<Name>.json, and checks the assets' own
	 * platform data headers match the in-memory build (stale DDC, orchestration drift). -GroomUpdateGolden writes the golden instead.
	 */
	void CheckGolden(FAutomationTestBase& Test, const FString& Name, UGroomAsset& Groom, UGroomBindingAsset* Binding = nullptr);
}

#endif // WITH_DEV_AUTOMATION_TESTS
