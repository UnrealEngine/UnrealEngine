// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#define UE_API SOLARISEDITOR_API

/** Solaris editor utilities */
struct FSolarisEditorUtils
{
	/** Copies a verse file replacing occurrences of "TemplateName" in its content (if not set to null)*/
	static UE_API bool CopyVerseTemplateFile(const TCHAR* SrcFileName, const TCHAR* DestFileName, const TCHAR* TemplateName, const TCHAR* DestName);

	static UE_API bool SaveVerseFileToDisk(const TCHAR* InPath, const TCHAR* FileName, const TCHAR* Body, FString& OutFilePathCreated);

	/** Finds all verse template files */
	static UE_API TArray<FString> FindVerseTemplateFiles();

	/** Returns true if the current source project requires internal api and the current user has Epic developer permission */
	static UE_API bool ShouldShowEpicDeveloperModeForCurrentProject();
};

#undef UE_API
