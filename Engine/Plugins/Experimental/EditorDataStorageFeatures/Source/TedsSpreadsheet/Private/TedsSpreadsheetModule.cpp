// Copyright Epic Games, Inc. All Rights Reserved.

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
