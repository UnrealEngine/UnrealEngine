// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ModularTest.h"

#include "MTFResultPropertiesTests.generated.h"

// The property list a test result carries: set, replace, order, key cleanup, reset and the text the runner logs.
UCLASS()
class UMTFResultProperties_ListAndText : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// A running test sets properties through its own method and through the running-test function, and the executor's per-test reset (ClearDiagnostics) empties them.
UCLASS()
class UMTFResultProperties_RunningTest : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};
