// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ModularTestSuite.h"
#include "GFPTestSuite.generated.h"

enum class EGameFeatureTargetState : uint8;

/**
 * Test suite that manages GFP lifecycle. Activates the named GFP (and its
 * dependency chain) during SetupTestSuite and terminates them in reverse
 * order during TeardownTestSuite.
 *
 * Also provides per-test GFP leak detection via OnBeforeTest/OnAfterTest.
 * Package leaks are captured from the log and attributed to the test that
 * caused them.
 *
 * Subclass this and override GetRequiredGFPName to return the plugin name.
 * Override GetRequiredGFPState to change the target state (default: Active).
 */
UCLASS(Abstract, Blueprintable, BlueprintType, MinimalAPI)
class UGFPTestSuite : public UModularTestSuite
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintNativeEvent, Category = "Modular Test Suite")
	MODULARTESTGFP_API FString GetRequiredGFPName() const;

	UFUNCTION(BlueprintNativeEvent, Category = "Modular Test Suite")
	MODULARTESTGFP_API EGameFeatureTargetState GetRequiredGFPState() const;

	MODULARTESTGFP_API virtual void SetupTestSuite_Implementation() override;
	MODULARTESTGFP_API virtual bool IsSetupTestSuiteComplete_Implementation() override;
	MODULARTESTGFP_API virtual void TeardownTestSuite_Implementation() override;
	MODULARTESTGFP_API virtual bool IsTeardownTestSuiteComplete_Implementation() override;

	MODULARTESTGFP_API virtual void OnBeforeTest(class UModularTest* Test) override;
	MODULARTESTGFP_API virtual void OnAfterTest(class UModularTest* Test) override;

private:
	void TerminateNext(int32 Index);
	void TakeGFPSnapshot();
	void RunGFPCleanupChecks();
	void RunPostTeardownCleanup();

	TArray<FString> IgnoredLeakRoots;
	TArray<FString> DepURLs;
	TSet<FString> GFPSnapshot;
	bool bSetupDone = false;
	bool bTeardownDone = false;
	bool bCleanupDone = false;

	struct FLeakedPackageCapture;
	TSharedPtr<FLeakedPackageCapture> LeakCapture;
};
