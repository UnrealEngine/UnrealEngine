// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Templates/Function.h"

namespace UE::SourceControlWindows
{
	/**
	 * Asks the user to confirm opening InNumDiffs diffs when there are more than RevisionControl.BatchDiff.ConfirmationThreshold.
	 * Call before any expensive preparation for the batch, then pass the diffs to OpenBatchedDiffs().
	 *
	 * @return false if the user declined.
	 */
	SOURCECONTROLWINDOWS_API bool ConfirmBatchedDiffs(int32 InNumDiffs);

	/**
	 * Opens the diffs one per tick, with progress and a Cancel button shown in a notification.
	 * Use this rather than a loop under a slow task dialog: diff windows parent themselves to any active modal window,
	 * so they would hide the dialog and close along with it.
	 *
	 * @param InDiffs				Each opens one diff, returning false if it could not.
	 * @param InNumFilesSkipped		Files the caller already left out as not diffable, counted in the final report.
	 */
	SOURCECONTROLWINDOWS_API void OpenBatchedDiffs(TArray<TFunction<bool()>>&& InDiffs, int32 InNumFilesSkipped = 0);
}
