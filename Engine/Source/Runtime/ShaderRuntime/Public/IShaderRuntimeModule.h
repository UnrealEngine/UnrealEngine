// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

class IShaderRuntimeModule : public IModuleInterface
{
public:
	static IShaderRuntimeModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IShaderRuntimeModule>("ShaderRuntime");
	}

	static bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded("ShaderRuntime");
	}	
};
