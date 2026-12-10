// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CurveTableEditorCommands.h"

#include "Framework/Commands/InputChord.h"
#include "Framework/Commands/UICommandInfo.h"

#define LOCTEXT_NAMESPACE "CurveTableEditorCommands"

void FCurveTableEditorCommands::RegisterCommands()
{
	UI_COMMAND(CurveViewToggle, "Curve View", "Changes the view of the curve table from grid to curve view.", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(AppendKeyColumn, "Append Key Column", "Append a new column to the curve table.\nEvery Curve or Table Row will have a new key appended.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(DeleteSelectedCurves, "Delete Curves", "Deleted the selected curve rows.", EUserInterfaceActionType::None, FInputChord());
	UI_COMMAND(RenameSelectedCurve, "Rename Curve", "Rename the selected curve row.", EUserInterfaceActionType::None, FInputChord());
	UI_COMMAND(MoveSelectedCurvesUp, "Move Up", "Move the selected curve rows up by one row.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(MoveSelectedCurvesDown, "Move Down", "Move the selected curve rows down by one row.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(MoveSelectedCurvesToTop, "Move to Top", "Move the selected curve rows to the top of the table.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(MoveSelectedCurvesToBottom, "Move to Bottom", "Move the selected curve rows to the bottom of the table.", EUserInterfaceActionType::Button, FInputChord());
}

#undef LOCTEXT_NAMESPACE
