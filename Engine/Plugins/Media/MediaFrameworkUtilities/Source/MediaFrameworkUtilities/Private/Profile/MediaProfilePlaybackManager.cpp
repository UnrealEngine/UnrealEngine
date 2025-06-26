// Copyright Epic Games, Inc. All Rights Reserved.


#include "Profile/MediaProfilePlaybackManager.h"

#include "MediaPlayer.h"
#include "MediaSource.h"
#include "MediaTexture.h"
#include "Profile/MediaProfile.h"

namespace MediaProfilePlaybackManager
{
	const FString DefaultMediaTexturesPath = TEXT("/MediaFrameworkUtilities/DefaultMediaTextures");
	const FString DefaultMediaTextureName = TEXT("MediaProfileTexture");
}

UMediaProfilePlaybackManager::UMediaProfilePlaybackManager(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	constexpr int32 NumMediaTextures = 16;
	for (int32 TextureIndex = 1; TextureIndex <= NumMediaTextures; ++TextureIndex)
	{
		const FString IndexStr = TextureIndex > 9 ? FString::FromInt(TextureIndex) : TEXT("0") + FString::FromInt(TextureIndex);
		const FString TextureAssetName = FString::Format(TEXT("{0}_{1}"), {
			MediaProfilePlaybackManager::DefaultMediaTextureName,
			IndexStr });
		
		const FString Path = FString::Format(TEXT("{0}/{1}.{1}"), {
			MediaProfilePlaybackManager::DefaultMediaTexturesPath,
			TextureAssetName });

		MediaSourceTextures.Add(TSoftObjectPtr<UMediaTexture>(FSoftObjectPath(Path)));
	}
}

UMediaTexture* UMediaProfilePlaybackManager::GetSourceMediaTextureFromIndex(int32 InMediaSourceIndex) const
{
	if (!MediaSourceTextures.IsValidIndex(InMediaSourceIndex))
	{
		return nullptr;
	}

	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return nullptr;
	}
	
	if (InMediaSourceIndex >= MediaProfile->NumMediaSources())
	{
		return nullptr;	
	}

	return MediaSourceTextures[InMediaSourceIndex].LoadSynchronous();
}

UMediaTexture* UMediaProfilePlaybackManager::GetSourceMediaTexture(UMediaSource* InMediaSource) const
{
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return nullptr;
	}
	
	int32 MediaSourceIndex = MediaProfile->FindMediaSourceIndex(InMediaSource);
	return GetSourceMediaTextureFromIndex(MediaSourceIndex);
}

UMediaTexture* UMediaProfilePlaybackManager::OpenSourceFromIndex(int32 InMediaSourceIndex)
{
	if (!MediaSourceTextures.IsValidIndex(InMediaSourceIndex))
	{
		return nullptr;
	}
	
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return nullptr;
	}
	
	if (InMediaSourceIndex < 0 || InMediaSourceIndex >= MediaProfile->NumMediaSources())
	{
		return nullptr;
	}

	UMediaSource* MediaSource = MediaProfile->GetMediaSource(InMediaSourceIndex);
	UMediaPlayer* MediaSourcePlayer = FindOrCreateMediaPlayerForIndex(InMediaSourceIndex);	
	if (MediaSourcePlayer->IsPlaying())
	{
		// If the media source is already being played, simply return the media texture
		if (MediaSourcePlayer->GetUrl() == MediaSource->GetUrl())
		{
			return MediaSourceTextures[InMediaSourceIndex].LoadSynchronous();
		}
	}

	FMediaPlayerOptions Options;
	Options.PlayOnOpen = EMediaPlayerOptionBooleanOverride::Enabled;
	Options.Loop = EMediaPlayerOptionBooleanOverride::Enabled;
	
	if (MediaSourcePlayer->OpenSourceWithOptions(MediaSource, Options))
	{
		return MediaSourceTextures[InMediaSourceIndex].LoadSynchronous();
	}
	
	// If the media player was unable to open the source, return nullptr to indicate that the media texture will not be displaying the media source
	return nullptr;
}

UMediaTexture* UMediaProfilePlaybackManager::OpenSource(UMediaSource* InMediaSource)
{
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return nullptr;
	}
	
	int32 MediaSourceIndex = MediaProfile->FindMediaSourceIndex(InMediaSource);
	return OpenSourceFromIndex(MediaSourceIndex);
}

void UMediaProfilePlaybackManager::CloseSourceFromIndex(int32 InMediaSourceIndex, bool bDestroyMediaPlayer)
{
	if (!MediaSourcePlayers.Contains(InMediaSourceIndex))
	{
		return;
	}

	MediaSourcePlayers[InMediaSourceIndex]->Close();

	if (bDestroyMediaPlayer)
	{
		MediaSourcePlayers.Remove(InMediaSourceIndex);
	}
}

void UMediaProfilePlaybackManager::CloseSource(UMediaSource* InMediaSource, bool bDestroyMediaPlayer)
{
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return;
	}
	
	int32 MediaSourceIndex = MediaProfile->FindMediaSourceIndex(InMediaSource);
	CloseSourceFromIndex(MediaSourceIndex, bDestroyMediaPlayer);
}

UMediaPlayer* UMediaProfilePlaybackManager::FindOrCreateMediaPlayerForIndex(int32 InMediaSourceIndex)
{
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return nullptr;
	}
	
	if (InMediaSourceIndex < 0 || InMediaSourceIndex >= MediaProfile->NumMediaSources())
	{
		return nullptr;
	}

	if (!MediaSourcePlayers.Contains(InMediaSourceIndex))
	{
		UMediaPlayer* NewMediaPlayer = NewObject<UMediaPlayer>(this);
		if (UMediaTexture* MediaTexture = GetSourceMediaTextureFromIndex(InMediaSourceIndex))
		{
			MediaTexture->SetMediaPlayer(NewMediaPlayer);
		}
		
		MediaSourcePlayers.Add(InMediaSourceIndex, NewMediaPlayer);
	}

	return MediaSourcePlayers[InMediaSourceIndex];
}

UMediaProfile* UMediaProfilePlaybackManager::GetOwningMediaProfile() const
{
	return GetTypedOuter<UMediaProfile>();
}
