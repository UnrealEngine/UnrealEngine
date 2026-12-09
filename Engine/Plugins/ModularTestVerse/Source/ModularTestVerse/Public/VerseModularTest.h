// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ModularTest.h"
#include "ModularTestSuite.h"
#include "UObject/StrongObjectPtr.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseModularTest.generated.h"

/**
 * Test suite that manages Verse execution context.
 * Creates a ContentScope in SetupTestSuite that stays alive for the entire
 * bucket so individual Verse tests can use <suspends> in OnSetup/OnTeardown.
 */
UCLASS(MinimalAPI)
class UVerseTestSuite : public UModularTestSuite
{
	GENERATED_BODY()

public:
	MODULARTESTVERSE_API void SetupTestSuite_Implementation() override;
	MODULARTESTVERSE_API void TeardownTestSuite_Implementation() override;
	MODULARTESTVERSE_API EMTFTestContext GetSupportedContexts_Implementation() const override;

	/**
	 * A Verse runtime error terminates the content scope it runs under, which is this suite's, so the task that raised
	 * it never completes. Returns false while the scope is live. Otherwise finishes the termination (pops the guard, so
	 * the terminated task group shuts down), gives the scope a new task group, pushes the guard again and returns true.
	 */
	MODULARTESTVERSE_API bool RecoverTerminatedContentScope();

private:
	void HoldTaskGroup();

	TSharedPtr<verse::FContentScope> ContentScope;
	TOptional<verse::FContentScopeGuard> ContentScopeGuard;

	// On the Blueprint VM a terminated scope shuts its task group down when the last guard pops, through a raw pointer
	// that relies on GC not running while a guard is active. This suite's guard lives across ticks, so the suite holds
	// the task group. Unused on the Verse VM, whose task groups are not UObjects.
	TStrongObjectPtr<UObject> HeldTaskGroup;
};

/**
 * Base class for Verse test classes. Serves as the @import_as target
 * for the VNI bridge (verse_modular_test). Overrides GetTestSuite
 * to return UVerseTestSuite which manages the Verse ContentScope.
 */
UCLASS(Abstract, Blueprintable, BlueprintType, MinimalAPI)
class UVerseModularTest : public UModularTest
{
	GENERATED_BODY()

public:
	MODULARTESTVERSE_API TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
};
