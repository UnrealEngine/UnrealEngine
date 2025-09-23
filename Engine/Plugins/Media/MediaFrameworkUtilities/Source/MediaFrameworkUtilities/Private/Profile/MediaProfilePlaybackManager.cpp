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

	return GIsRunning ? MediaSourceTextures[InMediaSourceIndex].LoadSynchronous() : nullptr;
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

bool UMediaProfilePlaybackManager::IsValidSourceMediaTexture(UMediaTexture* InMediaTexture, int32& OutMediaSourceIndex) const
{
	OutMediaSourceIndex = INDEX_NONE;
	
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return false;
	}
	
	int32 MediaSourceIndex;
	if (MediaSourceTextures.Find(InMediaTexture, MediaSourceIndex))
	{
		if (MediaProfile->NumMediaSources() > MediaSourceIndex)
		{
			OutMediaSourceIndex = MediaSourceIndex;
			return true;
		}
	}

	return false;
}

UMediaTexture* UMediaProfilePlaybackManager::OpenSourceFromIndex(int32 InMediaSourceIndex, void* InConsumer)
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
		
	UMediaTexture* MediaTexture = GetSourceMediaTextureFromIndex(InMediaSourceIndex);
	if (!MediaTexture)
	{
		return nullptr;
	}
	
	UMediaSource* MediaSource = MediaProfile->GetMediaSource(InMediaSourceIndex);
	if (!MediaSource)
	{
		return nullptr;
	}

	UMediaPlayer* MediaSourcePlayer = FindOrCreateMediaPlayerForIndex(InMediaSourceIndex);

	MediaTexture->SetMediaPlayer(MediaSourcePlayer);
	
	if (!MediaSourcePlayer->IsClosed())
	{
		// If the media source is already open, simply return the media texture
		if (MediaSourcePlayer->GetUrl() == MediaSource->GetUrl())
		{
			RegisterMediaSourceConsumer(MediaSourcePlayer, InConsumer);
			return MediaTexture;
		}
	}

	FMediaPlayerOptions Options;
	Options.PlayOnOpen = EMediaPlayerOptionBooleanOverride::Enabled;
	Options.Loop = EMediaPlayerOptionBooleanOverride::Enabled;
	
	if (MediaSourcePlayer->OpenSourceWithOptions(MediaSource, Options))
	{
		RegisterMediaSourceConsumer(MediaSourcePlayer, InConsumer);
		return MediaTexture;
	}
	
	// If the media player was unable to open the source, return nullptr to indicate that the media texture will not be displaying the media source
	return nullptr;
}

UMediaTexture* UMediaProfilePlaybackManager::OpenSource(UMediaSource* InMediaSource, void* InConsumer)
{
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return nullptr;
	}
	
	int32 MediaSourceIndex = MediaProfile->FindMediaSourceIndex(InMediaSource);
	return OpenSourceFromIndex(MediaSourceIndex, InConsumer);
}

bool UMediaProfilePlaybackManager::IsSourceOpenFromIndex(int32 InMediaSourceIndex, void* InConsumer) const
{
	if (!MediaSourceTextures.IsValidIndex(InMediaSourceIndex))
	{
		return false;
	}
	
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return false;
	}
	
	if (InMediaSourceIndex < 0 || InMediaSourceIndex >= MediaProfile->NumMediaSources())
	{
		return false;
	}

	if (!MediaSourcePlayers.Contains(InMediaSourceIndex))
	{
		return false;
	}

	const TObjectPtr<UMediaPlayer>& MediaPlayer = MediaSourcePlayers[InMediaSourceIndex];
	const bool bIsOpen = !MediaPlayer->IsClosed();

	if (InConsumer != nullptr)
	{
		const bool bHasConsumer = SourceConsumers.Contains(MediaPlayer) && SourceConsumers[MediaPlayer].Contains(InConsumer);
		return bIsOpen && bHasConsumer;
	}
	
	return bIsOpen;
}

bool UMediaProfilePlaybackManager::IsSourceOpen(UMediaSource* InMediaSource, void* InConsumer) const
{
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return false;
	}
	
	int32 MediaSourceIndex = MediaProfile->FindMediaSourceIndex(InMediaSource);
	return IsSourceOpenFromIndex(MediaSourceIndex, InConsumer);
}

void UMediaProfilePlaybackManager::CloseSourceFromIndex(int32 InMediaSourceIndex, const FCloseSourceArgs& InArgs)
{
	if (!MediaSourcePlayers.Contains(InMediaSourceIndex))
	{
		return;
	}

	UMediaPlayer* MediaPlayer = MediaSourcePlayers[InMediaSourceIndex];
	UnregisterMediaSourceConsumer(MediaPlayer, InArgs.Consumer);
	
	const bool bStillHasConsumers = GetMediaSourceConsumerCount(MediaPlayer) > 0;
	if ((!bStillHasConsumers && !InArgs.bSoftClose) || InArgs.bForceClose)
	{
		MediaPlayer->Close();
		if (UMediaTexture* MediaTexture = GetSourceMediaTextureFromIndex(InMediaSourceIndex))
		{
			MediaTexture->SetMediaPlayer(nullptr);
		}
	
		if (InArgs.bDestroyMediaPlayer)
		{
			SourceConsumers.Remove(MediaSourcePlayers[InMediaSourceIndex]);
			MediaSourcePlayers.Remove(InMediaSourceIndex);
		}
	}
}

