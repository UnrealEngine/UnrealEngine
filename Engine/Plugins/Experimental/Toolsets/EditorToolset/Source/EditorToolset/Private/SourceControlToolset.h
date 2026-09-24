// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "AsyncFunctionResult/AsyncFunctionResultString.h"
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
	 * Returns the source-control revision history for an asset, newest first.
	 * @param AssetPath Content path of the asset (e.g. "/Game/Foo/MyAsset").
	 * @return The revision history in newest-first order.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SourceControlToolset")
	static UToolCallAsyncResultAssetRevisions* ListAssetRevisions(
		const FString& AssetPath);

	/**
	 * Creates a new pending changelist and moves the specified assets into it.
	 *
	 * @param AssetPaths Content paths of assets to move into the new changelist.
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

	//~ Begin UToolsetDefinition Interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End UToolsetDefinition Interface
};
