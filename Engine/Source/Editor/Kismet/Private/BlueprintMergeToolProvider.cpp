// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintMergeToolProvider.h"
#include "Modules/ModuleManager.h"

namespace
{
	IBlueprintMergeToolProvider* GBlueprintMergeToolProvider = nullptr;
}

void IBlueprintMergeToolProvider::Set(IBlueprintMergeToolProvider* InProvider)
{
	GBlueprintMergeToolProvider = InProvider;
}

IBlueprintMergeToolProvider* IBlueprintMergeToolProvider::Get()
{
	FModuleManager::Get().LoadModule(TEXT("Merge"));
	return GBlueprintMergeToolProvider;
}
