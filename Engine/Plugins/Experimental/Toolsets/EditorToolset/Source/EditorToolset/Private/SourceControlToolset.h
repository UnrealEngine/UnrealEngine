// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Misc/DataValidation.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "SourceControlToolset.generated.h"

/**
 * Metadata for a single source-control revision of an asset. Returned by
 * USourceControlToolset::ListAssetRevisions.
 */
USTRUCT(BlueprintType)
struct FAssetRevisionInfo
{
	GENERATED_BODY()

	/**
	 * Provider-specific revision identifier.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FString Revision;

	/**
	 * Changelist or commit identifier as an integer (-1 if not applicable).
	 * For Perforce this is the changelist number; for Git the abbreviated hash int.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	int32 Changelist = -1;

	/** User who submitted this revision. */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FString UserName;

	/** Timestamp when the revision was submitted. */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FDateTime Date;

	/** Description of the change (changelist description or commit message). */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FString Description;

	/** Action performed in this revision (e.g. "edit", "branch", "integrate", "delete"). */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FString Action;
};

/** Async tool call result that completes with a revision history list. */
UCLASS(BlueprintType)
class UToolCallAsyncResultAssetRevisions : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "SourceControlToolset")
	bool SetValue(const TArray<FAssetRevisionInfo>& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(TArray<FAssetRevisionInfo>(InValue), Value);
	}

	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	TArray<FAssetRevisionInfo> Value;
};

/**
 * Snapshot of an asset's source-control state.
 */
USTRUCT(BlueprintType)
struct FAssetSourceControlState
{
	GENERATED_BODY()

	/**
	 * Whether the asset is tracked by source control. False for local-only files (not
	 * yet submitted, or outside source-controlled directories).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	bool bIsSourceControlled = false;

	/**
	 * Whether the asset can be edited and saved. False only when another user holds
	 * an exclusive lock.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	bool bCanEdit = true;

	/** Name of the user holding the lock when bCanEdit is false. Empty otherwise. */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FString CheckedOutBy;
};

/** The outcome of validating a pending changelist. */
USTRUCT(BlueprintType)
struct FChangelistValidationResult
{
	GENERATED_BODY()

	/** Overall outcome across the changelist itself and every asset validated for it. */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	EDataValidationResult Verdict = EDataValidationResult::NotValidated;

	/** Errors found in the changelist or any of its assets. */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	TArray<FString> Errors;

	/** Warnings found in the changelist or any of its assets. */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	TArray<FString> Warnings;
};

/** A pending changelist. Returned by USourceControlToolset::ListChangelists. */
USTRUCT(BlueprintType)
struct FChangelistInfo
{
	GENERATED_BODY()

	/** Provider-specific identifier (e.g. the Perforce changelist number as a string). */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FString Identifier;

	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FString Description;

	/**
	 * Whether this is the default changelist, which collects files not placed in another changelist.
	 * Its description cannot be edited.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	bool bIsDefault = false;

	/** Number of files in the changelist. */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	int32 NumFiles = 0;
};

/** A file in a pending changelist. Returned by USourceControlToolset::GetChangelistFiles. */
USTRUCT(BlueprintType)
struct FChangelistFileInfo
{
	GENERATED_BODY()

	/** Absolute local path of the file. */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FString FilePath;

	/** Content path of the asset in the file. Empty for files that are not content (source, config, etc.). */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FString ContentPath;

	/** What is pending for the file: "edit", "add", "delete" or "other". */
	UPROPERTY(BlueprintReadOnly, Category = "SourceControlToolset")
	FString Action;
};

/**
 * Provides source-control operations for assets, like status queries and revision history,
 * and the ability to temporarily load previous revisions of assets.
 */
UCLASS(BlueprintType, MinimalAPI)
class USourceControlToolset : public UToolsetDefinition
{
	GENERATED_BODY()
public:

