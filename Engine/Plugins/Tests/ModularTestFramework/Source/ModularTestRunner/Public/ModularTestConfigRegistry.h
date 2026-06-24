// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularTestDiscovery.h"

class IPlugin;

#if WITH_MODULAR_TEST_RUNNER

class FModularTestConfigRegistry
{
public:
	MODULARTESTRUNNER_API static FModularTestConfigRegistry& Get();

	MODULARTESTRUNNER_API void EnsureBuilt();
	MODULARTESTRUNNER_API void Invalidate();

	// Pointers invalidated by the next Invalidate().
	MODULARTESTRUNNER_API const FModularTestConfig* FindByParentPlugin(const FString& ParentName);
	MODULARTESTRUNNER_API const TMap<FString, FModularTestConfig>& AllByParent();

	~FModularTestConfigRegistry();

private:
	FModularTestConfigRegistry() = default;
	FModularTestConfigRegistry(const FModularTestConfigRegistry&) = delete;
	FModularTestConfigRegistry& operator=(const FModularTestConfigRegistry&) = delete;

	void RebuildIndexes();
	void HookPluginManager();
	void UnhookPluginManager();
	void OnPluginEvent(IPlugin& Plugin);

	bool bBuilt = false;
	bool bBuilding = false;
	bool bInvalidateRequested = false;
	bool bPluginHooksActive = false;

	TMap<FString, FModularTestConfig> ByParent;
};

#endif // WITH_MODULAR_TEST_RUNNER
