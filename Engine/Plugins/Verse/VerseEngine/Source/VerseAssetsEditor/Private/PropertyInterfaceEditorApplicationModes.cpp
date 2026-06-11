// Copyright Epic Games, Inc. All Rights Reserved.

#include "PropertyInterfaceEditorApplicationModes.h"

#include "Internationalization/Internationalization.h"

// Mode constants
const FName FPropertyInterfaceEditorApplicationModes::VariableEditionMode("VariableEditionName");

FText FPropertyInterfaceEditorApplicationModes::GetLocalizedMode(const FName InMode)
{
	if (InMode == FPropertyInterfaceEditorApplicationModes::VariableEditionMode)
	{
		return NSLOCTEXT("PropertyInterfaceEditorModes", "VariableEditionMode", "VariableEdition");
	}
	return FText::GetEmpty();
}