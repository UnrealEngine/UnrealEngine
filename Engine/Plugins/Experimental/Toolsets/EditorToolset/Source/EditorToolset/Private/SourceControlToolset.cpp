// Copyright Epic Games, Inc. All Rights Reserved.

#include "SourceControlToolset.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "Containers/Ticker.h"
#include "DiffUtils.h"
#include "Editor.h"
#include "EditorValidatorSubsystem.h"
#include "HAL/FileManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlWindowsModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlRevision.h"
#include "ISourceControlState.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Paths.h"
#include "SourceControlHelpers.h"
#include "SourceControlOperations.h"
#include "SourceControlWindows.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SourceControlToolset)

namespace
{
	/// True when AssetPath names an asset known to the asset registry or an
	/// on-disk package (covers OFPA external actor packages under
	/// __ExternalActors__/, which the user-facing asset registry does not
	/// index). Empty or unknown paths return false.
	bool ValidateAssetPath(const FString& AssetPath)
	{
		// Early-out to avoid the error DoesAssetExist logs on empty input.
		if (AssetPath.IsEmpty())
		{
			return false;
		}
		UEditorAssetSubsystem* EditorAssets =
			GEditor ? GEditor->GetEditorSubsystem<UEditorAssetSubsystem>() : nullptr;
		if (EditorAssets && EditorAssets->DoesAssetExist(AssetPath))
		{
			return true;
		}
		// Fall back to package existence for packages outside the registry.
		// Convert object paths ("/Path/Package.AssetName") down to package
		// names since DoesPackageExist doesn't tolerate the asset suffix.
		const FString PackageName = FPackageName::ObjectPathToPackageName(AssetPath);
		return FPackageName::DoesPackageExist(PackageName);
	}

	/// Synchronously fetches fresh status for AssetPath. Returns null when SC is
	/// disabled or the path can't be resolved — status queries fail soft, the
	/// caller decides how to interpret null.
	FSourceControlStatePtr FetchAssetState(const FString& AssetPath)
	{
		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		if (!Provider.IsEnabled() || !Provider.IsAvailable())
		{
			return nullptr;
		}
		const FString LocalFilePath = USourceControlHelpers::PackageFilename(AssetPath);
		if (LocalFilePath.IsEmpty())
		{
			return nullptr;
		}
		// Status-only refresh (no history) so the cached state matches the server.
		// If the refresh fails, return null rather than fall back to stale cache —
		// the cached state would be indistinguishable from a successful refresh and
		// callers would treat it as authoritative.
		TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> UpdateOp =
			ISourceControlOperation::Create<FUpdateStatus>();
		if (Provider.Execute(UpdateOp, LocalFilePath, EConcurrency::Synchronous) != ECommandResult::Succeeded)
		{
			return nullptr;
		}
		return Provider.GetState(LocalFilePath, EStateCacheUsage::Use);
	}

	/// Picks a revision out of a state's history. Empty Revision selects newest.
	/// Returns null if the requested revision isn't present.
	TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> FindRevision(
		const FSourceControlStatePtr& State, const FString& Revision)
	{
		if (!State.IsValid() || State->GetHistorySize() == 0)
		{
			return nullptr;
		}
		if (Revision.IsEmpty())
		{
			return State->GetHistoryItem(0);
		}
		for (int32 i = 0; i < State->GetHistorySize(); ++i)
		{
			TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> Item =
				State->GetHistoryItem(i);
			if (Item.IsValid() && Item->GetRevision() == Revision)
			{
				return Item;
			}
		}
		return nullptr;
	}

	/// Returns the active provider when it is available and uses changelists. Otherwise
	/// returns null and sets OutError to the reason.
	ISourceControlProvider* GetChangelistProvider(FString& OutError)
	{
		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		if (!Provider.IsEnabled() || !Provider.IsAvailable())
		{
			OutError = TEXT("source control is not enabled or available");
			return nullptr;
		}
		if (!Provider.UsesChangelists())
		{
			OutError = TEXT("the active source-control provider does not use changelists");
			return nullptr;
		}
		return &Provider;
	}

	/// Returns Message followed by the error messages the provider recorded on a failed operation (for
	/// Perforce, the server's reason), one per line. Returns Message unchanged when there are none.
	FString WithOperationErrors(const FString& Message, const FSourceControlOperationRef& Operation)
	{
		const TArray<FText>& ErrorMessages = Operation->GetResultInfo().ErrorMessages;
		if (ErrorMessages.IsEmpty())
		{
			return Message;
		}

		FString Result = Message + TEXT(":");
		for (const FText& Error : ErrorMessages)
		{
			Result += TEXT("\n  ") + Error.ToString();
		}
		return Result;
	}

