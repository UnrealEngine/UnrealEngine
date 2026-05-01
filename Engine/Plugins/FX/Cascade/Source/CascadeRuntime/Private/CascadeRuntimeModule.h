// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

class FCascadeRuntimeModule : public IModuleInterface
{
public:
	//~ BEGIN IModuleInterface Impl
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ END IModuleInterface Impl
};

