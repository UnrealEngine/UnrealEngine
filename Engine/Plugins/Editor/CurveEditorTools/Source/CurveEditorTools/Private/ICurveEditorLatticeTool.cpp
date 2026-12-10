// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
