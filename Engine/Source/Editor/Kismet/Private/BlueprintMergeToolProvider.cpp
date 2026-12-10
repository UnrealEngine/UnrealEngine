// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
