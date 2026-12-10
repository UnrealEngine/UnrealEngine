// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "LocalizationProjectInfo.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** What a vendor needs to know about the run it is part of. Everything here holds for the whole run, which lets
 * one vendor serve every target; per-target values belong in FVendorTarget. */
struct FVendorContext
{
	/** Branch suffix for file names at the vendor. Without one, every branch shares the same files. */
	FString LocalizationBranchName;

	/** Write nothing at the vendor, and download to the _dryrun files beside the ones held rather than over them. */
	bool bIsRunningDryRun = false;

	/** Asked while transfers are in flight whether to stop, or unset to never stop. Called on the thread running the
	 * transfers, so it has to be safe there. */
	TFunction<bool()> ShouldCancel;
};

/** One localization target's identity at the vendor. */
struct FVendorTarget
{
	FString ProjectName;

	/** Absolute path that this target's relative DestinationPath is resolved against. */
	FString RootWorkingDirectory;

	/** Prefix for this target's file names at the vendor, so same-named targets do not collide. */
	FString RemoteFilenamePrefix;
};

/** What a download or upload did, for reporting, for deciding whether the run succeeded, and for recording the step
 * in the target's localization info file. */
struct FVendorResult
{
	int32 NumSucceeded = 0;
	int32 NumSkipped = 0;
	int32 NumFailed = 0;

	/** Downloads whose translations differ from the file held, or uploads that were sent. */
	int32 NumChanged = 0;

	/** Downloads that only restated the file held. Separate from NumSkipped, which counts files the vendor does not
	 * hold at all - the two mean very different things in a log. */
	int32 NumUnchanged = 0;

	/** Files the transfer should have included and could not, short of failing: an upload whose source is missing. */
	int32 NumMissing = 0;

	/** Whether the vendor counts NumChanged. One that does not is taken to have changed everything and finished
	 * nothing, so nothing is skipped on its word. */
	bool bReportsChanges = false;

	bool bSucceeded = true;

	/** Whether any file failed or went missing, so the target was not transferred completely. */
	bool IsIncomplete() const
	{
		return !bReportsChanges || !bSucceeded || NumFailed > 0 || NumMissing > 0;
	}

	/** Whether anything changed: a download brought new content, or an upload sent something. */
	bool HasChanges() const
	{
		return !bReportsChanges || NumChanged > 0;
	}
};

/** A translation service the pipeline exchanges .po files with. Knows nothing about how the files were produced,
 * so a project can bring its own service. */
class ILocalizationVendor
{
public:
	virtual ~ILocalizationVendor() = default;

	/** The name this vendor is selected by, matching the LocalizationProvider argument. */
	virtual FString GetVendorId() const = 0;

	/** Authenticates and reads credentials. Separate from construction so a failure is reportable. */
	virtual bool Initialize()
	{
		return true;
	}

	/**
	 * Fetches the latest translations for every culture this target generates, bar its native one. Anything uncertain
	 * must be reported as changed, because a wrong "unchanged" lets an import be skipped and silently drops a translation.
	 */
	virtual FVendorResult DownloadProject(const FVendorTarget& Target, const FProjectImportExportInfo& ImportInfo) = 0;

	/** Sends this target's native-culture source text for translation. */
	virtual FVendorResult UploadProject(const FVendorTarget& Target, const FProjectImportExportInfo& ExportInfo) = 0;
};

/** Creates vendors by name. Smartling is implemented here; anything else needs a host resolver. An unknown name
 * yields null rather than a vendor that silently does nothing. */
class FVendorRegistry
{
public:
	/** Creates the named vendor, or null when nothing in this process can supply it. */
	static UE_API TUniquePtr<ILocalizationVendor> Create(FName VendorId, const FVendorContext& Context);

	/** Installs a resolver consulted for any name this module does not implement itself. */
	static UE_API void SetHostResolver(TFunction<TUniquePtr<ILocalizationVendor>(FName, const FVendorContext&)> InResolver);
};

}

#undef UE_API