	/**
	 * Returns the source-control state for an asset
	 * @param AssetPath Content path of the asset.
	 * @return The asset's source-control state.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SourceControlToolset")
	static FAssetSourceControlState GetAssetSourceControlState(const FString& AssetPath);

	/**
	 * Loads a historical revision of an asset alongside the currently loaded one
	 * and returns the loaded asset's content path.
	 *
	 * The returned path refers to a package that should be treated as read-only.
	 * The loaded package is kept in memory until garbage collection runs.
	 *
	 * @param AssetPath Content path of the asset (e.g. "/Game/Foo/MyAsset").
	 * @param Revision Provider-specific revision identifier. Empty loads the latest revision.
	 * @return The content path of the loaded revision.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SourceControlToolset")
	static UAsyncFunctionResultString* LoadAssetRevision(
		const FString& AssetPath, const FString& Revision);

	/**
	 * Loads an asset file from disk as a temporary copy and returns its content path.
	 * Use it for a version that is not in the asset's own history, such as a file
	 * written by "p4 print" from another branch. Treat the loaded asset as read-only.
	 *
	 * @param FilePath Absolute path of a .uasset or .umap file.
	 * @param OriginalAssetPath Content path the file is a version of. Empty when unknown.
	 * @return The content path of the loaded temporary asset.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read", PythonCallable), Category = "SourceControlToolset")
	static FString LoadAssetFromFile(const FString& FilePath, const FString& OriginalAssetPath);

	/**
	 * Returns the source-control revision history for an asset, newest first.
	 * @param AssetPath Content path of the asset (e.g. "/Game/Foo/MyAsset").
	 * @return The revision history in newest-first order.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SourceControlToolset")
	static UToolCallAsyncResultAssetRevisions* ListAssetRevisions(
		const FString& AssetPath);

	/**
	 * Creates a new pending changelist and moves the specified files into it.
	 *
	 * @param AssetPaths Files to move into the new changelist, as content paths or absolute local file
	 *        paths. Each must have something pending. May be empty to create an empty changelist.
	 * @param Description Description for the changelist.
	 * @return Provider-specific identifier for the new changelist (e.g. the
	 *         Perforce changelist number as a string).
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SourceControlToolset")
	static UAsyncFunctionResultString* CreateChangelist(
		const TArray<FString>& AssetPaths, const FString& Description);

	/**
	 * Returns the content paths of all assets you currently have open in source control
	 * (checked out, marked for add, or marked for delete).
	 *
	 * Non-content files (source, config, etc.) and anything that doesn't map to a mounted
	 * content root are omitted. Files marked for delete are still listed.
	 *
	 * @return Content paths of the opened assets.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SourceControlToolset")
	static TArray<FString> GetCheckedOutAssets();

	/**
	 * Validates a pending changelist the way the submit check does: the registered validators run
	 * on the changelist itself and on the assets it contains. Use this rather than validating the
	 * changelist's assets individually, which skips the changelist-level checks.
	 *
	 * @param ChangelistId The identifier of a pending changelist.
	 * @return The overall verdict with the errors and warnings found.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SourceControlToolset")
	static FChangelistValidationResult ValidateChangelist(const FString& ChangelistId);

	/**
	 * Lists the pending changelists, including the default changelist.
	 *
	 * @return The pending changelists.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SourceControlToolset")
	static TArray<FChangelistInfo> ListChangelists();

	/**
	 * Lists the files in a pending changelist, including files that are not content.
	 *
	 * @param ChangelistId The identifier of a pending changelist.
	 * @return The files in the changelist.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SourceControlToolset")
	static TArray<FChangelistFileInfo> GetChangelistFiles(const FString& ChangelistId);

	/**
	 * Moves files into an existing pending changelist.
	 *
	 * @param ChangelistId The identifier of the changelist to move the files into.
	 * @param Files Files to move, as content paths or absolute local file paths. Each must have
	 *        something pending.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SourceControlToolset")
	static UAsyncFunctionResultVoid* MoveFilesToChangelist(
		const FString& ChangelistId, const TArray<FString>& Files);

	/**
	 * Replaces the description of a pending changelist. Use this rather than running p4 commands
	 * directly.
	 *
	 * The default changelist's description cannot be edited; to give its files a description, create
	 * a changelist with CreateChangelist and move the files into it with MoveFilesToChangelist.
	 *
	 * @param ChangelistId The identifier of a pending changelist.
	 * @param Description The new description. Must not be empty.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SourceControlToolset")
	static UAsyncFunctionResultVoid* EditChangelistDescription(
		const FString& ChangelistId, const FString& Description);

	/**
	 * Submits a pending changelist after validating it, and fails with the validation errors if it
	 * does not pass. Invokes the Submit Tool when one is available, as the Submit action in the
	 * Changelists window does; the user completes the submit there, so the changelist is not yet
	 * submitted when this returns. Otherwise submits it directly. Use this rather than submitting by
	 * any other route.
	 *
	 * @param ChangelistId The identifier of a pending changelist.
	 * @return A message saying whether the changelist was submitted or the Submit Tool was invoked.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "SourceControlToolset")
	static UAsyncFunctionResultString* SubmitChangelist(const FString& ChangelistId);

	//~ Begin UToolsetDefinition Interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End UToolsetDefinition Interface
};
