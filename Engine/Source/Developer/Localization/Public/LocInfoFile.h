// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/EnumClassFlags.h"
#include "Templates/SharedPointer.h"

#define UE_API LOCALIZATION_API

class ILocFileNotifies;

/**
 * The localization info file (<Target>.locinfo) is a small JSON file next to each manifest that records, for each localization step, the
 * revision control revision it last succeeded at and the one it last changed its outputs at, so that an incremental gather knows what has
 * changed since, and so that a step can tell whether the output it depends on was produced from the same revision it was
 * It's a separate file rather than a manifest field, so that recording a new revision doesn't rewrite a potentially large manifest
 */
namespace UE::Localization::LocInfo
{
	/** Steps whose revisions the localization info file records, as they are named in its Steps object */
	namespace StepNames
	{
		inline constexpr const TCHAR* Gather = TEXT("Gather");
		inline constexpr const TCHAR* Download = TEXT("Download");
		inline constexpr const TCHAR* Import = TEXT("Import");
		inline constexpr const TCHAR* Export = TEXT("Export");
		inline constexpr const TCHAR* Compile = TEXT("Compile");
		inline constexpr const TCHAR* Upload = TEXT("Upload");
	}

	/** The revisions recorded for each step, named as their fields in the step's entry */
	enum class EStepRevisions : uint8
	{
		None = 0,
		/** The last revision the step completed at with no failure, whether or not it changed anything */
		LastSucceeded = 1 << 0,
		/** The last revision the step changed its outputs at, even if it then failed */
		LastChanged = 1 << 1,
	};
	ENUM_CLASS_FLAGS(EStepRevisions);

	/** Get the path of the localization info file that goes next to the given manifest */
	UE_API FString GetLocInfoPath(const FString& InDestinationPath, const FString& InManifestName);

	/** Whether the given name is one of the steps the localization info file records */
	UE_API bool IsStepName(const FString& InStepName);

	/**
	 * Parse a comma-separated list of revision field names, such as "LastSucceeded,LastChanged".
	 * @return False if the list is empty or a name isn't one of the revision fields.
	 */
	UE_API bool TryParseStepRevisions(const FString& InFieldNames, EStepRevisions& OutRevisions);

	/**
	 * Record the given revision as the step's last success, last change or both, keeping everything else recorded, and log the outcome.
	 * An empty revision, which is what a step has when it was told none, clears the step's entry instead: its outputs may have changed,
	 * and no revision describes them anymore.
	 * A file this reader can't use, such as one from another format version, records nothing and is replaced.
	 * The file is only written if its content changed, and goes through the given notifies (eg, to check it out or mark it for add).
	 * @return False only if the localization info file couldn't be written.
	 */
	UE_API bool RecordStepRevision(const FString& InLocInfoPath, const FString& InStepName, const FString& InRevision, EStepRevisions InRevisions, const TSharedPtr<ILocFileNotifies>& InLocFileNotifies);

	/**
	 * Forget every revision recorded for the step, as when its output no longer matches any revision, keeping the other steps.
	 * A missing file is left missing, as it records nothing to forget.
	 * @return False if the localization info file couldn't be written.
	 */
	UE_API bool ClearStepRevisions(const FString& InLocInfoPath, const FString& InStepName, const TSharedPtr<ILocFileNotifies>& InLocFileNotifies);

	/**
	 * Read one of the revisions recorded for a step.
	 * @return True if the revision was read, or false (with the reason) if the file is missing, can't be read, is from another format
	 *         version, or doesn't record it.
	 */
	UE_API bool ReadStepRevision(const FString& InLocInfoPath, const FString& InStepName, EStepRevisions InRevision, FString& OutRevision, FString& OutReason);

	/**
	 * Read the revision the manifest was last gathered at, which is the gather step's last success.
	 * @return True if a gather revision was read, or false (with the reason) if the file is missing, can't be read, is from another format
	 *         version, or records no gather revision.
	 */
	UE_API bool ReadGatherRevision(const FString& InLocInfoPath, FString& OutGatherRevision, FString& OutReason);
}

#undef UE_API
