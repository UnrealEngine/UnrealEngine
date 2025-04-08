// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Library/MediaViewerLibraryDynamicGroup.h"

namespace UE::MediaViewer::Private
{

/**
 * A group that generates entries based on available UMediaTextures.
*/
struct FMediaViewerLibraryMediaTextureGroup : public FMediaViewerLibraryDynamicGroup
{
	FMediaViewerLibraryMediaTextureGroup(const TSharedRef<IMediaViewerLibrary>& InLibrary);
	FMediaViewerLibraryMediaTextureGroup(const TSharedRef<IMediaViewerLibrary>& InLibrary, const FGuid& InId);

	virtual ~FMediaViewerLibraryMediaTextureGroup() override = default;

protected:
	static TArray<TSharedRef<FMediaViewerLibraryItem>> GetMediaTextureItems();
};

} // UE::MediaViewer::Private
