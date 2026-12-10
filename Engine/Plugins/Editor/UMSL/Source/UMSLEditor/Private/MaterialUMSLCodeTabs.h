// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

class UMaterialExpressionUMSL;

namespace UE::MaterialUMSLCodeTabs
{
	/**
	 * Shows the code of Expression in a document tab next to the graph of the material editor editing it, opening the tab
	 * the first time (see SMaterialUMSLCodeView), with the cursor at Line and Column, from 1, if Line is set. The tab
	 * closes once the editor no longer edits the expression, e.g. when an undo removes it. Returns false if no material
	 * editor edits the expression.
	 */
	bool OpenCode(UMaterialExpressionUMSL& Expression, int32 Line = 0, int32 Column = 0);

	/** Opens the code of the UMSL expressions at the compile errors the user activates in the material editor. */
	void RegisterErrorNavigation();

	void UnregisterErrorNavigation();

	/** Closes the code tabs, applying their pending code like the user closing them, e.g. before the module unloads. */
	void CloseCodeTabs();
}
