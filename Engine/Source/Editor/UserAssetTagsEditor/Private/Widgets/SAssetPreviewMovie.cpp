// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SAssetPreviewMovie.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "MediaPlayer.h"
#include "MediaSource.h"
#include "MediaTexture.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SScaleBox.h"

namespace UE::TaggedAssetBrowser
{

FAssetPreviewMoviePlayer::FAssetPreviewMoviePlayer(const FVector2D& InImageSize)
{
	MediaPlayer.Reset(NewObject<UMediaPlayer>(GetTransientPackage()));
	MediaTexture.Reset(NewObject<UMediaTexture>(GetTransientPackage()));

	MediaPlayer->SetLooping(true);
	MediaPlayer->PlayOnOpen = true;
	// Previews are editor UI and should keep running while the user is in PIE.
	MediaPlayer->AffectedByPIEHandling = false;

	MediaTexture->SetMediaPlayer(MediaPlayer.Get());

	ImageBrush = MakeUnique<FSlateImageBrush>(MediaTexture.Get(), FVector2f(InImageSize));
}

FAssetPreviewMoviePlayer::~FAssetPreviewMoviePlayer()
{
	Stop();
}

bool FAssetPreviewMoviePlayer::IsPlayableMovie(const FSoftObjectPath& InMoviePath)
{
	if(InMoviePath.IsAsset() == false)
	{
		return false;
	}

	const IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if(AssetRegistry == nullptr)
	{
		return false;
	}

	const FAssetData MovieAssetData = AssetRegistry->GetAssetByObjectPath(InMoviePath);
	return MovieAssetData.IsInstanceOf(UMediaSource::StaticClass());
}

bool FAssetPreviewMoviePlayer::PlayMovie(const FSoftObjectPath& InMoviePath)
{
	// Asking for the movie already playing leaves it alone rather than restarting it from the top.
	if(IsPlayingMovie(InMoviePath))
	{
		return true;
	}

	CurrentMoviePath.Reset();
	bIsPlaying = false;

	UMediaSource* MediaSource = Cast<UMediaSource>(InMoviePath.TryLoad());
	if(MediaSource == nullptr)
	{
		MediaPlayer->Close();
		return false;
	}

	// Opening is asynchronous, so PlayOnOpen is what actually starts playback once the source is ready. OpenSource
	// closes the player before anything else it does, so a failure here leaves nothing playing either.
	bIsPlaying = MediaPlayer->OpenSource(MediaSource);
	if(bIsPlaying)
	{
		CurrentMoviePath = InMoviePath;
		MediaTexture->UpdateResource();
	}

	return bIsPlaying;
}

void FAssetPreviewMoviePlayer::Stop()
{
	MediaPlayer->Close();
	CurrentMoviePath.Reset();
	bIsPlaying = false;
}

void FAssetPreviewMoviePlayer::SetImageSize(const FVector2D& InImageSize)
{
	ImageBrush->SetImageSize(FVector2f(InImageSize));
}

void FAssetPreviewMoviePlayer::UpdateImageSizeFromMedia()
{
	// An unopened media texture reports a 2x2 placeholder, which would collapse the preview to a dot.
	const int32 Width = MediaTexture->GetWidth();
	const int32 Height = MediaTexture->GetHeight();
	if (Width <= 2 || Height <= 2)
	{
		return;
	}

	const FVector2f MediaSize(Width, Height);
	if (!ImageBrush->GetImageSize().Equals(MediaSize))
	{
		ImageBrush->SetImageSize(MediaSize);
	}
}

void SAssetPreviewMovie::Construct(const FArguments& InArgs, const TSharedRef<FAssetPreviewMoviePlayer>& InMoviePlayer)
{
	MoviePlayer = InMoviePlayer;

	// Scaled to fit rather than filling the slot, because nothing constrains a recording's aspect ratio
	// to whatever box the owner happens to give us. Letterboxing an odd shape is honest; stretching it
	// silently misrepresents the effect being previewed.
	ChildSlot
	[
		SNew(SScaleBox)
		.Stretch(EStretch::ScaleToFit)
		[
			SNew(SImage)
			.Image(InMoviePlayer->GetImageBrush())
		]
	];

	SetMoviePath(InArgs._MoviePath);
}

void SAssetPreviewMovie::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Polled rather than driven by an open callback because the shared player may be switched to another
	// movie by a different widget, and the brush has to follow whatever is actually on screen.
	if (MoviePlayer.IsValid())
	{
		MoviePlayer->UpdateImageSizeFromMedia();
	}
}

void SAssetPreviewMovie::SetMoviePath(const FSoftObjectPath& InMoviePath)
{
	if(MoviePlayer.IsValid())
	{
		MoviePlayer->PlayMovie(InMoviePath);
	}
}

} // namespace UE::TaggedAssetBrowser