	/// Resolves each entry, a content path or a local file path, to a local file path, and confirms it
	/// has something pending that can be moved into a changelist. A clean tracked file has nothing to
	/// move, so moving it would silently no-op (or fail provider-side); surfacing it here gives the
	/// caller a clear error. Returns false and sets OutError on the first entry that fails.
	bool ResolvePendingFiles(
		const TArray<FString>& Entries, const TCHAR* ToolName, TArray<FString>& OutLocalFiles, FString& OutError)
	{
		OutLocalFiles.Reset(Entries.Num());
		for (const FString& Entry : Entries)
		{
			// Accepts content paths and local paths alike, and refreshes the file's status.
			const FSourceControlState State = USourceControlHelpers::QueryFileState(Entry, /*bSilent=*/true);
			if (!State.bIsValid)
			{
				OutError = FString::Printf(
					TEXT("%s: cannot resolve '%s' to a file or query its source-control state"), ToolName, *Entry);
				return false;
			}
			if (!State.bIsCheckedOut && !State.bIsAdded && !State.bIsDeleted)
			{
				OutError = FString::Printf(
					TEXT("%s: %s has nothing pending to move into a changelist"), ToolName, *Entry);
				return false;
			}
			OutLocalFiles.Add(State.Filename);
		}
		return true;
	}

	/// Refreshes the pending changelists, including their files and shelved files. Read them afterwards
	/// with EStateCacheUsage::Use; a ForceUpdate read would clear the files.
	bool RefreshChangelists(ISourceControlProvider& Provider, TArray<FSourceControlChangelistRef>& OutChangelists)
	{
		TSharedRef<FUpdatePendingChangelistsStatus, ESPMode::ThreadSafe> UpdateOp =
			ISourceControlOperation::Create<FUpdatePendingChangelistsStatus>();
		UpdateOp->SetUpdateAllChangelists(true);
		UpdateOp->SetUpdateFilesStates(true);
		UpdateOp->SetUpdateShelvedFilesStates(true);
		if (Provider.Execute(UpdateOp, EConcurrency::Synchronous) != ECommandResult::Succeeded)
		{
			return false;
		}
		OutChangelists = Provider.GetChangelists(EStateCacheUsage::Use);
		return true;
	}

	/// Finds a pending changelist by identifier, refreshing the provider's changelists first. Returns
	/// null and sets OutError when the refresh fails or no such changelist exists.
	FSourceControlChangelistPtr FindChangelist(
		ISourceControlProvider& Provider, const FString& ChangelistId, FString& OutError)
	{
		TArray<FSourceControlChangelistRef> Changelists;
		if (!RefreshChangelists(Provider, Changelists))
		{
			OutError = TEXT("failed to refresh the pending changelists");
			return nullptr;
		}
		for (const FSourceControlChangelistRef& Candidate : Changelists)
		{
			if (Candidate->GetIdentifier() == ChangelistId)
			{
				return Candidate;
			}
		}
		OutError = FString::Printf(TEXT("changelist does not exist: %s"), *ChangelistId);
		return nullptr;
	}

	/// Converts a local file path to the package name of its mounted content root. Returns false for a
	/// file outside every mounted content root. FPackageName::TryConvertFilenameToLongPackageName is not
	/// used because it accepts any unmounted absolute path that starts with '/' as a package name.
	bool TryGetMountedPackageName(const FString& FilePath, FString& OutPackageName)
	{
		return FPackageName::TryConvertToMountedPath(
			FilePath, nullptr, &OutPackageName, nullptr, nullptr, nullptr);
	}
}

