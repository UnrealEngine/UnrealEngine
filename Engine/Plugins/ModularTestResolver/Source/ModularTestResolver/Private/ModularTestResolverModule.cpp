// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "IModularTestResolver.h"

const FName IModularTestResolver::FeatureName(TEXT("ModularTestResolver"));

void IModularTestResolver::ResolvePlugins(TConstArrayView<FModularTestUnresolvedPluginRef> PluginsToResolve, TFunction<void(TArray<FModularTestResolvedPluginResult>)> OnComplete, TFunction<bool()> IsCancelled)
{
	if (IsCancelled && IsCancelled())
	{
		OnComplete({});
		return;
	}

	ResolvePlugins(PluginsToResolve, MoveTemp(OnComplete));
}

class FModularTestResolverModule : public IModuleInterface
{
};

IMPLEMENT_MODULE(FModularTestResolverModule, ModularTestResolver)
