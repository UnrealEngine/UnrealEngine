// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularTest.h"
#include "MTFAssertionParitySelfTests.generated.h"

// Each FAutomation-named assertion on UModularTest fails a probe instance when its condition is false and leaves it clean when true.
UCLASS()
class USelfTest_AssertionParity : public UModularTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// The FAutomation-shaped expected-error and expected-message overloads drop and tally matching records on a probe instance.
UCLASS()
class USelfTest_ExpectedMessageParity : public UModularTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
