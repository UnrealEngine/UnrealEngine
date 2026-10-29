// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class ILocFileNotifies;

/**
 * The localization info file (<Target>.locinfo) is a small JSON file next to each manifest that records the revision control revision the
 * manifest was gathered at (its gather revision), so that an incremental gather knows what has changed since
 * It's a separate file rather than a manifest field, so that recording a new revision doesn't rewrite a potentially large manifest
 */
namespace UE::Localization::LocInfo
{
	/** Get the path of the localization info file that goes next to the given manifest */
	FString GetLocInfoPath(const FString& InDestinationPath, const FString& InManifestName);

	/**
	 * Write the localization info file, recording the given gather revision, or no gather revision if it's empty.
	 * The file is only written if its content changed, and goes through the given notifies (eg, to check it out or mark it for add).
	 */
	bool WriteLocInfo(const FString& InLocInfoPath, const FString& InGatherRevision, const TSharedPtr<ILocFileNotifies>& InLocFileNotifies);

	/**
	 * Read the gather revision recorded in the localization info file.
	 * @return True if a gather revision was read, or false (with the reason) if the file is missing, can't be read, is from a newer format
	 *         version, or records no gather revision.
	 */
	bool ReadGatherRevision(const FString& InLocInfoPath, FString& OutGatherRevision, FString& OutReason);
}
