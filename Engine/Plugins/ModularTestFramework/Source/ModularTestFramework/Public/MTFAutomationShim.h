// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#if WITH_MODULAR_TEST_RUNNER

/**
 * FAutomationTestBase shim owned by UModularTest / UModularTestSuite. The base ctor
 * auto-registers with FAutomationTestFramework's singleton; this ctor unregisters
 * because the executor dispatches via its own registry. Flags arrive pre-translated
 * and aren't read again post-unregister.
 */
class FMTFAutomationShim : public FAutomationTestBase
{
public:
	FMTFAutomationShim(const FString& InName, EAutomationTestFlags InFlags)
		: FAutomationTestBase(InName, /*bComplex*/ false)
		, Flags(InFlags)
	{
		FAutomationTestFramework::Get().UnregisterAutomationTest(TestName);
	}

	virtual EAutomationTestFlags GetTestFlags() const override { return Flags; }
	virtual FString GetBeautifiedTestName() const override { return TestName; }
	virtual uint32 GetRequiredDeviceNum() const override { return 1; }

	virtual void GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const override
	{
		checkNoEntry();
	}

	virtual bool RunTest(const FString& Parameters) override
	{
		checkNoEntry();
		return false;
	}

	const FAutomationTestExecutionInfo& GetExecutionInfoRef() const { return ExecutionInfo; }

	void FinalizeForReporting(bool bInSuccessful, double InDuration)
	{
		ExecutionInfo.bSuccessful = bInSuccessful;
		ExecutionInfo.Duration = InDuration;
	}

private:
	EAutomationTestFlags Flags;
};

#else // !WITH_MODULAR_TEST_RUNNER

class FMTFAutomationShim
{
};

#endif // WITH_MODULAR_TEST_RUNNER
