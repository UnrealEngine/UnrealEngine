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

bool USourceControlToolset::IsAssetCheckedOut(const FString& AssetPath)
{
	if (!ValidateAssetPath(AssetPath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Asset does not exist: '%s'"), *AssetPath));
		return false;
	}
	FSourceControlStatePtr State = FetchAssetState(AssetPath);
	return State.IsValid() && State->IsCheckedOut();
}

bool USourceControlToolset::CanEditAsset(const FString& AssetPath)
{
	if (!ValidateAssetPath(AssetPath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Asset does not exist: '%s'"), *AssetPath));
		return false;
	}
	FSourceControlStatePtr State = FetchAssetState(AssetPath);
	// Fail open: when SC is disabled or status couldn't be fetched, treat the
	// asset as editable. Matches legacy AssetTools.can_edit_asset behavior.
	return !State.IsValid() || !State->IsCheckedOutOther();
}

UToolCallAsyncResultString* USourceControlToolset::LoadAssetRevision(
	const FString& AssetPath, const FString& Revision)
{
	UToolCallAsyncResultString* AsyncResult = NewObject<UToolCallAsyncResultString>();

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
	TStrongObjectPtr<UToolCallAsyncResultString> ResultRef(AsyncResult);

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
