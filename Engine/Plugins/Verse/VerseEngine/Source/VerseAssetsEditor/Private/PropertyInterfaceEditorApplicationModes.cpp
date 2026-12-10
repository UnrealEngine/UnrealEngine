// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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