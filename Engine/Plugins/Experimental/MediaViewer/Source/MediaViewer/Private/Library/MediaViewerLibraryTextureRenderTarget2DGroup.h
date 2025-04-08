// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Library/MediaViewerLibraryDynamicGroup.h"

namespace UE::MediaViewer::Private
{

/**
 * A group that generates entries based on available UTextureRenderTarget2Ds.
*/
struct FMediaViewerLibraryTextureRenderTarget2DGroup : public FMediaViewerLibraryDynamicGroup
{
	FMediaViewerLibraryTextureRenderTarget2DGroup(const TSharedRef<IMediaViewerLibrary>& InLibrary);
	FMediaViewerLibraryTextureRenderTarget2DGroup(const TSharedRef<IMediaViewerLibrary>& InLibrary, const FGuid& InId);

	virtual ~FMediaViewerLibraryTextureRenderTarget2DGroup() override = default;

protected:
	static TArray<TSharedRef<FMediaViewerLibraryItem>> GetTextureRenderTarget2DItems();
};

} // UE::MediaViewer::Private
