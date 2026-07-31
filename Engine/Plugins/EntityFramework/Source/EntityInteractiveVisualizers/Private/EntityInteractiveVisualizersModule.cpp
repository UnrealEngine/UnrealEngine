// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentVisualizers/EntityComponentVisualizerProviders.h"
#include "Modules/ModuleManager.h"

class FEntityInteractiveVisualizersModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::InteractiveVisualizers::Entity::RegisterEntityComponentVisualizerProviders();
	}

	virtual void ShutdownModule() override
	{
		UE::InteractiveVisualizers::Entity::UnregisterEntityComponentVisualizerProviders();
	}
};

IMPLEMENT_MODULE(FEntityInteractiveVisualizersModule, EntityInteractiveVisualizers);
