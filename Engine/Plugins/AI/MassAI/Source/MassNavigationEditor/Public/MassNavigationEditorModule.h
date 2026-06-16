// Copyright Epic Games, Inc. All Rights Reserved.

#pragma  once

#include "Modules/ModuleManager.h"
#include "Toolkits/IToolkitHost.h"
#include "Toolkits/AssetEditorToolkit.h"


class IMassNavigationEditor;

class FMassNavigationEditorModule : public IModuleInterface
{
public:
	// Begin IModuleInterface
	MASSNAVIGATIONEDITOR_API virtual void StartupModule() override;
	MASSNAVIGATIONEDITOR_API virtual void ShutdownModule() override;
	// End IModuleInterface

private:
};
