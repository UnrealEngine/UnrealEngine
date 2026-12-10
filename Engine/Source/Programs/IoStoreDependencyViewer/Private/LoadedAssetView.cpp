// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoadedAssetView.h"
#include "AssetCollection.h"

FLoadedAssetView::FLoadedAssetView(FAssetCollection&& Source)
	: AllAssets(MoveTemp(Source.AllAssets))
	, ChunkIdToAsset(MoveTemp(Source.ChunkIdToAsset))
	, PackageIdToAsset(MoveTemp(Source.PackageIdToAsset))
	, PackageIdToReferencers(MoveTemp(Source.PackageIdToReferencers))
	, ContainerChunkMaps(MoveTemp(Source.ContainerChunkMaps))
{
	// Moved, not copied: the containers hold TSharedPtr<FIoStoreAssetInfo>, so copying ~4.5M of
	// them would mean that many atomic refcount bumps and a full rehash of every map, on every
	// load. Moving costs nothing and the source is finished with.
}

TSharedRef<const FLoadedAssetView> FLoadedAssetView::Empty()
{
	// Shared, because every caller before the first load wants the same empty graph and none of
	// them can mutate it.
	static const TSharedRef<const FLoadedAssetView> EmptyView = MakeShareable(new FLoadedAssetView());
	return EmptyView;
}