FAssetSourceControlState USourceControlToolset::GetAssetSourceControlState(const FString& AssetPath)
{
	FAssetSourceControlState Result;
	if (!ValidateAssetPath(AssetPath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Asset does not exist: '%s'"), *AssetPath));
		return Result;
	}
	FSourceControlStatePtr State = FetchAssetState(AssetPath);
	if (!State.IsValid())
	{
		// Fail open: SC disabled or refresh failed. Defaults already report the
		// asset as not tracked and editable, which is what callers expect from
		// the "treat as local-only" fallback.
		return Result;
	}
	Result.bIsSourceControlled = State->IsSourceControlled();
	// IsCheckedOutOther fills *Who only when it returns true. When false, the
	// default-empty CheckedOutBy is left intact.
	Result.bCanEdit = !State->IsCheckedOutOther(&Result.CheckedOutBy);
	return Result;
}

UAsyncFunctionResultString* USourceControlToolset::LoadAssetRevision(
	const FString& AssetPath, const FString& Revision)
{
	using namespace UE::AsyncFunctionResult;

	if (!ValidateAssetPath(AssetPath))
	{
		return MakeErrorResult<UAsyncFunctionResultString>(FString::Printf(
			TEXT("Asset does not exist: '%s'"), *AssetPath));
	}

	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	if (!Provider.IsEnabled() || !Provider.IsAvailable())
	{
		return MakeErrorResult<UAsyncFunctionResultString>(TEXT(
			"LoadAssetRevision: source control is not enabled or available"));
	}

	const FString LocalFilePath = USourceControlHelpers::PackageFilename(AssetPath);
	if (LocalFilePath.IsEmpty())
	{
		return MakeErrorResult<UAsyncFunctionResultString>(FString::Printf(
			TEXT("LoadAssetRevision: cannot resolve content path to file: %s"),
			*AssetPath));
	}

	UAsyncFunctionResultString* AsyncResult = NewObject<UAsyncFunctionResultString>();
	// Hold a strong ref so the AsyncResult survives until the completion delegate fires.
	TStrongObjectPtr<UAsyncFunctionResultString> ResultRef(AsyncResult);

	TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> UpdateOp =
		ISourceControlOperation::Create<FUpdateStatus>();
	UpdateOp->SetUpdateHistory(true);

	auto OnComplete = [ResultRef, AssetPath, Revision, LocalFilePath](
		const FSourceControlOperationRef& Operation, ECommandResult::Type Outcome)
	{
		// The SC module fires completion delegates from the main thread Tick.
		if (Outcome != ECommandResult::Succeeded)
		{
			ResultRef->SetError(WithOperationErrors(FString::Printf(
				TEXT("LoadAssetRevision: failed to query source control history for %s"),
				*AssetPath), Operation));
			return;
		}

		FSourceControlStatePtr State = ISourceControlModule::Get().GetProvider()
			.GetState(LocalFilePath, EStateCacheUsage::Use);
		if (!State.IsValid() || State->GetHistorySize() == 0)
		{
			ResultRef->SetError(FString::Printf(
				TEXT("LoadAssetRevision: no checked-in version on file for %s"),
				*AssetPath));
			return;
		}

		TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> TargetRevision =
			FindRevision(State, Revision);
		if (!TargetRevision.IsValid())
		{
			ResultRef->SetError(FString::Printf(
				TEXT("LoadAssetRevision: revision '%s' not found in history for %s"),
				*(Revision.IsEmpty() ? FString(TEXT("latest")) : Revision),
				*AssetPath));
			return;
		}

		UPackage* Package = DiffUtils::LoadPackageForDiff(TargetRevision);
		if (!Package)
		{
			ResultRef->SetError(FString::Printf(
				TEXT("LoadAssetRevision: failed to load package for revision '%s' of %s"),
				*(Revision.IsEmpty() ? FString(TEXT("latest")) : Revision),
				*AssetPath));
			return;
		}
		UObject* Asset = Package->FindAssetInPackage();
		if (!Asset)
		{
			ResultRef->SetError(FString::Printf(
				TEXT("LoadAssetRevision: package loaded but no asset found for %s"),
				*AssetPath));
			return;
		}
		ResultRef->SetValue(Asset->GetPathName());
	};

	const ECommandResult::Type Dispatch = Provider.Execute(
		UpdateOp, LocalFilePath, EConcurrency::Asynchronous,
		FSourceControlOperationComplete::CreateLambda(OnComplete));

	if (Dispatch != ECommandResult::Succeeded)
	{
		// Dispatch did not succeed synchronously — the delegate will not fire.
		AsyncResult->SetError(FString::Printf(
			TEXT("LoadAssetRevision: failed to dispatch source control update for %s"),
			*AssetPath));
	}

	return AsyncResult;
}

FString USourceControlToolset::LoadAssetFromFile(const FString& FilePath, const FString& OriginalAssetPath)
{
	const FString Extension = FPaths::GetExtension(FilePath, /*bIncludeDot=*/true);
	if (!FPackageName::IsPackageExtension(*Extension))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("LoadAssetFromFile: '%s' is not a .uasset or .umap file"), *FilePath));
		return FString();
	}
	if (!IFileManager::Get().FileExists(*FilePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("LoadAssetFromFile: file does not exist: '%s'"), *FilePath));
		return FString();
	}

	// Package names cannot contain these characters, so the copy gets a sanitized file name.
	// The view excludes the literal's terminator; ReplaceCharInline would otherwise overwrite the string's own.
	FString BaseName = FPaths::GetBaseFilename(FilePath) + TEXT("-");
	for (const TCHAR Char : FStringView(TEXT("#(){}[].")))
	{
		BaseName.ReplaceCharInline(Char, TEXT('-'));
	}
	IFileManager::Get().MakeDirectory(*FPaths::DiffDir(), /*Tree=*/true);
	const FString TempFilePath = FPaths::ConvertRelativePathToFull(
		FPaths::CreateTempFilename(*FPaths::DiffDir(), *BaseName, *Extension));
	// An uncooked package is one file. The .uexp and .ubulk sidecars only exist in cooked output, so this copy is complete.
	if (IFileManager::Get().Copy(*TempFilePath, *FilePath) != COPY_OK)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("LoadAssetFromFile: failed to copy '%s' to '%s'"), *FilePath, *TempFilePath));
		return FString();
	}

	FPackagePath OriginalPackagePath;
	if (!OriginalAssetPath.IsEmpty())
	{
		const FString OriginalPackageName = FPackageName::ObjectPathToPackageName(OriginalAssetPath);
		FPackagePath::TryFromPackageName(*OriginalPackageName, OriginalPackagePath);
	}
	UPackage* Package = DiffUtils::LoadPackageForDiff(FPackagePath::FromLocalPath(TempFilePath), OriginalPackagePath);
	UObject* Asset = Package ? Package->FindAssetInPackage() : nullptr;
	if (!Asset)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("LoadAssetFromFile: failed to load an asset from '%s'"), *FilePath));
		return FString();
	}
	return Asset->GetPathName();
}

