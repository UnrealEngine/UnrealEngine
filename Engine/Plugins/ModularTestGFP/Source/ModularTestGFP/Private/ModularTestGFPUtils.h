// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
