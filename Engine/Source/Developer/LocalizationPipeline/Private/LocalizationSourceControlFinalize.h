// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "LocalizationPortableObjectHash.h"
#include "Templates/SharedPointer.h"

#define UE_API LOCALIZATIONPIPELINE_API

class FLocalizationSCC;

namespace UE::Localization::Pipeline
{

struct FLocalizationBatch;

/** What the finalize did, for logging and for a caller that wants to report on the run. */
struct FSourceControlFinalizeResult
{
	/** Files that did not exist in revision control and were opened for add. */
	TArray<FString> FilesAdded;

	/** Files whose translations changed and were opened for edit. */
	TArray<FString> FilesEdited;

	/** Files whose translations changed but which a step had already opened on the way past. They count towards the
	 * change exactly as FilesEdited do. */
	TArray<FString> FilesAlreadyOpen;

	/** Files that were rewritten but whose translations did not change, so they were reverted. */
	TArray<FString> FilesReverted;

	/** Files whose translations did not change and which nothing had opened. Written by the download, not by a step,
	 * so they are writable without being opened; they differ from the depot only by their header timestamp. */
	TArray<FString> FilesLeftModified;

	/** Files open in the workspace that this run did not open. Someone else's change, so neither added, edited,
	 * reverted nor submitted. */
	TArray<FString> FilesLeftAlone;

	bool bSucceeded = true;
};

/** What finalizing does with one .po file. */
enum class EPortableObjectFinalizeAction : uint8
{
	Add,
	Edit,
	AlreadyOpen,
	Revert,
	LeaveModified,
	LeaveAlone,
};

/** What revision control says about one .po file, and whether this run opened it. */
struct FPortableObjectFileState
{
	bool bExistsInDepot = false;
	bool bIsOpenForAdd = false;
	bool bIsOpenForEdit = false;
	bool bIsOpenedByRun = false;
};

/** Decides what finalizing does with one .po file, from how it changed and its state. A file open that this run did not
 * open is left alone whatever it holds, so finalizing never reverts or submits someone else's change. */
UE_API EPortableObjectFinalizeAction DecideFinalizeAction(EPortableObjectChange Change, const FPortableObjectFileState& State);

/** Leaves the changelist holding only the .po files whose translations actually changed. An export rewrites every
 * .po header and all, so a run otherwise ends with thousands of files differing only by a timestamp. Hashes taken
 * before the job are compared against hashes taken now - both ignoring the header - and each file is opened for
 * add, opened for edit, or reverted. As in UAT, a .po not yet in the depot is added whether or not this run wrote it,
 * and the files are those under each batch's Content/Localization. Only the files SourceControlInfo opened are added,
 * edited, reverted or submitted: one open that it did not open is left alone (see DecideFinalizeAction). Opens through the given FLocalizationSCC rather than the provider so these
 * join the files the job's own writes checked out: the two arrive by different routes but are one change. */
UE_API FSourceControlFinalizeResult FinalizeSourceControlState(
	const TArray<FLocalizationBatch>& Batches,
	const FString& ProjectRoot,
	const FPortableObjectHashes& InitialHashes,
	const TSharedPtr<FLocalizationSCC>& SourceControlInfo);

}

#undef UE_API
