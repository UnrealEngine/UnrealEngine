// Copyright Epic Games, Inc. All Rights Reserved.

#include "Library/MediaViewerLibraryMediaTextureGroup.h"

#include "ImageViewers/MediaTextureImageViewer.h"
#include "Library/MediaViewerLibraryItem.h"
#include "MediaTexture.h"
#include "UObject/UObjectIterator.h"

#define LOCTEXT_NAMESPACE "MediaViewerLibraryMediaTextureGroup"

namespace UE::MediaViewer::Private
{

FMediaViewerLibraryMediaTextureGroup::FMediaViewerLibraryMediaTextureGroup(const TSharedRef<IMediaViewerLibrary>& InLibrary)
	: FMediaViewerLibraryMediaTextureGroup(InLibrary, FGuid::NewGuid())
{
}

FMediaViewerLibraryMediaTextureGroup::FMediaViewerLibraryMediaTextureGroup(const TSharedRef<IMediaViewerLibrary>& InLibrary,
	const FGuid& InGuid)
	: FMediaViewerLibraryDynamicGroup(
		InLibrary,
		InGuid,
		LOCTEXT("MediaTextures", "Media Textures"),
		LOCTEXT("MediaTexturesTooltip", "The available media textures."),
		FGenerateItems::CreateStatic(&FMediaViewerLibraryMediaTextureGroup::GetMediaTextureItems)
	)
{
}

TArray<TSharedRef<FMediaViewerLibraryItem>> FMediaViewerLibraryMediaTextureGroup::GetMediaTextureItems()
{
	TArray<TSharedRef<FMediaViewerLibraryItem>> MediaTextureItems;

	TSharedRef<FMediaTextureImageViewer::FFactory> Factory = MakeShared<FMediaTextureImageViewer::FFactory>();

	for (UMediaTexture* MediaTexture : TObjectRange<UMediaTexture>())
	{
		if (MediaTexture->IsTemplate())
		{
			continue;
		}

		if (TSharedPtr<FMediaViewerLibraryItem> NewItem = Factory->CreateLibraryItem(TNotNull<UMediaTexture*>(MediaTexture)))
		{
			MediaTextureItems.Add(NewItem.ToSharedRef());
		}
	}

	return MediaTextureItems;
}

} // UE::MediaViewer::Private

#undef LOCTEXT_NAMESPACE
