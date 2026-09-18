// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"
#include "IEditorAIPromptProvider.h"

namespace UE::Editor::CrashDiagnostics::AIPrompt
{
	/** Returns true when the row is still assigned and has a crash GUID */
	bool CanAnalyzeCrash(UE::Editor::DataStorage::RowHandle InCrashRow);

	/**
	 * Builds the question that asks the AI assistant to analyze a crash.
	 * @return The question. VisiblePrompt is empty when the crash cannot be read
	 */
	FEditorAIPromptRequest MakeAnalyzeCrashRequest(UE::Editor::DataStorage::RowHandle InCrashRow);
}
