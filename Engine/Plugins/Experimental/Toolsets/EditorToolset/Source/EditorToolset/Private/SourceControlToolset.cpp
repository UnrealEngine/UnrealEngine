// Copyright Epic Games, Inc. All Rights Reserved.

#include "SourceControlToolset.h"

#include "DiffUtils.h"
#include "Editor.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlRevision.h"
#include "ISourceControlState.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "SourceControlHelpers.h"
#include "SourceControlOperations.h"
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
	UAsyncFunctionResultString* AsyncResult = NewObject<UAsyncFunctionResultString>();

	if (!ValidateAssetPath(AssetPath))
	{
		AsyncResult->SetError(FString::Printf(
			TEXT("Asset does not exist: '%s'"), *AssetPath));
		return AsyncResult;
	}

	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	if (!Provider.IsEnabled() || !Provider.IsAvailable())
	{
		AsyncResult->SetError(TEXT(
			"LoadAssetRevision: source control is not enabled or available"));
		return AsyncResult;
	}

	const FString LocalFilePath = USourceControlHelpers::PackageFilename(AssetPath);
	if (LocalFilePath.IsEmpty())
	{
		AsyncResult->SetError(FString::Printf(
			TEXT("LoadAssetRevision: cannot resolve content path to file: %s"),
			*AssetPath));
		return AsyncResult;
	}

	// Hold a strong ref so the AsyncResult survives until the completion delegate fires.
	TStrongObjectPtr<UAsyncFunctionResultString> ResultRef(AsyncResult);

	TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> UpdateOp =
		ISourceControlOperation::Create<FUpdateStatus>();
	UpdateOp->SetUpdateHistory(true);

	auto OnComplete = [ResultRef, AssetPath, Revision, LocalFilePath](
		const FSourceControlOperationRef&, ECommandResult::Type Outcome)
	{
		// The SC module fires completion delegates from the main thread Tick.
		if (Outcome != ECommandResult::Succeeded)
		{
			ResultRef->SetError(FString::Printf(
				TEXT("LoadAssetRevision: failed to query source control history for %s"),
				*AssetPath));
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

UToolCallAsyncResultAssetRevisions* USourceControlToolset::ListAssetRevisions(
	const FString& AssetPath)
{
	UToolCallAsyncResultAssetRevisions* AsyncResult =
		NewObject<UToolCallAsyncResultAssetRevisions>();

	if (!ValidateAssetPath(AssetPath))
	{
		AsyncResult->SetError(FString::Printf(
			TEXT("Asset does not exist: '%s'"), *AssetPath));
		return AsyncResult;
	}

	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	if (!Provider.IsEnabled() || !Provider.IsAvailable())
	{
		AsyncResult->SetError(TEXT(
			"ListAssetRevisions: source control is not enabled or available"));
		return AsyncResult;
	}

	const FString LocalFilePath = USourceControlHelpers::PackageFilename(AssetPath);
	if (LocalFilePath.IsEmpty())
	{
		AsyncResult->SetError(FString::Printf(
			TEXT("ListAssetRevisions: cannot resolve content path to file: %s"),
			*AssetPath));
		return AsyncResult;
	}

	TStrongObjectPtr<UToolCallAsyncResultAssetRevisions> ResultRef(AsyncResult);

	TSharedRef<FUpdateStatus, ESPMode::ThreadSafe> UpdateOp =
		ISourceControlOperation::Create<FUpdateStatus>();
	UpdateOp->SetUpdateHistory(true);

	auto OnComplete = [ResultRef, AssetPath, LocalFilePath](
		const FSourceControlOperationRef&, ECommandResult::Type Outcome)
	{
		if (Outcome != ECommandResult::Succeeded)
		{
			ResultRef->SetError(FString::Printf(
				TEXT("ListAssetRevisions: failed to query source control history for %s"),
				*AssetPath));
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
	UAsyncFunctionResultString* AsyncResult = NewObject<UAsyncFunctionResultString>();

	if (Description.IsEmpty())
	{
		AsyncResult->SetError(TEXT("CreateChangelist: description must not be empty"));
		return AsyncResult;
	}
	if (AssetPaths.Num() == 0)
	{
		AsyncResult->SetError(TEXT("CreateChangelist: at least one asset path required"));
		return AsyncResult;
	}

	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	if (!Provider.IsEnabled() || !Provider.IsAvailable())
	{
		AsyncResult->SetError(TEXT(
			"CreateChangelist: source control is not enabled or available"));
		return AsyncResult;
	}
	if (!Provider.UsesChangelists())
	{
		AsyncResult->SetError(TEXT(
			"CreateChangelist: the active source-control provider does not use changelists"));
		return AsyncResult;
	}

	// Resolve each asset to a local file path and confirm it has something
	// pending that can be reopened into the new changelist. A clean tracked
	// file has nothing to move, so reopening it would silently no-op (or fail
	// provider-side) — surfacing it here gives the caller a clear error.
	TArray<FString> LocalFiles;
	LocalFiles.Reserve(AssetPaths.Num());
	for (const FString& AssetPath : AssetPaths)
	{
		if (!ValidateAssetPath(AssetPath))
		{
			AsyncResult->SetError(FString::Printf(
				TEXT("CreateChangelist: asset does not exist: '%s'"), *AssetPath));
			return AsyncResult;
		}
		const FString LocalPath = USourceControlHelpers::PackageFilename(AssetPath);
		if (LocalPath.IsEmpty())
		{
			AsyncResult->SetError(FString::Printf(
				TEXT("CreateChangelist: cannot resolve content path to file: %s"),
				*AssetPath));
			return AsyncResult;
		}
		FSourceControlStatePtr State = FetchAssetState(AssetPath);
		if (!State.IsValid())
		{
			AsyncResult->SetError(FString::Printf(
				TEXT("CreateChangelist: cannot query source-control state for %s"),
				*AssetPath));
			return AsyncResult;
		}
		if (!State->IsCheckedOut() && !State->IsAdded() && !State->IsDeleted())
		{
			AsyncResult->SetError(FString::Printf(
				TEXT("CreateChangelist: %s has nothing pending to move into a changelist"),
				*AssetPath));
			return AsyncResult;
		}
		LocalFiles.Add(LocalPath);
	}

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
		const FSourceControlOperationRef&, ECommandResult::Type NewOutcome)
	{
		if (NewOutcome != ECommandResult::Succeeded)
		{
			ResultRef->SetError(TEXT(
				"CreateChangelist: failed to create new changelist"));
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

		TSharedRef<FMoveToChangelist, ESPMode::ThreadSafe> MoveOp =
			ISourceControlOperation::Create<FMoveToChangelist>();
		const ECommandResult::Type MoveDispatch =
			ISourceControlModule::Get().GetProvider().Execute(
				MoveOp, NewCL, LocalFiles, EConcurrency::Asynchronous,
				FSourceControlOperationComplete::CreateLambda(
					[ResultRef, ChangelistId](
						const FSourceControlOperationRef&, ECommandResult::Type MoveOutcome)
					{
						if (MoveOutcome != ECommandResult::Succeeded)
						{
							ResultRef->SetError(TEXT(
								"CreateChangelist: failed to move files into new changelist"));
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
		if (FPackageName::TryConvertFilenameToLongPackageName(State->GetFilename(), PackageName))
		{
			Result.Add(MoveTemp(PackageName));
		}
	}
	return Result;
}

bool USourceControlToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
