// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LevelSequenceShotMetaDataLibrary.generated.h"

#define UE_API LEVELSEQUENCE_API

class ULevelSequence;
struct FAssetData;

/**
 * Manages ULevelSequence meta data that is common for rating shots in cinematic workflows.
 * Manages access to UMovieSceneShotsMetaData for ULevelSequences.
 */
UCLASS(MinimalAPI)
class ULevelSequenceShotMetaDataLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	
	/**
	 * Gets whether the user has marked this shot as no good.
	 * @return Whether the value was set by the user.
	 */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool GetIsNoGood(const ULevelSequence* InLevelSequence, bool& bOutNoGood);
	/**
	 * Gets whether this was flagged by a user.
	 * @return Whether the value was set by the user.
	 */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool GetIsFlagged(const ULevelSequence* InLevelSequence, bool& bOutIsFlagged);
	/**
	 * Gets the favorite rating. The favorite rating is like a star rating, usually 1-3 if it was rated.
	 * @return Whether the value was set by the user.
	 */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool GetFavoriteRating(const ULevelSequence* InLevelSequence, int32& OutFavoriteRating);

	/** @return Whether the user has ever set a value for this property. */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool HasIsNoGood(const ULevelSequence* InLevelSequence);
	/** @return Whether the user has ever set a value for this property. */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool HasIsFlagged(const ULevelSequence* InLevelSequence);
	/** @return Whether the user has ever set a value for this property. */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool HasFavoriteRating(const ULevelSequence* InLevelSequence);

	/** Sets whether the user has marked this shot as no good. */
	UFUNCTION(BlueprintCallable, Category = "Level Sequence")
	static UE_API void SetIsNoGood(ULevelSequence* InLevelSequence, bool bInIsNoGood);
	/** Sets whether this was flagged by a user. */
	UFUNCTION(BlueprintCallable, Category = "Level Sequence")
	static UE_API void SetIsFlagged(ULevelSequence* InLevelSequence, bool bInIsFlagged);
	/** Sets the favorite rating. The favorite rating is like a star rating, usually 1-3 if it was rated. */
	UFUNCTION(BlueprintCallable, Category = "Level Sequence")
	static UE_API void SetFavoriteRating(ULevelSequence* InLevelSequence, int32 InFavoriteRating);

	/** Clear the IsNoGood flag. */
	UFUNCTION(BlueprintCallable, Category = "Level Sequence")
	static UE_API void ClearIsNoGood(ULevelSequence* InLevelSequence);
	/** Clear IsFlagged flag. */
	UFUNCTION(BlueprintCallable, Category = "Level Sequence")
	static UE_API void ClearIsFlagged(ULevelSequence* InLevelSequence);
	/** Clears the favorite rating. */
	UFUNCTION(BlueprintCallable, Category = "Level Sequence")
	static UE_API void ClearFavoriteRating(ULevelSequence* InLevelSequence);

	/** @return The asset tag for the IsNoGood value. */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API FName GetIsNoGoodAssetTag();
	/** @return The asset tag for the IsFlagged value. */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API FName GetIsFlaggedAssetTag();
	/** @return The asset tag for the FavoriteRating value. */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API FName GetFavoriteRatingAssetTag();

	/**
	 * Gets whether the user has marked this shot as no good.
	 * @return Whether the value was set by the user.
	 */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool GetIsNoGoodByAssetData(const FAssetData& InAssetData, bool& bOutNoGood);
	/**
	 * Gets whether this was flagged by a user.
	 * @return Whether the value was set by the user.
	 */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool GetIsFlaggedByAssetData(const FAssetData& InAssetData, bool& bOutIsFlagged);
	/**
	 * Gets the favorite rating. The favorite rating is like a star rating, usually 1-3 if it was rated.
	 * @return Whether the value was set by the user.
	 */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool GetFavoriteRatingByAssetData(const FAssetData& InAssetData, int32& OutFavoriteRating);
	
	/** @return Whether the user has ever set a value for this property. */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool HasIsNoGoodByAssetData(const FAssetData& InAssetData);
	/** @return Whether the user has ever set a value for this property. */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool HasIsFlaggedByAssetData(const FAssetData& InAssetData);
	/** @return Whether the user has ever set a value for this property. */
	UFUNCTION(BlueprintPure, Category = "Level Sequence")
	static UE_API bool HasFavoriteRatingByAssetData(const FAssetData& InAssetData);
};

#undef UE_API
