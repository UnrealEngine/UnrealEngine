// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularTestToolsetTypes.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ModularTestToolset.generated.h"

/**
 * EDA toolset for authoring Modular Test Framework tests.
 *
 * This toolset does not duplicate UAutomationTestToolset (list/run/status/
 * abort) which handles test discovery and execution via FAutomationTestFramework.
 */
UCLASS(MinimalAPI)
class UModularTestToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * List every plugin that declares a TestConfig block in its .uplugin descriptor.
	 *
	 * @param NameFilter Optional case-insensitive substring matched against both
	 *                   OwningPluginName and TestCompanionName. An entry is kept if
	 *                   either contains the substring. Empty string (default) returns all.
	 * @return One entry per test-enabled plugin, with both the owner (declaring) plugin
	 *         and its test companion.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable), Category = "ModularTestFramework")
	static TArray<FModularTestFrameworkPluginInfo> ListPlugins(const FString& NameFilter = TEXT(""));

	/**
	 * Resolve the on-disk layout for a test companion plugin.
	 *
	 * @param TestCompanionPluginName Companion plugin name.
	 * @return Layout fields populated only when bFound is true.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable), Category = "ModularTestFramework")
	static FModularTestFrameworkPluginLayout GetPluginLayout(const FString& TestCompanionPluginName);

	/**
	 * Call this to refresh the test list, especially when adding new tests.
	 * @param TestCompanionPluginName Companion plugin name. Refresh all plugins if empty.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable), Category = "ModularTestFramework")
	static void RefreshTests(const FString& TestCompanionPluginName);

	/**
	 * Return UModularTestSuite's UClass and the list of UFunctions subclasses are meant to override.
	 *
	 * @return The UClass for UModularTestSuite and its overridable methods.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable), Category = "ModularTestFramework")
	static FModularTestFrameworkClassApi GetModularTestSuiteApi();

	/**
	 * Return UModularTest's UClass and the list of UFunctions subclasses are meant to override.
	 *
	 * @return The UClass for UModularTest and its overridable methods.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable), Category = "ModularTestFramework")
	static FModularTestFrameworkClassApi GetModularTestApi();

	/**
	 * Get UMTFE2ETest's UClass and overridable UFunctions.
	 *
	 * UMTFE2ETest is the base for end-to-end multi-process tests.
	 *
	 * Override the `_E2E` variants (RunTest_E2E, Setup_E2E, etc.), not the base
	 * Setup/RunTest/Teardown.
	 *
	 * Use GetE2ETestApi() for UMTFE2ETest subclasses, GetModularTestApi() otherwise.
	 * 
	 * @return The UClass for UMTFE2ETest and its overridable methods.
	 *         The returned list will include both the `_E2E` variants and the inherited base
	 *         methods.
	 */
	UFUNCTION(BlueprintCallable, meta = (AICallable), Category = "ModularTestFramework")
	static FModularTestFrameworkClassApi GetE2ETestApi();
};