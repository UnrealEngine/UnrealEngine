// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorAccessibilityGuideSubsystem.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

class FEditorAccessibilityGuideModule : public IModuleInterface
{
public:
	void StartupModule() override
	{
		// Requires LoadingPhase = PostEngineInit in the .uplugin so ToolsetRegistry is initialized before registration.
		UToolsetRegistry::RegisterToolsetClass(UEditorAccessibilityGuideSubsystem::StaticClass());
	}

	void ShutdownModule() override
	{
		if (UToolsetRegistry::IsAvailable())
		{
			UToolsetRegistry::UnregisterToolsetClass(UEditorAccessibilityGuideSubsystem::StaticClass());
		}
	}
};

IMPLEMENT_MODULE(FEditorAccessibilityGuideModule, EditorAccessibilityGuide)
