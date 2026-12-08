// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularSpec.h"
#include "ModularTest.h"
#include "ModularTestSharedCompanionSelfTests.generated.h"

// Pins shared-companion ownership at the pure computation layer, where a mis-elected owner silently drops tests.
UCLASS()
class USelfTest_SharedCompanionClaims_Spec : public UModularSpec
{
	GENERATED_BODY()
public:
	void Define() override;
};

// Shares one display name with its subclass only while a spec asks, so the live run registers each under its own.
UCLASS()
class USelfTest_NameClashFirst : public UModularTest
{
	GENERATED_BODY()
public:
	static bool bShareDisplayName;

	FText GetDisplayName_Implementation() const override;
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class USelfTest_NameClashSecond : public USelfTest_NameClashFirst
{
	GENERATED_BODY()
};
