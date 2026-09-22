// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_MODULAR_TEST_RUNNER

enum class EModularTestGFPResolveResult : uint8
{
	Success,
	PluginNotFound,
	NotAGameFeaturePlugin,
	NotAllowed
};

EModularTestGFPResolveResult ResolveGFPURL(const FString& PluginName, FString& OutPluginURL);
TArray<FString> BuildGFPDependencySet(const FString& PluginURL);

#endif // WITH_MODULAR_TEST_RUNNER
