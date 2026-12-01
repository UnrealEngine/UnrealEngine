// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::MaterialEditor
{
	/**
	 * Registers what the material editor shows of UMSL expressions: their graph node, which opens their code in a tab
	 * when double-clicked (see UE::MaterialUMSLCodeTabs), their details, and their code at the compile errors the user
	 * activates.
	 */
	void RegisterUMSLEditorExtensions();

	void UnregisterUMSLEditorExtensions();
}
