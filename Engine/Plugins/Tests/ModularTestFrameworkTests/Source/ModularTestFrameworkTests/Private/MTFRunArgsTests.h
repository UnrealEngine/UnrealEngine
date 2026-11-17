// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularTest.h"

#include "MTFRunArgsTests.generated.h"

// Checks of the ModularTest.Run / Mount console args: plugin names, -ModularTest.Filter, RunCount, TestDependencies and ListTestOrder, and the warning for an unknown flag. No test runs.
UCLASS()
class UMTFRunArgs_Parse : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of -ModularTest.KeepRunArgs: off by default, every -flag kept in order, values with blanks quoted again, and no warning for unknown flags. No test runs.
UCLASS()
class UMTFRunArgs_KeepRunArgs : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};
