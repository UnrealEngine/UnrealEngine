// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

struct FLocalizationBatch;

/** What stands in the way of this run checking its work in, found before any of the work is done. */
struct FSourceControlProbeResult
{
	/** Files another client has open in a way that stops this one opening them, as an exclusive file type does. */
	TArray<FString> FilesOpenedElsewhere;

	/** Files another client also has open, which this one can open all the same. Worth knowing, as whoever submits
	 * second has a resolve to do, but no reason to stop. */
	TArray<FString> FilesAlsoOpenedElsewhere;

	/** Files whose depot revision is newer than this workspace's. The run syncs its localization folders first, as UAT
	 * does, so these are ones the sync could not bring up to date. */
	TArray<FString> FilesOutOfDate;

	/** Files revision control will not open or add, for any other reason it gave. */
	TArray<FString> FilesNotCheckoutable;

	/** Files this workspace already had open before the run. They hold someone's own change, which the run leaves out
	 * of its own, as UAT's changelist leaves them out (see FLocalizationSCC::SetFilesNotToTrack). */
	TArray<FString> FilesOpenBeforeRun;

	int32 NumFilesChecked = 0;

	/** Revision control could not say what state the files are in, so nothing above is known. */
	bool bStatusUnknown = false;

	/** Whether anything found here would stop the run from checking in what it produced. */
	UE_API bool WouldBlockCheckIn() const;

	/** One line per category that has anything in it, for logging. */
	UE_API TArray<FString> DescribeProblems() const;
};

/** Asks revision control up front whether it will be able to check in what the run produces. Check-outs otherwise
 * happen as each file is written, so a run that cannot open its files finds out after doing all the work.
 * Read-only - one batched status query - so it is cheap enough to do up front and safe in a dry run. It narrows
 * the window rather than closing it: another job can take a file in between, so the late failure still fails, and a
 * status query that fails only warns, as UAT has no such check at all. Only existing files are examined, since a file the run
 * creates is opened for add and nothing can hold it. They are the files under each batch's Content/Localization, the
 * same set UAT finalizes, so a target the run does not select is examined too. */
UE_API FSourceControlProbeResult ProbeOutputFiles(const TArray<FLocalizationBatch>& Batches, const FString& ProjectRoot);

/** The localization files under these batches that exist on disk now. */
UE_API TArray<FString> EnumerateExistingOutputFiles(const TArray<FLocalizationBatch>& Batches, const FString& ProjectRoot);

}

#undef UE_API
