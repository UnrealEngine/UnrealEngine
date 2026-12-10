// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/FunctionFwd.h"
#include "Templates/SharedPointerFwd.h"

#define UE_API LOCALIZATION_API

class FLocalizationSCC;
class ILocFileNotifies;

namespace UE::Localization::FileUtil
{
	
/**
 * Generic file hash, that hashes the binary representation of the file.
 */
UE_API uint64 BinaryHash(const FString& Filename);

/**
 * Generic file hash, that hashes the textual representation of the file (ignoring line endings and encoding).
 */
UE_API uint64 TextHash(const FString& Filename);

/**
 * Specialized file hash for PO files, that skips the transient information (like timestamps) from the PO file header.
 */
UE_API uint64 PortableObjectHash(const FString& Filename);

/**
 * Makes the localization pipeline run without changing any of its real files. Every WriteFileIfModified below writes
 * <Name>_dryrun.<ext> beside the file it was given instead of the file itself, and ResolveReadPath points a later step
 * at that file, so a dry run of several steps feeds each step what the previous one produced, as a real run would.
 * Only writes made through WriteFileIfModified are redirected: anything else a step changes on disk is the step's
 * to skip under IsDryRun. Process-wide, and only safe to change while no step runs, so it is set around a whole run.
 */
class FScopedDryRun
{
public:
	UE_API explicit FScopedDryRun(bool bInDryRun);
	UE_API ~FScopedDryRun();

	FScopedDryRun(const FScopedDryRun&) = delete;
	FScopedDryRun& operator=(const FScopedDryRun&) = delete;

private:
	bool bPreviousDryRun;
};

/** Whether a dry run is in progress, so writes go to _dryrun files rather than the real ones. @see FScopedDryRun */
UE_API bool IsDryRun();

/** The suffix a dry run gives the files it writes, before their extension. */
inline constexpr const TCHAR* DryRunSuffix = TEXT("_dryrun");

/** The file a dry run writes in place of the given one: Dir/Name.ext becomes Dir/Name_dryrun.ext. */
UE_API FString GetDryRunPath(const FString& Filename);

/**
 * The file to read in place of the given one. In a dry run, that is its _dryrun file when one exists and is not older
 * than the real one (which would make it a leftover from an earlier run), and the real file otherwise; either choice
 * is logged. Outside a dry run, the given file.
 */
UE_API FString ResolveReadPath(const FString& Filename);

/**
 * Deletes the files a dry run wrote under the given directory: those whose name ends in the dry run suffix and whose
 * extension is one the localization pipeline writes. Nothing else is touched, whatever its name.
 * Important Note: Only whoever schedules the steps of a dry run should call this, at its start and end: with a scheduler, the cleanup is
 * the scheduler's responsability alone, and when a single step runs on its own, it is the step's responsability to cleanup itself.
 * @param OutNumFailed If set, receives how many could not be deleted. A run that cleans up before it starts should
 *                     fail when any could not be, as it would read them in place of the real files.
 * @return How many files were deleted.
 */
UE_API int32 DeleteDryRunFiles(const FString& Directory, bool bRecursive, int32* OutNumFailed = nullptr);

/**
 * Utility to write a file to disk, but only if it has changed.
 * 
 * This function works by using WriteFunc to generate a .tmp file and then uses HashFunc to compare the contents of the .tmp file against the contents of Filename (if it exists).
 * If the hash is different, then the file is atomically renamed to Filename, which ensures that we don't get a partial file write if the application crashes.
 * 
 * In a dry run, the file written and renamed is GetDryRunPath(Filename), it is compared against ResolveReadPath(Filename),
 * and revision control is not told about it.
 *
 * @return True if the file was modified or up-to-date, or false if the file failed to write.
 */
UE_API bool WriteFileIfModified(const FString& Filename, TFunctionRef<bool(const FString&)> WriteFunc, TFunctionRef<uint64(const FString&)> HashFunc);
UE_API bool WriteFileIfModified(const FString& Filename, TFunctionRef<bool(const FString&)> WriteFunc, TFunctionRef<uint64(const FString&)> HashFunc, const TSharedPtr<FLocalizationSCC>& SourceControlInfo);
UE_API bool WriteFileIfModified(const FString& Filename, TFunctionRef<bool(const FString&)> WriteFunc, TFunctionRef<uint64(const FString&)> HashFunc, const TSharedPtr<ILocFileNotifies>& LocFileNotifies);
	
}

#undef UE_API
