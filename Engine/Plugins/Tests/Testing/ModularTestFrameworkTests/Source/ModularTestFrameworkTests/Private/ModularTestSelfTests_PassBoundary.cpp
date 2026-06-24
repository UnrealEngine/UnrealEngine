// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestSelfTests_PassBoundary.h"

void USelfTest_RunCountResetsState::RunTest_Implementation(UModularTestSuite* Suite)
{
	AssertTrue(TEXT("Test instance is fresh on entry (bAlreadyRan must be false)"), !bAlreadyRan);
	bAlreadyRan = true;
}
