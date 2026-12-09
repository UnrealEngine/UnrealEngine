// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class IPythonScriptPlugin;
struct FPCGContext;

namespace PCG::Python::Helpers
{
	/** Extracts the concise error line from a full Python traceback. */
	inline FString ExtractErrorSummary(const FString& Traceback)
	{
		TArray<FString> Lines;
		Traceback.ParseIntoArrayLines(Lines);

		for (int32 Index = Lines.Num() - 1; Index >= 0; --Index)
		{
			const FString& Line = Lines[Index];

			if (Line.IsEmpty() || Line.TrimStart() != Line)
			{
				continue;
			}

			// Skip the "Traceback (most recent call last):" header line - we want the actual exception.
			if (Line.StartsWith(TEXT("Traceback ")))
			{
				continue;
			}

			return Line;
		}

		return Traceback;
	}

	/** Returns true if the path carries the Python script file extension. */
	bool HasScriptFileExtension(const FString& InFilePath);

	/** Validates the path points at a readable .py file and loads it. */
	bool LoadScriptFile(FPCGContext* InContext, const FString& InFilePath, FString& OutScript);

	/** Returns the interpreter to run scripts through, or nullptr after logging that Python is unavailable. */
	IPythonScriptPlugin* GetAvailablePythonPlugin(FPCGContext* InContext);

	/** Raises the editor toast reporting whether a node's script ran, unless the node has muted it. */
	void DispatchExecutionToast(const FPCGContext* InContext, bool bMuteEditorToast, bool bSucceeded);
}