UToolCallAsyncResultAssetRevisions* USourceControlToolset::ListAssetRevisions(
	const FString& AssetPath)
{
	using namespace UE::AsyncFunctionResult;

	if (!ValidateAssetPath(AssetPath))
	{
		return MakeErrorResult<UToolCallAsyncResultAssetRevisions>(FString::Printf(
			TEXT("Asset does not exist: '%s'"), *AssetPath));
	}

	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	if (!Provider.IsEnabled() || !Provider.IsAvailable())
	{
		return MakeErrorResult<UToolCallAsyncResultAssetRevisions>(TEXT(
			"ListAssetRevisions: source control is not enabled or available"));
	}

	const FString LocalFilePath = USourceControlHelpers::PackageFilename(AssetPath);
	if (LocalFilePath.IsEmpty())
	{
		return MakeErrorResult<UToolCallAsyncResultAssetRevisions>(FString::Printf(
			TEXT("ListAssetRevisions: cannot resolve content path to file: %s"),
			*AssetPath));
	}

	UToolCallAsyncResultAssetRevisions* AsyncResult =
		NewObject<UToolCallAsyncResultAssetRevisions>();
	TStrongObjectPtr<UToolCallAsyncResultAssetRevisions> ResultRef(AsyncResult);

	TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> UpdateOp =
		ISourceControlOperation::Create<FUpdateStatus>();
	UpdateOp->SetUpdateHistory(true);

	auto OnComplete = [ResultRef, AssetPath, LocalFilePath](
		const FSourceControlOperationRef& Operation, ECommandResult::Type Outcome)
	{
		if (Outcome != ECommandResult::Succeeded)
		{
			ResultRef->SetError(WithOperationErrors(FString::Printf(
				TEXT("ListAssetRevisions: failed to query source control history for %s"),
				*AssetPath), Operation));
			return;
		}

		FSourceControlStatePtr State = ISourceControlModule::Get().GetProvider()
			.GetState(LocalFilePath, EStateCacheUsage::Use);
		if (!State.IsValid() || State->GetHistorySize() == 0)
		{
			ResultRef->SetError(FString::Printf(
				TEXT("ListAssetRevisions: no checked-in version on file for %s"),
				*AssetPath));
			return;
		}

		const int32 Count = State->GetHistorySize();
		TArray<FAssetRevisionInfo> Revisions;
		Revisions.Reserve(Count);
		for (int32 i = 0; i < Count; ++i)
		{
			TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> Item =
				State->GetHistoryItem(i);
			if (!Item.IsValid())
			{
				continue;
			}
			FAssetRevisionInfo Info;
			Info.Revision = Item->GetRevision();
			Info.Changelist = Item->GetCheckInIdentifier();
			Info.UserName = Item->GetUserName();
			Info.Date = Item->GetDate();
			Info.Description = Item->GetDescription();
			Info.Action = Item->GetAction();
			Revisions.Add(MoveTemp(Info));
		}
		ResultRef->SetValue(Revisions);
	};

	const ECommandResult::Type Dispatch = Provider.Execute(
		UpdateOp, LocalFilePath, EConcurrency::Asynchronous,
		FSourceControlOperationComplete::CreateLambda(OnComplete));

	if (Dispatch != ECommandResult::Succeeded)
	{
		AsyncResult->SetError(FString::Printf(
			TEXT("ListAssetRevisions: failed to dispatch source control update for %s"),
			*AssetPath));
	}

	return AsyncResult;
}

UAsyncFunctionResultString* USourceControlToolset::CreateChangelist(
	const TArray<FString>& AssetPaths, const FString& Description)
{
	using namespace UE::AsyncFunctionResult;

	if (Description.IsEmpty())
	{
		return MakeErrorResult<UAsyncFunctionResultString>(TEXT("CreateChangelist: description must not be empty"));
	}

	FString ProviderError;
	ISourceControlProvider* ProviderPtr = GetChangelistProvider(ProviderError);
	if (!ProviderPtr)
	{
		return MakeErrorResult<UAsyncFunctionResultString>(FString::Printf(TEXT("CreateChangelist: %s"), *ProviderError));
	}
	ISourceControlProvider& Provider = *ProviderPtr;

	TArray<FString> LocalFiles;
	FString FilesError;
	if (!ResolvePendingFiles(AssetPaths, TEXT("CreateChangelist"), LocalFiles, FilesError))
	{
		return MakeErrorResult<UAsyncFunctionResultString>(FilesError);
	}

	UAsyncFunctionResultString* AsyncResult = NewObject<UAsyncFunctionResultString>();
	TStrongObjectPtr<UAsyncFunctionResultString> ResultRef(AsyncResult);

	TSharedRef<FNewChangelist, ESPMode::ThreadSafe> NewOp =
		ISourceControlOperation::Create<FNewChangelist>();
	NewOp->SetDescription(FText::FromString(Description));

	// Chain: create the new changelist asynchronously, then in its completion
	// dispatch a second async op to reopen the files into it. Capturing NewOp
	// (and ResultRef, LocalFiles) by value keeps them alive across the two
	// callbacks; the inner lambda re-captures ResultRef so it survives until
	// the MoveToChangelist completion fires.
	auto OnNewChangelistComplete = [ResultRef, LocalFiles, NewOp](
		const FSourceControlOperationRef& NewOperation, ECommandResult::Type NewOutcome)
	{
		if (NewOutcome != ECommandResult::Succeeded)
		{
			ResultRef->SetError(WithOperationErrors(
				TEXT("CreateChangelist: failed to create new changelist"), NewOperation));
			return;
		}
		FSourceControlChangelistPtr NewCL = NewOp->GetNewChangelist();
		if (!NewCL.IsValid())
		{
			ResultRef->SetError(TEXT(
				"CreateChangelist: provider did not return a changelist handle"));
			return;
		}
		const FString ChangelistId = NewCL->GetIdentifier();
		if (LocalFiles.IsEmpty())
		{
			ResultRef->SetValue(ChangelistId);
			return;
		}

		TSharedRef<FMoveToChangelist, ESPMode::ThreadSafe> MoveOp =
			ISourceControlOperation::Create<FMoveToChangelist>();
		const ECommandResult::Type MoveDispatch =
			ISourceControlModule::Get().GetProvider().Execute(
				MoveOp, NewCL, LocalFiles, EConcurrency::Asynchronous,
				FSourceControlOperationComplete::CreateLambda(
					[ResultRef, ChangelistId](
						const FSourceControlOperationRef& MoveOperation, ECommandResult::Type MoveOutcome)
					{
						if (MoveOutcome != ECommandResult::Succeeded)
						{
							ResultRef->SetError(WithOperationErrors(
								TEXT("CreateChangelist: failed to move files into new changelist"), MoveOperation));
							return;
						}
						ResultRef->SetValue(ChangelistId);
					}));
		if (MoveDispatch != ECommandResult::Succeeded)
		{
			// The empty changelist remains on the workspace; the caller can clean
			// it up in the editor. Cleaning up automatically would require yet
			// another async op and add no obvious safety.
			ResultRef->SetError(TEXT(
				"CreateChangelist: failed to dispatch move-to-changelist operation"));
		}
	};

	const ECommandResult::Type Dispatch = Provider.Execute(
		NewOp, EConcurrency::Asynchronous,
		FSourceControlOperationComplete::CreateLambda(OnNewChangelistComplete));

	if (Dispatch != ECommandResult::Succeeded)
	{
		AsyncResult->SetError(TEXT(
			"CreateChangelist: failed to dispatch new-changelist operation"));
	}

	return AsyncResult;
}

