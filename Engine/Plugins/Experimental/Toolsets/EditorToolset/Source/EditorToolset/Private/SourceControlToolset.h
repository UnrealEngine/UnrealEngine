// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolCallAsyncResult.h"
#include "ToolsetRegistry/ToolCallAsyncResultString.h"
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
class UToolCallAsyncResultAssetRevisions : public UToolCallAsyncResult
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
 * Provides source-control operations for assets, like status queries and revision history,
 * and the ability to temporarily load previous revisions of assets.
 */
UCLASS(BlueprintType, MinimalAPI)
class USourceControlToolset : public UToolsetDefinition
{
	GENERATED_BODY()
public:

	/**
	 * Indicates whether the asset at the given path is checked out by the current user.
	 * @param AssetPath Content path of the asset (e.g. "/Game/Foo/MyAsset").
	 * @return True if the asset is checked out by the current user, false otherwise.
	 */
	UFUNCTION(meta = (AICallable), Category = "SourceControlToolset")
	static bool IsAssetCheckedOut(const FString& AssetPath);

	/**
	 * Indicates whether the asset's package can currently be edited (no other user
	 * has it checked out or exclusively locked).
	 * @param AssetPath Content path of the asset (e.g. "/Game/Foo/MyAsset").
	 * @return False if another user holds it, true otherwise.
	 */
	UFUNCTION(meta = (AICallable), Category = "SourceControlToolset")
	static bool CanEditAsset(const FString& AssetPath);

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
	UFUNCTION(meta = (AICallable), Category = "SourceControlToolset")
	static UToolCallAsyncResultString* LoadAssetRevision(
		const FString& AssetPath, const FString& Revision);

	/**
	 * Returns the source-control revision history for an asset, newest first.
	 * @param AssetPath Content path of the asset (e.g. "/Game/Foo/MyAsset").
	 * @return The revision history in newest-first order.
	 */
	UFUNCTION(meta = (AICallable), Category = "SourceControlToolset")
	static UToolCallAsyncResultAssetRevisions* ListAssetRevisions(
		const FString& AssetPath);
};
