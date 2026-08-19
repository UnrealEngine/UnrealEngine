// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SAssetPreviewMovie.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "MediaPlayer.h"
#include "MediaSource.h"
#include "MediaTexture.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Images/SImage.h"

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

	ImageBrush = MakeUnique<FSlateImageBrush>(MediaTexture.Get(), InImageSize);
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
	ImageBrush->SetImageSize(InImageSize);
}

void SAssetPreviewMovie::Construct(const FArguments& InArgs, const TSharedRef<FAssetPreviewMoviePlayer>& InMoviePlayer)
{
	MoviePlayer = InMoviePlayer;

	ChildSlot
	[
		SNew(SImage)
		.Image(InMoviePlayer->GetImageBrush())
	];

	SetMoviePath(InArgs._MoviePath);
}

void SAssetPreviewMovie::SetMoviePath(const FSoftObjectPath& InMoviePath)
{
	if(MoviePlayer.IsValid())
	{
		MoviePlayer->PlayMovie(InMoviePath);
	}
}

} // namespace UE::TaggedAssetBrowser
