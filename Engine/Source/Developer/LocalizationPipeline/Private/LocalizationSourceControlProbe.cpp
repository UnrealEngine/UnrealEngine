// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationSourceControlProbe.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "LocalizationProjectInfo.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/Paths.h"
#include "SourceControlOperations.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationSourceControlProbe, Log, All);

namespace UE::Localization::Pipeline
{

namespace Private
{
	/** Everything a run writes under a target's Localization directory, .locinfo and the reports included. Listed by
	 * extension rather than read from each config: the reports' default names end in .csv or _Conflicts.txt, and a
	 * config naming them otherwise is caught when the run opens them instead. */
	static const TCHAR* OutputFilePatterns[] =
	{
		TEXT("*.po"),
		TEXT("*.archive"),
		TEXT("*.manifest"),
		TEXT("*.locres"),
		TEXT("*.locmeta"),
		TEXT("*.locinfo"),
		TEXT("*.csv"),
		// The conflict report's default name. Intentional: a report a config names otherwise is not probed, but is still
		// opened, and so checked, when the run writes it, as under UAT, which has no probe at all
		TEXT("*_Conflicts.txt"),
	};
}

bool FSourceControlProbeResult::WouldBlockCheckIn() const
{
	// Only what would make the run fail anyway, when it opens the file: UAT has no such check, so stopping here changes
	// no outcome, only when it is known. Files out of date (the run syncs first, as UAT does), already open (left out of
	// the change, as UAT leaves them) or of unknown state are reported, not blocked on, as UAT would not stop for them.
	return !FilesOpenedElsewhere.IsEmpty() || !FilesNotCheckoutable.IsEmpty();
}

TArray<FString> FSourceControlProbeResult::DescribeProblems() const
{
	TArray<FString> Problems;

	auto Describe = [&Problems](const TArray<FString>& Files, const TCHAR* What)
	{
		if (Files.IsEmpty())
		{
			return;
		}

		// A count and one example. The full list can run to thousands, and the first one is enough to
		// recognise which target is involved.
		Problems.Add(FString::Printf(TEXT("%d file(s) %ls, for example '%ls'"), Files.Num(), What, *Files[0]));
	};

	Describe(FilesOpenedElsewhere, TEXT("are open on another client, in a way that stops this one opening them"));
	Describe(FilesAlsoOpenedElsewhere, TEXT("are also open on another client, so whichever submits second will need a resolve"));
	Describe(FilesNotCheckoutable, TEXT("cannot be checked out or added"));
	Describe(FilesOpenBeforeRun, TEXT("are already open in this workspace, so this run leaves them out of its change"));
	Describe(FilesOutOfDate, TEXT("are out of date and will need a resolve before they can be submitted"));
	if (bStatusUnknown)
	{
		Problems.Add(TEXT("the state of the localization files could not be read"));
	}

	return Problems;
}

TArray<FString> EnumerateExistingOutputFiles(const TArray<FLocalizationBatch>& Batches, const FString& ProjectRoot)
{
	IFileManager& FileManager = IFileManager::Get();

	TArray<FString> OutputFiles;

	for (const FLocalizationBatch& Batch : Batches)
	{
		// Intentional, same scope as UAT's finalize: Content/Localization, every target in it whether or not the run selected
		// it, as finalize acts on that same set. Outputs a config writes elsewhere are opened as they are written.
		const FString LocalizationPath = ProjectRoot / Batch.LocalizationTargetDirectory / TEXT("Content") / TEXT("Localization");
		if (!FileManager.DirectoryExists(*LocalizationPath))
		{
			continue;
		}

		// Every output, whichever target it belongs to: finalize and its check-in act on this same set, as UAT's do, so a
		// file open here for a target the run does not select would still be swept into the change
		for (const TCHAR* OutputFilePattern : Private::OutputFilePatterns)
		{
			FileManager.FindFilesRecursive(OutputFiles, *LocalizationPath, OutputFilePattern, /*Files*/true, /*Directories*/false, /*bClearFileNames*/false);
		}
	}

	// A dry run's files are never opened, so they cannot stand in the way of a check-in
	OutputFiles.RemoveAll([](const FString& OutputFile)
	{
		return FPaths::GetBaseFilename(OutputFile).EndsWith(TEXT("_dryrun"));
	});

	return OutputFiles;
}

FSourceControlProbeResult ProbeOutputFiles(const TArray<FLocalizationBatch>& Batches, const FString& ProjectRoot)
{
	FSourceControlProbeResult Result;

	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	if (!Provider.IsEnabled())
	{
		return Result;
	}

	const double StartTime = FPlatformTime::Seconds();

	const TArray<FString> OutputFiles = EnumerateExistingOutputFiles(Batches, ProjectRoot);
	if (OutputFiles.IsEmpty())
	{
		return Result;
	}

	Result.NumFilesChecked = OutputFiles.Num();

	// One query for all of them. Read-only, and the same operation the finalize already runs over a
	// comparable number of files at no measurable cost.
	if (Provider.Execute(ISourceControlOperation::Create<FUpdateStatus>(), OutputFiles) != ECommandResult::Succeeded)
	{
		UE_LOGF(LogLocalizationSourceControlProbe, Warning, "Could not read the revision control status of the %d localization file(s) this run may write, so whether it will be able to check them in is unknown.", OutputFiles.Num());
		Result.bStatusUnknown = true;
		return Result;
	}

	for (const FString& OutputFile : OutputFiles)
	{
		const FSourceControlStatePtr State = Provider.GetState(OutputFile, EStateCacheUsage::Use);
		if (!State.IsValid())
		{
			continue;
		}

		// Open before the run did anything, so someone's own change: checked out, added or deleted. Never applies to Git:
		// its UsesCheckout() is false, so this whole check is skipped for it. A Perforce file open for branch or integrate
		// cannot be told apart through ISourceControlState, so it is caught when the run's own check-out of it fails.
		if (Provider.UsesCheckout()
			&& (State->IsCheckedOut() || State->IsAdded() || State->IsDeleted()))
		{
			Result.FilesOpenBeforeRun.Add(OutputFile);
			continue;
		}

		// Not in the depot, so this run would add it rather than open it, which only works if it can be added
		if (!State->IsSourceControlled())
		{
			if (!State->CanAdd())
			{
				Result.FilesNotCheckoutable.Add(OutputFile);
			}
			continue;
		}

		// The same question the run asks when it opens a file, so this stops only for what would stop it there.
		// Another client having a file open only stops it when the file type does not allow two, such as an exclusive one.
		if (State->CanCheckout())
		{
			if (State->IsCheckedOutOther())
			{
				Result.FilesAlsoOpenedElsewhere.Add(OutputFile);
			}
			else if (!State->IsCurrent())
			{
				Result.FilesOutOfDate.Add(OutputFile);
			}
		}
		else if (State->IsCheckedOutOther())
		{
			Result.FilesOpenedElsewhere.Add(OutputFile);
		}
		else
		{
			Result.FilesNotCheckoutable.Add(OutputFile);
		}
	}

	UE_LOGF(LogLocalizationSourceControlProbe, Display, "Checked revision control for %d localization file(s) in %.2f seconds.",
		Result.NumFilesChecked, FPlatformTime::Seconds() - StartTime);

	return Result;
}

}
