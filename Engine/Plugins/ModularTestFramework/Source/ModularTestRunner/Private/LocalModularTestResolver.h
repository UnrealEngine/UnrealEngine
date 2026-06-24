// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IModularTestResolver.h"
#include "Templates/UnrealTemplate.h"

#if WITH_MODULAR_TEST_RUNNER

class FLocalModularTestResolver : public IModularTestResolver
{
public:
	virtual int32 GetPriority() const override { return 0; }
	virtual TArray<FModularTestResolvedPluginResult> ResolvePlugins(TConstArrayView<FModularTestUnresolvedPluginRef> PluginsToResolve) override;
	virtual TArray<FModularTestResolvedConfigResult> ResolvePluginTestConfigs(TConstArrayView<FModularTestUnresolvedPluginRef> PluginsToResolve) override;
};

#endif // WITH_MODULAR_TEST_RUNNER
