// Copyright Epic Games, Inc. All Rights Reserved.

#include "Library/MediaViewerLibraryTextureRenderTarget2DGroup.h"

#include "Engine/TextureRenderTarget2D.h"
#include "ImageViewers/TextureRenderTarget2DImageViewer.h"
#include "Library/MediaViewerLibraryItem.h"
#include "MediaViewerUtils.h"
#include "UObject/UObjectIterator.h"

#define LOCTEXT_NAMESPACE "MediaViewerLibraryTextureRenderTarget2DGroup"

namespace UE::MediaViewer::Private
{

FMediaViewerLibraryTextureRenderTarget2DGroup::FMediaViewerLibraryTextureRenderTarget2DGroup(const TSharedRef<IMediaViewerLibrary>& InLibrary)
	: FMediaViewerLibraryTextureRenderTarget2DGroup(InLibrary, FGuid::NewGuid())
{
}

FMediaViewerLibraryTextureRenderTarget2DGroup::FMediaViewerLibraryTextureRenderTarget2DGroup(const TSharedRef<IMediaViewerLibrary>& InLibrary, 
	const FGuid& InGuid)
	: FMediaViewerLibraryDynamicGroup(
		InLibrary,
		InGuid,
		LOCTEXT("RenderTargets", "Render Targets"),
		LOCTEXT("RenderTargetsTooltip", "The available render targets."),
		FGenerateItems::CreateStatic(&FMediaViewerLibraryTextureRenderTarget2DGroup::GetTextureRenderTarget2DItems)
	)
{
}

TArray<TSharedRef<FMediaViewerLibraryItem>> FMediaViewerLibraryTextureRenderTarget2DGroup::GetTextureRenderTarget2DItems()
{
	TArray<TSharedRef<FMediaViewerLibraryItem>> TextureRenderTarget2DItems;

	TSharedRef<FTextureRenderTarget2DImageViewer::FFactory> Factory = MakeShared<FTextureRenderTarget2DImageViewer::FFactory>();

	for (UTextureRenderTarget2D* TextureRenderTarget2D : TObjectRange<UTextureRenderTarget2D>())
	{
		if (TextureRenderTarget2D->IsTemplate())
		{
			continue;
		}

		if (TSharedPtr<FMediaViewerLibraryItem> NewItem = Factory->CreateLibraryItem(TNotNull<UTextureRenderTarget2D*>(TextureRenderTarget2D)))
		{
			TextureRenderTarget2DItems.Add(NewItem.ToSharedRef());
		}
	}

	return TextureRenderTarget2DItems;
}

} // UE::MediaViewer::Private

#undef LOCTEXT_NAMESPACE