TArray<FString> USourceControlToolset::GetCheckedOutAssets()
{
	TArray<FString> Result;

	ISourceControlModule& SourceControlModule = ISourceControlModule::Get();
	if (!SourceControlModule.IsEnabled())
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("Source control is not enabled"));
		return Result;
	}
	ISourceControlProvider& Provider = SourceControlModule.GetProvider();

	// Refresh the opened-file set so the cached states match the server before we read them.
	// If the refresh fails, the cache is indistinguishable from an up-to-date one and would be
	// treated as authoritative, so fail rather than report a possibly-stale set.
	TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> UpdateOp =
		ISourceControlOperation::Create<FUpdateStatus>();
	UpdateOp->SetGetOpenedOnly(true);
	if (Provider.Execute(UpdateOp, EConcurrency::Synchronous) != ECommandResult::Succeeded)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("Failed to refresh source control status"));
		return Result;
	}

	const TArray<FSourceControlStateRef> OpenedFiles = Provider.GetCachedStateByPredicate(
		[](const FSourceControlStateRef& State)
		{
			return State->IsCheckedOut() || State->IsAdded() || State->IsDeleted() || State->CanCheckIn();
		});

	Result.Reserve(OpenedFiles.Num());
	for (const FSourceControlStateRef& State : OpenedFiles)
	{
		// Keep only files that map to a mounted content root; this drops source,
		// config and other non-package files that share the workspace.
		FString PackageName;
		if (TryGetMountedPackageName(State->GetFilename(), PackageName))
		{
			Result.Add(MoveTemp(PackageName));
		}
	}
	return Result;
}

FChangelistValidationResult USourceControlToolset::ValidateChangelist(const FString& ChangelistId)
{
	FChangelistValidationResult Result;

	FString ProviderError;
	ISourceControlProvider* Provider = GetChangelistProvider(ProviderError);
	if (!Provider)
	{
		UKismetSystemLibrary::RaiseScriptError(ProviderError);
		return Result;
	}

	UEditorValidatorSubsystem* Subsystem =
		GEditor ? GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>() : nullptr;
	if (!Subsystem)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The editor validator subsystem is unavailable"));
		return Result;
	}

	FString ChangelistError;
	FSourceControlChangelistPtr Changelist = FindChangelist(*Provider, ChangelistId, ChangelistError);
	if (!Changelist.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(ChangelistError);
		return Result;
	}

	FSourceControlValidationDelegateResult ValidationResult;
	Subsystem->ValidateChangelistForSubmit(Changelist, /*bSilent=*/true, ValidationResult);

	Result.Verdict = ValidationResult.Result;
	for (const FText& Error : ValidationResult.Errors)
	{
		Result.Errors.Add(Error.ToString());
	}
	for (const FText& Warning : ValidationResult.Warnings)
	{
		Result.Warnings.Add(Warning.ToString());
	}
	return Result;
}

