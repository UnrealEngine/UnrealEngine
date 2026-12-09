// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Interfaces/IAssetProcessor.h"
#include "Interfaces/IEmbeddingProvider.h"

#include "Serialization/MemoryHasher.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
class FObjectThumbnail;
class UObject;
struct FAssetData;

namespace UE::SemanticSearch
{

/**
 * Load the on-disk cached package thumbnail for an asset and pack it as an FAssetMedia
 * (compressed bytes + MIME type).
 */
SEMANTICSEARCH_API bool LoadPackageThumbnail(const FAssetData& AssetData, FAssetMedia& OutMedia, FString& OutError);

/**
 * The texture an asset chose as its Content Browser thumbnail (FAssetThumbnailPool::CustomThumbnailTagName), or an
 * invalid FAssetData if it has none. Uses on-disk asset registry data only, so it can be called from any thread.
 */
SEMANTICSEARCH_API FAssetData FindCustomThumbnailTexture(const FAssetData& AssetData);

/**
 * Reusable base class for asset processors that operate via on-disk thumbnails.
 */
class FThumbnailBaseAssetProcessor : public IAssetProcessor
{
public:
	virtual bool SupportsSlowPath() const override { return true; }
	/** Also hashes the asset's custom thumbnail, if it has one, because the fast path captions from it. */
	virtual bool GenerateAssetHash(const FAssetData& Asset, FMemoryHasherBlake3& InHasher) const override;
	virtual void GenerateCaptionRequest(const TSharedRef<const FAssetData>& InAsset, bool bUseSlowPath, DerivedData::FRequestOwner& RequestOwner, FOnRequestComplete OnRequestComplete) const override;

protected:
	/**
	 * Whether the fast path may use the thumbnail saved in the asset's own package when the asset has no custom
	 * thumbnail. The fast path always prefers the custom thumbnail, since that is what the Content Browser shows.
	 */
	virtual bool UsesPackageThumbnail() const { return true; }

	/**
	 * Hook for derived classes to perform asset-class-specific preparation before the slow-path render.
	 * The default no-op is sufficient for assets whose thumbnail render only depends on
	 * FAssetCompilingManager-driven async work. Blueprints override this to drive UBP compilation.
	 *
	 * Always called on the game thread inside the slow-path branch.
	 */
	virtual void PrepareAssetForSlowPathRender(UObject* Asset) const {}
};

}
