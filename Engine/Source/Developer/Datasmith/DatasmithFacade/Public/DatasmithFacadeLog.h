// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith SDK.
#include "Logging/LogMacros.h"
#include "Containers/UnrealString.h"
DECLARE_LOG_CATEGORY_EXTERN(LogDatasmithFacade, Log, All);


class FDatasmithFacadeLog
{
public:

	DATASMITHFACADE_API FDatasmithFacadeLog();

	// Append a text line to the log string.
	DATASMITHFACADE_API void AddLine(
		const TCHAR* InLine // text line to append (without a newline)
	);

	// Add one level of indentation for further logged text lines.
	DATASMITHFACADE_API void MoreIndentation();

	// Remove one level of indentation for further logged text lines.
	DATASMITHFACADE_API void LessIndentation();

	// Write the multi-line log string into a text file.
	DATASMITHFACADE_API void WriteFile(
		const TCHAR* InFilePath // text file path
	) const;

private:

	// Multi-line log string.
	FString Log;

	// Number of levels of indentation for logged text lines.
	int LineIndentation;
};