TArray<FChangelistInfo> USourceControlToolset::ListChangelists()
{
	TArray<FChangelistInfo> Result;

	FString ProviderError;
	ISourceControlProvider* Provider = GetChangelistProvider(ProviderError);
	if (!Provider)
	{
		UKismetSystemLibrary::RaiseScriptError(ProviderError);
		return Result;
	}

	TArray<FSourceControlChangelistRef> Changelists;
	if (!RefreshChangelists(*Provider, Changelists))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to refresh the pending changelists"));
		return Result;
	}
	TArray<FSourceControlChangelistStateRef> States;
	if (Provider->GetState(Changelists, States, EStateCacheUsage::Use) != ECommandResult::Succeeded)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to query the state of the pending changelists"));
		return Result;
	}

	Result.Reserve(States.Num());
	for (const FSourceControlChangelistStateRef& State : States)
	{
		const FSourceControlChangelistRef Changelist = State->GetChangelist();
		FChangelistInfo& Info = Result.AddDefaulted_GetRef();
		Info.Identifier = Changelist->GetIdentifier();
		Info.Description = State->GetDescriptionText().ToString();
		Info.bIsDefault = Changelist->IsDefault();
		Info.NumFiles = State->GetFilesStatesNum();
	}
	return Result;
}

TArray<FChangelistFileInfo> USourceControlToolset::GetChangelistFiles(const FString& ChangelistId)
{
	TArray<FChangelistFileInfo> Result;

	FString ProviderError;
	ISourceControlProvider* Provider = GetChangelistProvider(ProviderError);
	if (!Provider)
	{
		UKismetSystemLibrary::RaiseScriptError(ProviderError);
		return Result;
	}

	FString ChangelistError;
	FSourceControlChangelistPtr Changelist = FindChangelist(*Provider, ChangelistId, ChangelistError);
	if (!Changelist.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(ChangelistError);
		return Result;
	}

	FSourceControlChangelistStatePtr ChangelistState =
		Provider->GetState(Changelist.ToSharedRef(), EStateCacheUsage::Use);
	if (!ChangelistState.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot query the state of changelist %s"), *ChangelistId));
		return Result;
	}

	for (const FSourceControlStateRef& FileState : ChangelistState->GetFilesStates())
	{
		FChangelistFileInfo& Info = Result.AddDefaulted_GetRef();
		Info.FilePath = FileState->GetFilename();
		// Files that don't map to a mounted content root (source, config, etc.) have no content path.
		FString PackageName;
		if (TryGetMountedPackageName(Info.FilePath, PackageName))
		{
			Info.ContentPath = MoveTemp(PackageName);
		}
		Info.Action = FileState->IsDeleted() ? TEXT("delete")
			: FileState->IsAdded() ? TEXT("add")
			: FileState->IsCheckedOut() ? TEXT("edit")
			: TEXT("other");
	}
	return Result;
}

UAsyncFunctionResultVoid* USourceControlToolset::MoveFilesToChangelist(
	const FString& ChangelistId, const TArray<FString>& Files)
{
	using namespace UE::AsyncFunctionResult;

	if (Files.IsEmpty())
	{
		return MakeErrorResult<UAsyncFunctionResultVoid>(TEXT("MoveFilesToChangelist: at least one file required"));
	}

	FString ProviderError;
	ISourceControlProvider* Provider = GetChangelistProvider(ProviderError);
	if (!Provider)
	{
		return MakeErrorResult<UAsyncFunctionResultVoid>(FString::Printf(TEXT("MoveFilesToChangelist: %s"), *ProviderError));
	}

	FString ChangelistError;
	FSourceControlChangelistPtr Changelist = FindChangelist(*Provider, ChangelistId, ChangelistError);
	if (!Changelist.IsValid())
	{
		return MakeErrorResult<UAsyncFunctionResultVoid>(FString::Printf(TEXT("MoveFilesToChangelist: %s"), *ChangelistError));
	}

	TArray<FString> LocalFiles;
	FString FilesError;
	if (!ResolvePendingFiles(Files, TEXT("MoveFilesToChangelist"), LocalFiles, FilesError))
	{
		return MakeErrorResult<UAsyncFunctionResultVoid>(FilesError);
	}

	UAsyncFunctionResultVoid* AsyncResult = NewObject<UAsyncFunctionResultVoid>();
	TStrongObjectPtr<UAsyncFunctionResultVoid> ResultRef(AsyncResult);

	TSharedRef<FMoveToChangelist, ESPMode::ThreadSafe> MoveOp =
		ISourceControlOperation::Create<FMoveToChangelist>();

	const ECommandResult::Type Dispatch = Provider->Execute(
		MoveOp, Changelist, LocalFiles, EConcurrency::Asynchronous,
		FSourceControlOperationComplete::CreateLambda(
			[ResultRef, ChangelistId](const FSourceControlOperationRef& Operation, ECommandResult::Type Outcome)
			{
				if (Outcome != ECommandResult::Succeeded)
				{
					ResultRef->SetError(WithOperationErrors(FString::Printf(
						TEXT("MoveFilesToChangelist: failed to move files into changelist %s"),
						*ChangelistId), Operation));
					return;
				}
				ResultRef->SetCompleted();
			}));

	if (Dispatch != ECommandResult::Succeeded)
	{
		AsyncResult->SetError(TEXT("MoveFilesToChangelist: failed to dispatch move-to-changelist operation"));
	}

	return AsyncResult;
}