void UMediaProfilePlaybackManager::CloseSource(UMediaSource* InMediaSource, const FCloseSourceArgs& InArgs)
{
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return;
	}
	
	int32 MediaSourceIndex = MediaProfile->FindMediaSourceIndex(InMediaSource);
	CloseSourceFromIndex(MediaSourceIndex, InArgs);
}

void UMediaProfilePlaybackManager::CloseSourcesForConsumer(const FCloseSourceArgs& InArgs)
{
	TArray<TObjectPtr<UMediaPlayer>> MediaPlayersUsedByConsumer;
	for (const TPair<TObjectPtr<UMediaPlayer>, TSet<void*>>& Pair : SourceConsumers)
	{
		if (Pair.Value.Contains(InArgs.Consumer))
		{
			MediaPlayersUsedByConsumer.Add(Pair.Key);
		}
	}

	for (const TObjectPtr<UMediaPlayer>& MediaPlayer : MediaPlayersUsedByConsumer)
	{
		if (const int32* MediaSourceIndex = MediaSourcePlayers.FindKey(MediaPlayer))
		{
			CloseSourceFromIndex(*MediaSourceIndex, InArgs);
		}
	}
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
		MediaSourcePlayers.Add(InMediaSourceIndex, NewMediaPlayer);
	}

	return MediaSourcePlayers[InMediaSourceIndex];
}

void UMediaProfilePlaybackManager::ChangeMediaSourceIndex(int32 InOriginalMediaSourceIndex, int32 InNewMediaSourceIndex)
{
	UMediaProfile* MediaProfile = GetOwningMediaProfile();
	if (!MediaProfile)
	{
		return;
	}

	if (InOriginalMediaSourceIndex == InNewMediaSourceIndex)
	{
		return;
	}
	
	// First, remove the existing media player from the list of media players and shift all slots below it up one
	UMediaPlayer* MediaPlayer = nullptr;
	if (InOriginalMediaSourceIndex != INDEX_NONE)
	{
		MediaPlayer = MediaSourcePlayers.Contains(InOriginalMediaSourceIndex) ? MediaSourcePlayers[InOriginalMediaSourceIndex] : nullptr;
		int32 LastIndex = INDEX_NONE;
		for (int32 Index = InOriginalMediaSourceIndex + 1; Index < MediaProfile->NumMediaSources(); ++Index)
		{
			if (MediaSourcePlayers.Contains(Index))
			{
				MediaSourcePlayers.Add(Index - 1, MediaSourcePlayers[Index]);
				LastIndex = Index;
			}
		}

		if (LastIndex != INDEX_NONE)
		{
			MediaSourcePlayers.Remove(LastIndex);
		}
	}

	// Second, insert the media player back into the list, shifting all slots at or below that index down one
	if (InNewMediaSourceIndex != INDEX_NONE)
	{
		for (int32 Index = MediaProfile->NumMediaSources() - 1; Index >= InNewMediaSourceIndex; --Index)
		{
			if (MediaSourcePlayers.Contains(Index))
			{
				MediaSourcePlayers.Add(Index + 1, MediaSourcePlayers[Index]);
			}
		}

		if (MediaPlayer)
		{
			MediaSourcePlayers.Add(InNewMediaSourceIndex, MediaPlayer);
		}
	}
	else
	{
		SourceConsumers.Remove(MediaPlayer);
	}

	// Finally, refresh all media textures to have the correct media player attached
	for (int32 Index = 0; Index < MediaSourceTextures.Num(); ++Index)
	{
		if (UMediaTexture* MediaTexture = GetSourceMediaTextureFromIndex(Index))
		{
			if (MediaSourcePlayers.Contains(Index))
			{
				MediaTexture->SetMediaPlayer(MediaSourcePlayers[Index]);
			}
			else
			{
				MediaTexture->SetMediaPlayer(nullptr);
			}
		}
	}
}

UMediaProfile* UMediaProfilePlaybackManager::GetOwningMediaProfile() const
{
	return GetTypedOuter<UMediaProfile>();
}

void UMediaProfilePlaybackManager::RegisterMediaSourceConsumer(UMediaPlayer* InMediaPlayer, void* InConsumer)
{
	if (InConsumer)
	{
		if (SourceConsumers.Contains(InMediaPlayer))
		{
			SourceConsumers[InMediaPlayer].Add(InConsumer);
		}
		else
		{
			SourceConsumers.Add(InMediaPlayer, TSet<void*> { InConsumer });
		}
	}
}

void UMediaProfilePlaybackManager::UnregisterMediaSourceConsumer(UMediaPlayer* InMediaPlayer, void* InConsumer)
{
	if (InConsumer)
	{
		if (SourceConsumers.Contains(InMediaPlayer))
		{
			SourceConsumers[InMediaPlayer].Remove(InConsumer);
		}
	}
}

int32 UMediaProfilePlaybackManager::GetMediaSourceConsumerCount(UMediaPlayer* InMediaPlayer) const
{
	if (SourceConsumers.Contains(InMediaPlayer))
	{
		return SourceConsumers[InMediaPlayer].Num();
	}

	return 0;
}
