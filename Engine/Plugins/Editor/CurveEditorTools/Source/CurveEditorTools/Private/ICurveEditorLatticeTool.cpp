// Copyright Epic Games, Inc. All Rights Reserved.

#include "ICurveEditorLatticeTool.h"

#include "CurveEditorToolsModule.h"

namespace UE::CurveEditorTools
{
ICurveEditorLatticeTool* FindLatticeTool(const FCurveEditor& InCurveEditor)
{
	const FCurveEditorToolsModule* Module = FCurveEditorToolsModule::GetIfLoaded();
	return Module ? Module->FindLatticeTool(InCurveEditor) : nullptr;
}
}
