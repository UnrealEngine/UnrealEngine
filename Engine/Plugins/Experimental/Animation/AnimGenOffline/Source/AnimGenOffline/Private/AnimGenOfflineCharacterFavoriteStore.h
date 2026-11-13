// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimGenOfflineCharacterFavorite.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Internationalization/Text.h"
#include "ISourceControlProvider.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"

struct FAssetData;
class FObjectThumbnail;
class UAnimGenOfflineCharacterFavoriteAsset;

namespace UE::AnimGenOffline
{
	class FAnimGenOfflineRegistry;

	struct FAnimGenOfflineStoredCharacterFavorite
	{
		FAnimGenOfflineCharacterFavorite Favorite;
		TSoftObjectPtr<UAnimGenOfflineCharacterFavoriteAsset> Asset;
		FSoftObjectPath DefaultThumbnailAssetPath;
		bool bIsPluginDefault = false;
		bool bHasRegistryMetadata = false;
	};

	struct FAnimGenOfflineCharacterFavoriteEnvironment
	{
		TMap<FSoftClassPath, FSoftObjectPath> GeneratorMeshes;
		TFunction<bool(const FSoftObjectPath& AssetPath, bool bSkeletalMesh)> IsAssetAvailable;
		TFunction<bool(const FSoftObjectPath& AssetPath)> IsRetargeterAvailable;
		TFunction<bool(const FSoftClassPath& ClassPath)> IsActorClassAvailable;

		bool IsAvailable(const FAnimGenOfflineCharacterFavorite& Favorite) const;
		bool IsAvailable(const FAnimGenOfflineCharacterSettings& Settings) const;
		FText GetIncompleteReason(const FAnimGenOfflineCharacterSettings& Settings) const;
	};

	struct FAnimGenOfflineCharacterFavoriteSaveResult
	{
		bool bSaved = false;
		FText Error;
	};

	// Project favorites are independent assets so unrelated edits never contend for one binary file.
	class FAnimGenOfflineCharacterFavoriteStore
	{
	public:
		explicit FAnimGenOfflineCharacterFavoriteStore(FAnimGenOfflineRegistry& InRegistry);

		static FName GetProjectFavoritePackagePath();

		// Favorites saved by earlier versions live here and are still discovered on load.
		static FName GetLegacyProjectFavoritePackagePath();

		// Always keeps the favorites that did read, and reports the ones skipped along the way through OutError.
		bool Load(FText& OutError, bool bAllowSynchronousLoads = true);

		// True once Load or LoadAssets has run. Favorites can only be saved through a loaded store.
		bool IsLoaded() const;
		const TArray<FAnimGenOfflineStoredCharacterFavorite>& GetFavorites() const;
		bool IsFavoriteNameAvailable(const FString& Name, FName FavoriteIdToIgnore = NAME_None) const;

		FAnimGenOfflineCharacterFavoriteSaveResult SaveFavorite(
			const FAnimGenOfflineCharacterFavorite& Favorite,
			bool bAddNewAssetToSourceControl = false);
		UAnimGenOfflineCharacterFavoriteAsset* LoadFavoriteAsset(FName FavoriteId, bool bAllowSynchronousLoad = true) const;
		FAnimGenOfflineCharacterFavoriteSaveResult DuplicateFavorite(
			FName SourceFavoriteId,
			const FAnimGenOfflineCharacterFavorite& Favorite,
			bool bAddNewAssetToSourceControl = false);
		FAnimGenOfflineCharacterFavoriteSaveResult RemoveFavorite(FName FavoriteId);
		FAnimGenOfflineCharacterFavoriteSaveResult SaveThumbnail(FName FavoriteId, TArrayView64<const FColor> Bitmap);
		bool IsSourceControlAvailable() const;
		void GetFavoriteFilenames(TArray<FString>& OutFilenames) const;
		void GetLocalFavoriteIds(TSet<FName>& OutFavoriteIds, EStateCacheUsage::Type StateCacheUsage = EStateCacheUsage::ForceUpdate) const;
		bool CanAddFavoriteToSourceControl(FName FavoriteId) const;
		bool AddFavoriteToSourceControl(FName FavoriteId, FText& OutError) const;

	private:
#if WITH_DEV_AUTOMATION_TESTS
		friend class FAnimGenOfflinePluginDefaultFavoriteUpdateTest;
		friend class FAnimGenOfflineAssembledFavoriteDuplicateTest;
		friend class FAnimGenOfflineAssembledSourceIntentTest;
		friend class FAnimGenOfflineCharacterFavoritePartialLoadTest;
		friend class FAnimGenOfflineCharacterFavoriteBlueprintDefaultsTest;
		friend class FAnimGenOfflineFavoritePreloadOnlyTest;
		friend class FAnimGenOfflineCharacterFavoriteSaveRollbackRegression337540Test;
		friend class FAnimGenOfflineCharacterFavoriteStaleOverrideRegression337541Test;
		friend class FAnimGenOfflineCharacterFavoriteOptionalSourceControlTest;
		friend class FAnimGenOfflineCharacterFavoriteThumbnailUndoTest;
		friend class FAnimGenOfflineCharacterFavoriteThumbnailPersistenceTest;
#endif

		void LoadAssets(TConstArrayView<FAssetData> AssetDataList, bool bAllowSynchronousLoads = true);
		FAnimGenOfflineCharacterFavoriteSaveResult SaveFavorite(
			const FAnimGenOfflineCharacterFavorite& Favorite,
			bool bAddNewAssetToSourceControl,
			FObjectThumbnail* Thumbnail);
		static bool ApplyThumbnail(UAnimGenOfflineCharacterFavoriteAsset& Asset, FObjectThumbnail& Thumbnail,
			TFunction<bool(const FString& Filename, FText& OutError)> PrepareFile = {});
		UAnimGenOfflineCharacterFavoriteAsset* CreateFavoriteAsset(
			const FAnimGenOfflineCharacterFavorite& Favorite,
			bool bOverridesPluginDefault,
			FText& OutError) const;
		FAnimGenOfflineCharacterFavoriteSaveResult SaveAsset(
			UAnimGenOfflineCharacterFavoriteAsset& Asset,
			bool bNewAsset,
			bool bAddNewAssetToSourceControl = false) const;
		FAnimGenOfflineStoredCharacterFavorite* FindFavorite(FName FavoriteId);
		const FAnimGenOfflineStoredCharacterFavorite* FindFavorite(FName FavoriteId) const;

		FAnimGenOfflineRegistry& Registry;
		TFunction<bool(const FString& Filename, FText& OutError)> PrepareFavoriteFile;
		TFunction<bool(const FString& Filename, FText& OutError)> PrepareThumbnailFile;
		TFunction<bool(const FString& Filename, FText& OutError)> AddFavoriteFile;
		TFunction<FAnimGenOfflineCharacterFavoriteSaveResult(UAnimGenOfflineCharacterFavoriteAsset& Asset)> SaveFavoriteFile;
		TArray<FAnimGenOfflineStoredCharacterFavorite> Favorites;

		// Favorites dropped by the last load, named so the dialog can surface them instead of only logging.
		TArray<FString> SkippedFavoriteNames;
		bool bLoaded = false;
	};
}
