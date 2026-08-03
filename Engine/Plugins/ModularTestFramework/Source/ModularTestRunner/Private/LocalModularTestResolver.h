// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IModularTestResolver.h"
#include "Templates/UnrealTemplate.h"

#if WITH_MODULAR_TEST_RUNNER

class FLocalModularTestResolver : public IModularTestResolver
{
public:
	virtual int32 GetPriority() const override { return 0; }
	virtual void ResolvePluginTestConfigs(TConstArrayView<FModularTestUnresolvedPluginRef> PluginsToResolve, TFunction<void(TArray<FModularTestResolvedConfigResult>)> OnComplete) override;
	virtual void ResolvePlugins(TConstArrayView<FModularTestUnresolvedPluginRef> PluginsToResolve, TFunction<void(TArray<FModularTestResolvedPluginResult>)> OnComplete) override;
};

#endif // WITH_MODULAR_TEST_RUNNER
