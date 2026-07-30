// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentVisualizers/EntityComponentVisualizerProviders.h"
#include "Modules/ModuleManager.h"

class FEntityInteractiveVisualizersModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::EntityInteractiveVisualizers::RegisterEntityComponentVisualizerProviders();
	}

	virtual void ShutdownModule() override
	{
		UE::EntityInteractiveVisualizers::UnregisterEntityComponentVisualizerProviders();
	}
};

IMPLEMENT_MODULE(FEntityInteractiveVisualizersModule, EntityInteractiveVisualizers);
