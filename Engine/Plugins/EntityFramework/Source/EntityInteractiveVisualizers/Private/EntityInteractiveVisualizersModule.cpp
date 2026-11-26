// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentVisualizers/DefaultComponentIcon.h"
#include "ComponentVisualizers/EntityComponentVisualizerProviders.h"
#include "EntityEditorStyle.h"
#include "Modules/ModuleManager.h"

class FEntityInteractiveVisualizersModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Registers the style holding the Entity Icons show flag's menu icon.
		FEntityEditorStyle::Get();

		UE::InteractiveVisualizers::Entity::RegisterEntityComponentVisualizerProviders();
	}

	virtual void ShutdownModule() override
	{
		UE::InteractiveVisualizers::Entity::ShutdownDefaultComponentIcons();
		UE::InteractiveVisualizers::Entity::UnregisterEntityComponentVisualizerProviders();
	}
};

IMPLEMENT_MODULE(FEntityInteractiveVisualizersModule, EntityInteractiveVisualizers);