UAsyncFunctionResultVoid* USourceControlToolset::EditChangelistDescription(
	const FString& ChangelistId, const FString& Description)
{
	using namespace UE::AsyncFunctionResult;

	if (Description.IsEmpty())
	{
		return MakeErrorResult<UAsyncFunctionResultVoid>(TEXT("EditChangelistDescription: description must not be empty"));
	}

	FString ProviderError;
	ISourceControlProvider* Provider = GetChangelistProvider(ProviderError);
	if (!Provider)
	{
		return MakeErrorResult<UAsyncFunctionResultVoid>(FString::Printf(TEXT("EditChangelistDescription: %s"), *ProviderError));
	}

	FString ChangelistError;
	FSourceControlChangelistPtr Changelist = FindChangelist(*Provider, ChangelistId, ChangelistError);
	if (!Changelist.IsValid())
	{
		return MakeErrorResult<UAsyncFunctionResultVoid>(FString::Printf(TEXT("EditChangelistDescription: %s"), *ChangelistError));
	}

	// Mirror the Changelists window, which cannot edit the description of changelists that don't
	// persist one (the default Perforce changelist) and instead moves the files to a new changelist.
	FSourceControlChangelistStatePtr ChangelistState =
		Provider->GetState(Changelist.ToSharedRef(), EStateCacheUsage::Use);
	if (ChangelistState.IsValid() && !ChangelistState->SupportsPersistentDescription())
	{
		return MakeErrorResult<UAsyncFunctionResultVoid>(FString::Printf(
			TEXT("EditChangelistDescription: changelist %s cannot hold a description; create a changelist with CreateChangelist and move its files into it with MoveFilesToChangelist (list them with GetChangelistFiles)"),
			*ChangelistId));
	}

	UAsyncFunctionResultVoid* AsyncResult = NewObject<UAsyncFunctionResultVoid>();
	TStrongObjectPtr<UAsyncFunctionResultVoid> ResultRef(AsyncResult);

	TSharedRef<FEditChangelist, ESPMode::ThreadSafe> EditOp =
		ISourceControlOperation::Create<FEditChangelist>();
	EditOp->SetDescription(FText::FromString(Description));

	const ECommandResult::Type Dispatch = Provider->Execute(
		EditOp, Changelist, EConcurrency::Asynchronous,
		FSourceControlOperationComplete::CreateLambda(
			[ResultRef, ChangelistId](const FSourceControlOperationRef& Operation, ECommandResult::Type Outcome)
			{
				if (Outcome != ECommandResult::Succeeded)
				{
					ResultRef->SetError(WithOperationErrors(FString::Printf(
						TEXT("EditChangelistDescription: failed to update the description of changelist %s"),
						*ChangelistId), Operation));
					return;
				}
				ResultRef->SetCompleted();
			}));

	if (Dispatch != ECommandResult::Succeeded)
	{
		AsyncResult->SetError(TEXT(
			"EditChangelistDescription: failed to dispatch edit-changelist operation"));
	}

	return AsyncResult;
}

/// Runs Action once the asset registry has finished scanning, since changelist validation can't run
/// until then. Fails Result if the scan hasn't finished by the timeout.
static void RunWhenAssetRegistryReady(
	const TStrongObjectPtr<UAsyncFunctionResultString>& Result, TFunction<void()> Action)
{
	constexpr double TimeoutSeconds = 60.0;
	constexpr float PollIntervalSeconds = 0.25f;

	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!AssetRegistry || !AssetRegistry->IsLoadingAssets())
	{
		Action();
		return;
	}

	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda(
			[Result, Action = MoveTemp(Action), Deadline](float)
			{
				IAssetRegistry* Registry = IAssetRegistry::Get();
				if (Registry && Registry->IsLoadingAssets())
				{
					if (FPlatformTime::Seconds() < Deadline)
					{
						return true;
					}
					Result->SetError(TEXT(
						"SubmitChangelist: timed out waiting for the asset registry to finish scanning, which validation needs"));
					return false;
				}
				Action();
				return false;
			}),
		PollIntervalSeconds);
}

