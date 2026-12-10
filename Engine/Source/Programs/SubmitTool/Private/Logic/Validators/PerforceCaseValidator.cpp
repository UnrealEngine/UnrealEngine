// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerforceCaseValidator.h"

#include "Algo/AllOf.h"
#include "Misc/Crc.h"
#include "Misc/PathViews.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Logic/Validators/ValidatorFactory.h"

REGISTER_VALIDATOR_TYPE(SubmitToolParseConstants::PerforceCaseValidator, FPerforceCaseValidator)

namespace PerforceCaseValidator
{
	// FString comparisons are case-insensitive by default, but given this validator's purpose is to check path case sensitivity
	// it's clearer to be explicit with these operations.
	struct FCaseInsensitiveKeyFuncs : BaseKeyFuncs<FString, FString>
	{
		static const FString& GetSetKey(const FString& Element) { return Element; }
		static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::IgnoreCase); }
		static uint32 GetKeyHash(const FString& Key) { return FCrc::Strihash_DEPRECATED(Key.Len(), *Key); }
	};

	/** Lookups match any spelling and return the stored string, giving the known case for that directory. */
	using FCaseInsensitiveSet = TSet<FString, FCaseInsensitiveKeyFuncs>;

	/** Calls InFunc on each directory of InDepotPath below its first InSkipLevels components, root first, until it returns false. */
	template<typename FuncType>
	void ForEachDirectory(FStringView InDepotPath, int32 InSkipLevels, FuncType&& InFunc)
	{
		int32 Level = 0;
		for (int32 Index = 2; Index < InDepotPath.Len(); ++Index)
		{
			if (InDepotPath[Index] == TEXT('/') && ++Level > InSkipLevels && !InFunc(InDepotPath.Left(Index)))
			{
				return;
			}
		}
	}
}

void FPerforceCaseValidator::StartAsyncWork(const FString& CLDescription, const TArray<FSCFileRef>& FilteredFilesInCL, const TArray<const FTag*>& Tags)
{
	TSharedPtr<ISTSourceControlService> SourceControlService = ServiceProvider.Pin()->GetService<ISTSourceControlService>();

	TArray<FDepotPath> NewPaths;
	TArray<FDepotPath> ExistingPaths;
	for (const FSCFileRef& File : FilteredFilesInCL)
	{
		const FString& DepotPath = File->GetDepotPath();
		const int32 DepotEnd = DepotPath.StartsWith(TEXT("//")) ? DepotPath.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 2) : INDEX_NONE;
		if (DepotEnd == INDEX_NONE)
		{
			continue;
		}

		// The depot and stream components come from the client mapping, so case can only diverge below the stream root.
		const int32 StreamRootLevels = 1 + SourceControlService->GetDepotStreamDepth(DepotPath.Mid(2, DepotEnd - 2));

		// Adds and branches can introduce new path strings. Branches share the integrate state, so plain integrates are
		// checked too; their paths already exist in the depot so they pass.
		TArray<FDepotPath>& PathsToAddTo = (File->IsAdded() || File->IsIntegrate()) ? NewPaths : ExistingPaths;
		PathsToAddTo.Add({ DepotPath, StreamRootLevels });
	}

	StartAsyncTask([this, NewPaths = MoveTemp(NewPaths), ExistingPaths = MoveTemp(ExistingPaths)](const UE::Tasks::FCancellationToken& InCancellationToken)->bool
	{
		return NewPaths.IsEmpty() || DoWork(NewPaths, ExistingPaths, InCancellationToken);
	});
}

bool FPerforceCaseValidator::DoWork(const TArray<FDepotPath>& InNewPaths, const TArray<FDepotPath>& InExistingPaths, const UE::Tasks::FCancellationToken& InCancellationToken)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPerforceCaseValidator::DoWork);
	using namespace PerforceCaseValidator;

	FCaseInsensitiveSet KnownDirs;
	for (const FDepotPath& Existing : InExistingPaths)
	{
		ForEachDirectory(Existing.Path, Existing.StreamRootLevels, [&KnownDirs](FStringView Dir) { KnownDirs.Add(FString(Dir)); return true; });
	}

	// Case-insensitive so patterns differing only in case aren't queried twice.
	FCaseInsensitiveSet ParentPatterns;
	for (const FDepotPath& New : InNewPaths)
	{
		ForEachDirectory(New.Path, New.StreamRootLevels, [&KnownDirs, &ParentPatterns](FStringView Dir)
		{
			if (!KnownDirs.Contains(FString(Dir)))
			{
				int32 LastSlash = INDEX_NONE;
				Dir.FindLastChar(TEXT('/'), LastSlash);
				ParentPatterns.Add(FString(Dir.Left(LastSlash)) + TEXT("/*"));
			}
			return true;
		});
	}

	if (!ParentPatterns.IsEmpty())
	{
		// Wildcard listings return the server's stored case for the matched leaf only; the prefix and any directory queried
		// directly echo the caller's case.
		// Patterns under directories that don't exist yet produce errors, so those are silenced and partial results used.
		FSCCommandConfig Config;
		Config.bSilentErrors = true;
		FSCCommand DirsCommand = ServiceProvider.Pin()->GetService<ISTSourceControlService>()->RunSyncCommand(TEXT("dirs"), ParentPatterns.Array(), Config);

		if (InCancellationToken.IsCanceled())
		{
			return false;
		}

		const bool bOnlyMissingDirErrors = !DirsCommand.Results.ErrorMessages.IsEmpty() && 
			Algo::AllOf(DirsCommand.Results.ErrorMessages, [](const FText& Error) { return Error.ToString().Contains(TEXT("no such file")); });
		if (DirsCommand.bDroppedConnection || (!DirsCommand.bSuccess && !bOnlyMissingDirErrors))
		{
			LogFailure(FString::Printf(TEXT("[%s] Unable to list depot directories, so path case couldn't be validated."), *GetValidatorName()));
			return false;
		}

		for (const FSCCRecord& Record : DirsCommand.Values)
		{
			if (const FString* Dir = Record.Find(TEXT("dir")))
			{
				KnownDirs.Add(*Dir);
			}
		}
	}

	// Directories new in this CL are added as they're seen so two new files can't introduce the same directory with different case.
	// Only leaves are compared: known prefixes may carry another file's spelling, and walking root first means a directory's
	// parents have already been validated by the time it is checked.
	bool bValid = true;
	for (const FDepotPath& New : InNewPaths)
	{
		ForEachDirectory(New.Path, New.StreamRootLevels, [this, &KnownDirs, &bValid, &New](FStringView Dir)
		{
			FString DirString(Dir);
			if (const FString* Known = KnownDirs.Find(DirString))
			{
				const FStringView KnownLeaf = FPathViews::GetCleanFilename(*Known);
				if (!KnownLeaf.Equals(FPathViews::GetCleanFilename(Dir), ESearchCase::CaseSensitive))
				{
					bValid = false;
					const FString Expected = FString(FPathViews::GetPath(Dir)) / FString(KnownLeaf);
					LogFailure(FString::Printf(TEXT("[%s] '%s' is under '%s' but the depot already uses '%s'. Fix the local folder casing and re-add the file."),
						*GetValidatorName(), *New.Path, *DirString, *Expected));
					return false;
				}
			}
			else
			{
				KnownDirs.Add(MoveTemp(DirString));
			}
			return true;
		});
	}

	return bValid;
}
