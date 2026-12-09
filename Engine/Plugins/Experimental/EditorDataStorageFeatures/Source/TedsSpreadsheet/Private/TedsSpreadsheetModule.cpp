// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "TedsSpreadsheetCommands.h"

class FTedsSpreadsheetModule : public IModuleInterface
{
public:

	virtual void StartupModule() override
	{
		UE::Editor::DataStorage::FTedsSpreadsheetCommands::Register();
	}

	virtual void ShutdownModule() override
	{
		UE::Editor::DataStorage::FTedsSpreadsheetCommands::Unregister();
	}
};

IMPLEMENT_MODULE(FTedsSpreadsheetModule, TedsSpreadsheet);
