// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Materials/Translation/MaterialTranslationTesting.h"

// Helpers of the engine's own translation tests, besides the public ones (see MaterialTranslationTesting.h).
namespace UE::MaterialTranslationTests
{
	// Adds a custom output expression to the material that calls BuildFunction when built, letting a test emit values no
	// material expression emits, such as tuples.
	void AddTestOutput(UMaterial& Material, TFunction<void(FMaterialEmitter&)> BuildFunction);

	// Checks that the template parameter Name the HLSL lowering generated is exactly Expected, reporting the actual value
	// on mismatch. Returns whether it is.
	bool TestShaderParameter(FAutomationTestBase& Test, const FTranslation& Translation, const TCHAR* Name, const TCHAR* Expected);
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
