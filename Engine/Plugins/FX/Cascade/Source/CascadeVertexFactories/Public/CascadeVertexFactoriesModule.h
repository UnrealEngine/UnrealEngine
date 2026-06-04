// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

/**
 * Cascade vertex factories module interface. Loads at PostConfigInit so vertex
 * factory types are registered before the main CascadeRuntime module starts up.
 */
class ICascadeVertexFactoriesModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{}
	virtual void ShutdownModule() override
	{}
};
