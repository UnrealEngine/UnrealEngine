// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "Modules/ModuleInterface.h"
#include "EditorModeRegistry.h"
#include "EditorModeTedsViewportPicker.h"

class FTedsEverythingPickerModule : public IModuleInterface
{
public:

	virtual void StartupModule() override
	{
		FEditorModeRegistry::Get().RegisterMode<FEdModeTedsViewportPicker>(EM_TedsViewportPicker);
	}

	virtual void ShutdownModule() override
	{
		FEditorModeRegistry::Get().UnregisterMode(EM_TedsViewportPicker);
	}
};

IMPLEMENT_MODULE(FTedsEverythingPickerModule, TedsEverythingPicker);

