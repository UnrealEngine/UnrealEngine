// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "IModularTestResolver.h"

const FName IModularTestResolver::FeatureName(TEXT("ModularTestResolver"));

class FModularTestResolverModule : public IModuleInterface
{
};

IMPLEMENT_MODULE(FModularTestResolverModule, ModularTestResolver)
