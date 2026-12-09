// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CrashDiagnosticsAIPrompt.h"

#include "Columns/TedsCrashColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "IEditorAIPromptProvider.h"
#include "Internationalization/Text.h"

#define LOCTEXT_NAMESPACE "CrashDiagnosticsAIPrompt"

namespace UE::Editor::CrashDiagnostics::AIPrompt
{

bool CanAnalyzeCrash(UE::Editor::DataStorage::RowHandle InCrashRow)
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	return Storage && Storage->IsRowAssigned(InCrashRow) && Storage->GetColumn<FEditorCrashGUIDColumn>(InCrashRow);
}

FEditorAIPromptRequest MakeAnalyzeCrashRequest(UE::Editor::DataStorage::RowHandle InCrashRow)
{
	using namespace UE::Editor::DataStorage;
	FEditorAIPromptRequest Request;

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!Storage || !Storage->IsRowAssigned(InCrashRow))
	{
		return Request;
	}

	const FEditorCrashGUIDColumn* GUID = Storage->GetColumn<FEditorCrashGUIDColumn>(InCrashRow);
	if (!GUID)
	{
		return Request;
	}

	Request.HiddenContext = FString::Printf(
		TEXT("The user asks about a crash listed in the Crash Diagnostics panel with Crash GUID: %s"),
		*GUID->CrashGUID
	);

	if (const FEditorCrashTimeColumn* Time = Storage->GetColumn<FEditorCrashTimeColumn>(InCrashRow))
	{
		Request.VisiblePrompt = FText::Format(
			LOCTEXT("AnalyzeCrashPrompt", "Analyze the editor crash from {0} and suggest fixes or workarounds"),
			Time->TimeOfCrashString
		);
	}
	else
	{
		Request.VisiblePrompt = FText::Format(
			LOCTEXT("AnalyzeCrashPromptGUID", "Analyze the editor crash with GUID '{0}' and suggest fixes or workarounds"),
			FText::FromString(GUID->CrashGUID)
		);
	}

	return Request;
}

} // namespace UE::Editor::CrashDiagnostics::AIPrompt

#undef LOCTEXT_NAMESPACE
