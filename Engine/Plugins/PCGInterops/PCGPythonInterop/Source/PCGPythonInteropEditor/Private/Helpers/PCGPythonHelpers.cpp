// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PCGPythonHelpers.h"

#include "PCGContext.h"
#include "PCGEditorCommon.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "Utils/PCGLogErrors.h"

#include "IPythonScriptPlugin.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "PCGPythonHelpers"

namespace PCG::Python::Helpers
{
	static constexpr TCHAR ExpectedFileExtension[] = TEXT("py");

	bool HasScriptFileExtension(const FString& InFilePath)
	{
		// Case-insensitive so that a path the toolset accepted does not fail here at every execution.
		return FPaths::GetExtension(InFilePath).Equals(ExpectedFileExtension, ESearchCase::IgnoreCase);
	}

	bool LoadScriptFile(FPCGContext* InContext, const FString& InFilePath, FString& OutScript)
	{
		if (!HasScriptFileExtension(InFilePath))
		{
			const FString Extension = FPaths::GetExtension(InFilePath);
			const FString DisplayExtension = Extension.IsEmpty() ? FString(TEXT("None")) : FString::Printf(TEXT(".%s"), *Extension);
			PCGLog::InputOutput::LogInvalidFileType(DisplayExtension, ExpectedFileExtension, InContext);
			return false;
		}

		if (!IFileManager::Get().FileExists(*InFilePath))
		{
			PCGLog::InputOutput::LogFileNotFound(InFilePath, InContext);
			return false;
		}

		if (!FFileHelper::LoadFileToString(OutScript, *InFilePath))
		{
			PCGLog::LogErrorOnGraph(
				FText::Format(LOCTEXT("FileReadFailed", "Failed to read Python file: {0}"), FText::FromString(InFilePath)),
				InContext);
			return false;
		}

		return true;
	}

	IPythonScriptPlugin* GetAvailablePythonPlugin(FPCGContext* InContext)
	{
		IPythonScriptPlugin* PythonPlugin = IPythonScriptPlugin::Get();
		if (PythonPlugin && PythonPlugin->IsPythonAvailable())
		{
			return PythonPlugin;
		}

		PCGLog::LogErrorOnGraph(LOCTEXT("PythonNotAvailable", "Python script can not be run. Python Interpreter is not available."), InContext);
		return nullptr;
	}

	void DispatchExecutionToast(const FPCGContext* InContext, const bool bMuteEditorToast, const bool bSucceeded)
	{
		if (bMuteEditorToast || !InContext || !InContext->Node || !InContext->Node->GetGraph())
		{
			return;
		}

		const FText StatusText = bSucceeded ? LOCTEXT("PythonToastSuccess", "Success") : LOCTEXT("PythonToastFailure", "Failure");
		FPCGEditorCommon::Helpers::DispatchEditorToast(
			LOCTEXT("PythonScriptExecutionToast", "[PCG] Python"),
			FText::Format(
				INVTEXT("{0}: {1} - {2}"),
				FText::FromString(InContext->Node->GetGraph()->GetName()),
				InContext->Node->GetNodeTitle(EPCGNodeTitleType::ListView),
				StatusText));
	}
}

#undef LOCTEXT_NAMESPACE
