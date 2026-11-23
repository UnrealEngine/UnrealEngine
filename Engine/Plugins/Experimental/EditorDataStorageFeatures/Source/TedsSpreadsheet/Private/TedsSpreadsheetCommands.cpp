// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsSpreadsheetCommands.h"

#include "Framework/Commands/InputChord.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "TedsSpreadsheetCommands"

namespace UE::Editor::DataStorage
{
	FTedsSpreadsheetCommands::FTedsSpreadsheetCommands()
		: TCommands<FTedsSpreadsheetCommands>(
			TEXT("TedsSpreadsheet"),
			LOCTEXT("TedsSpreadsheetContext", "Spreadsheet"),
			TEXT("MainFrame"),
			FAppStyle::GetAppStyleSetName())
	{
	}

	void FTedsSpreadsheetCommands::RegisterCommands()
	{
		UI_COMMAND(Save, "Save", "Saves the dirty packages that contain the spreadsheet's rows",
			EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::S));
	}
}

#undef LOCTEXT_NAMESPACE
