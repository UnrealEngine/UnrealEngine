// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "SourceControlOperations.h"

class FLocalizationSCC;
class FText;

/**
 * Listing of the files that changed between revision control revisions, for incremental gathers (-IncrementalGather)
 * The gather steps filter their files as in a full gather, then ask which of those files changed: the filters stay in the steps, and how the
 * changes are found (eg, which folders are queried, or caching) stays here
 */
namespace UE::GatherText
{
	/**
	 * Get which of the given files changed from the base revision to the target revision (the base revision must be older than the target
	 * revision). Only the folders that the files are in are queried, never the whole workspace.
	 * @param InFiles The files to check (eg, those that a gather step filtered in); relative paths are relative to the current directory.
	 * @param OutChangedFiles The files of InFiles that were added or modified, with absolute, normalized paths.
	 * @return True if the changes were listed (or there's no file to check), or false (with the error) if they couldn't be.
	 */
	bool GetChangedFiles(const FLocalizationSCC& InSourceControlInfo, const FString& InBaseRevision, const FString& InTargetRevision, const TArray<FString>& InFiles, TArray<FGetChangedFiles::FChangedFile>& OutChangedFiles, FText& OutError);
}
