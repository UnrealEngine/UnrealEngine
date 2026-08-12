// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModularTest.h"
#include "ModularTestSuite.h"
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

private:
	TSharedPtr<verse::FContentScope> ContentScope;
	TOptional<verse::FContentScopeGuard> ContentScopeGuard;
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