/// Validates the changelist, then submits it through the submit override or directly, completing
/// AsyncResult with the outcome.
static void SubmitChangelistNow(const FString& ChangelistId, UAsyncFunctionResultString* AsyncResult)
{
	FString ProviderError;
	ISourceControlProvider* Provider = GetChangelistProvider(ProviderError);
	if (!Provider)
	{
		AsyncResult->SetError(FString::Printf(TEXT("SubmitChangelist: %s"), *ProviderError));
		return;
	}

	FString ChangelistError;
	FSourceControlChangelistPtr Changelist = FindChangelist(*Provider, ChangelistId, ChangelistError);
	if (!Changelist.IsValid())
	{
		AsyncResult->SetError(FString::Printf(TEXT("SubmitChangelist: %s"), *ChangelistError));
		return;
	}

	// The changelists were just refreshed with their files; a ForceUpdate read would clear them.
	FSourceControlChangelistStatePtr ChangelistState =
		Provider->GetState(Changelist.ToSharedRef(), EStateCacheUsage::Use);
	if (!ChangelistState.IsValid())
	{
		AsyncResult->SetError(FString::Printf(
			TEXT("SubmitChangelist: cannot query the state of changelist %s"), *ChangelistId));
		return;
	}
	if (ChangelistState->GetFilesStatesNum() <= 0)
	{
		AsyncResult->SetError(FString::Printf(
			TEXT("SubmitChangelist: changelist %s has no files to submit"), *ChangelistId));
		return;
	}

	const FString Description = ChangelistState->GetDescriptionText().ToString();

	// Validate before either submit route. The Submit Tool override reports Handled without
	// launching when validation fails, so a failure must be caught here to be reported.
	UEditorValidatorSubsystem* Subsystem =
		GEditor ? GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>() : nullptr;
	if (!Subsystem)
	{
		AsyncResult->SetError(TEXT("SubmitChangelist: the editor validator subsystem is unavailable"));
		return;
	}

	FSourceControlValidationDelegateResult ValidationResult;
	Subsystem->ValidateChangelistForSubmit(Changelist, /*bSilent=*/true, ValidationResult);
	if (ValidationResult.Result != EDataValidationResult::Valid)
	{
		FString Errors;
		for (const FText& Error : ValidationResult.Errors)
		{
			Errors += TEXT("\n  ") + Error.ToString();
		}
		if (Errors.IsEmpty())
		{
			Errors = TEXT("\n  validation did not complete, or no validator applied to this changelist");
		}
		AsyncResult->SetError(FString::Printf(
			TEXT("SubmitChangelist: changelist %s did not pass validation and was not submitted:%s"),
			*ChangelistId, *Errors));
		return;
	}

	// Prefer the submit override (the Submit Tool), as the Changelists window does.
	ISourceControlWindowsModule* WindowsModule = ISourceControlWindowsModule::TryGet();
	if (WindowsModule && WindowsModule->SubmitOverrideDelegate.IsBound())
	{
		SSubmitOverrideParameters Parameters;
		Parameters.Description = Description;
		Parameters.ToSubmit.SetSubtype<FString>(ChangelistId);

		switch (WindowsModule->SubmitOverrideDelegate.Execute(Parameters))
		{
			case FSubmitOverrideReply::Handled:
				AsyncResult->SetValue(FString::Printf(
					TEXT("Invoked the Submit Tool for changelist %s. It is not submitted yet: the user completes the submit there."),
					*ChangelistId));
				return;

			case FSubmitOverrideReply::Error:
				AsyncResult->SetError(FString::Printf(
					TEXT("SubmitChangelist: the Submit Tool failed to start for changelist %s; see the log for details"),
					*ChangelistId));
				return;

			case FSubmitOverrideReply::ProviderNotSupported:
			default:
				break;
		}
	}

	// No submit override: submit directly.
	if (Description.IsEmpty())
	{
		AsyncResult->SetError(FString::Printf(
			TEXT("SubmitChangelist: changelist %s has no description; set one with EditChangelistDescription first"),
			*ChangelistId));
		return;
	}

	// Same pre-submit steps the Changelists window runs before it submits; they may add description tags.
	FText SubmitDescription = FText::FromString(Description);
	FText PreSubmitFailure;
	if (!FSourceControlWindows::RunPreSubmitSteps(ChangelistState->GetFilesStates(), SubmitDescription, PreSubmitFailure))
	{
		AsyncResult->SetError(FString::Printf(
			TEXT("SubmitChangelist: changelist %s was not submitted: %s"), *ChangelistId, *PreSubmitFailure.ToString()));
		return;
	}

	TStrongObjectPtr<UAsyncFunctionResultString> ResultRef(AsyncResult);

	TSharedRef<FCheckIn, ESPMode::ThreadSafe> CheckInOp = ISourceControlOperation::Create<FCheckIn>();
	CheckInOp->SetDescription(SubmitDescription);

	const ECommandResult::Type Dispatch = Provider->Execute(
		CheckInOp, Changelist, EConcurrency::Asynchronous,
		FSourceControlOperationComplete::CreateLambda(
			[ResultRef, ChangelistId, CheckInOp](const FSourceControlOperationRef& Operation, ECommandResult::Type Outcome)
			{
				if (Outcome != ECommandResult::Succeeded)
				{
					ResultRef->SetError(WithOperationErrors(FString::Printf(
						TEXT("SubmitChangelist: failed to submit changelist %s"), *ChangelistId), Operation));
					return;
				}
				ResultRef->SetValue(FString::Printf(
					TEXT("Submitted changelist %s. %s"), *ChangelistId, *CheckInOp->GetSuccessMessage().ToString()));
			}));

	if (Dispatch != ECommandResult::Succeeded)
	{
		AsyncResult->SetError(TEXT("SubmitChangelist: failed to dispatch check-in operation"));
	}
}

UAsyncFunctionResultString* USourceControlToolset::SubmitChangelist(const FString& ChangelistId)
{
	UAsyncFunctionResultString* AsyncResult = NewObject<UAsyncFunctionResultString>();
	TStrongObjectPtr<UAsyncFunctionResultString> ResultRef(AsyncResult);

	RunWhenAssetRegistryReady(ResultRef,
		[ResultRef, ChangelistId]()
		{
			SubmitChangelistNow(ChangelistId, ResultRef.Get());
		});

	return AsyncResult;
}

bool USourceControlToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
