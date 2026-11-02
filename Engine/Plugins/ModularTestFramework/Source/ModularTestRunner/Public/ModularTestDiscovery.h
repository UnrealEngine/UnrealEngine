// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"
#include "Misc/Optional.h"
#include "ModularTestConfig.h"
#include "Templates/SharedPointer.h"

class UModularTest;

#if WITH_MODULAR_TEST_RUNNER

struct FModularTestDiscovery
{
	MODULARTESTRUNNER_API static TMap<FString, FModularTestConfig> FindAllTestConfigs();
	MODULARTESTRUNNER_API static TOptional<FModularTestConfig> FindTestConfigFor(const FString& TargetName);
	MODULARTESTRUNNER_API static TOptional<FModularTestConfig> LoadTestConfigFromFile(const FString& AbsPath);

	MODULARTESTRUNNER_API static bool ParseEntriesArrayForTest(const TArray<TSharedPtr<FJsonValue>>& Values, const FString& SourceLabel, FModularTestConfig& OutConfig);
	MODULARTESTRUNNER_API static bool ParseTestConfigValueForTest(const TSharedPtr<FJsonValue>& Value, const FString& SourceLabel, FModularTestConfig& OutConfig);

	static void DiscoverBlueprintTests(const FString& TestCompanionPluginName, const FString& PluginUnderTestName);
	static void DiscoverCppTests(const FString& TestCompanionPluginName, const FString& PluginUnderTestName, const TArray<UClass*>& AllTestClasses);
	static void DiscoverPythonTests(const FString& TestCompanionPluginName, const FString& PluginUnderTestName);
	static TArray<FString> FindPythonTestFiles(const FString& TestCompanionPluginName);

private:
	static TMap<FString, FDateTime>& GetPythonExecutionTimestamps();
};

#endif // WITH_MODULAR_TEST_RUNNER
