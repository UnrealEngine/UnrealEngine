// Copyright Epic Games, Inc. All Rights Reserved.

#include "CurveEditorToolsUserSettings.h"

#include "UObject/UObjectGlobals.h"

UCurveEditorToolsUserSettings* UCurveEditorToolsUserSettings::Get()
{
	return GetMutableDefault<UCurveEditorToolsUserSettings>();
}
