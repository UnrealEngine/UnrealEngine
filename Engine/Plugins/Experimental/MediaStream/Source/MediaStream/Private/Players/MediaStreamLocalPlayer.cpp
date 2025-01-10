// Copyright Epic Games, Inc. All Rights Reserved.

#include "Players/MediaStreamLocalPlayer.h"

#include "CoreGlobals.h"
#include "LevelSequence.h"
#include "MediaPlaylist.h"
#include "MediaStream.h"
#include "MediaStreamModule.h"
#include "MediaStreamSchemeHandlerManager.h"
#include "MediaTexture.h"
#include "MovieScene.h"
#include "MovieSceneMediaSection.h"
#include "MovieSceneTrack.h"
#include "UObject/UObjectIterator.h"

UMediaStreamLocalPlayer::~UMediaStreamLocalPlayer()
{
	if (!UObjectInitialized())
	{
		return;
	}

	DeinitPlayer();
}

UMediaStream* UMediaStreamLocalPlayer::GetMediaStream() const
{
	if (UObjectInitialized())
	{
		return Cast<UMediaStream>(GetOuter());
	}

	return nullptr;
}

bool UMediaStreamLocalPlayer::IsReadOnly() const
{
	return false;
}

void UMediaStreamLocalPlayer::OnCreated()
{
	MediaTexture = NewObject<UMediaTexture>(this);
	InitTexture();
}

void UMediaStreamLocalPlayer::Deinitialize()
{
	DeinitPlayer();
	DeinitTexture();

#if WITH_EDITOR
	DeinitEditorPlaybackStateEvent();
#endif
}

#if WITH_EDITOR
void UMediaStreamLocalPlayer::PreEditUndo()
{
	Super::PreEditUndo();

	TextureConfig_PreUndo = TextureConfig;
	PlayerConfig_PreUndo = PlayerConfig;
}

void UMediaStreamLocalPlayer::PostEditUndo()
{
	Super::PostEditUndo();

	if (TextureConfig_PreUndo != TextureConfig)
	{
		ApplyTextureConfig();
	}

	if (PlayerConfig_PreUndo != PlayerConfig)
	{
		ApplyPlayerConfig();
	}
}

void UMediaStreamLocalPlayer::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	static const FName PlayerConfigName = GET_MEMBER_NAME_CHECKED(UMediaStreamLocalPlayer, PlayerConfig);
	static const FName TextureConfigName = GET_MEMBER_NAME_CHECKED(UMediaStreamLocalPlayer, TextureConfig);
	static const FName RequestedSeekTimeName = GET_MEMBER_NAME_CHECKED(UMediaStreamLocalPlayer, RequestedSeekTime);
	static const FName PlaybackStateName = GET_MEMBER_NAME_CHECKED(UMediaStreamLocalPlayer, PlaybackState);
	static const FName PlaylistIndexName = GET_MEMBER_NAME_CHECKED(UMediaStreamLocalPlayer, PlaylistIndex);

	const FName PropertyName = InPropertyChangedEvent.GetMemberPropertyName();

	if (PropertyName == PlayerConfigName)
	{
		ApplyPlayerConfig();
	}
	else if (PropertyName == TextureConfigName)
	{
		ApplyTextureConfig();
	}
	else if (PropertyName == RequestedSeekTimeName)
	{
		ApplyRequestedSeekTime();
	}
	else if (PropertyName == PlaybackStateName)
	{
		ApplyPlaybackState();
	}
	else if (PropertyName == PlaylistIndexName)
	{
		ApplyPlaylistIndex();
	}
}
#endif

void UMediaStreamLocalPlayer::PostDuplicate(bool bInDuplicateForPIE)
{
	Super::PostDuplicate(bInDuplicateForPIE);

#if WITH_EDITOR
	bIsPIE = bInDuplicateForPIE;
#endif

	Initialize();
}

void UMediaStreamLocalPlayer::PostEditImport()
{
	Super::PostEditImport();

	Initialize();
}

void UMediaStreamLocalPlayer::PostLoad()
{
	Super::PostLoad();

	Initialize();
}

void UMediaStreamLocalPlayer::PostNetReceive()
{
	Super::PostNetReceive();

	Initialize();
}

void UMediaStreamLocalPlayer::BeginDestroy()
{
	Super::BeginDestroy();

	Deinitialize();
}

void UMediaStreamLocalPlayer::OnSourceChanged(const FMediaStreamSource& InSource)
{
#if WITH_EDITOR
	bPlayerSourceNeedsUpdate = true;
#endif

	Initialize();
}

UMediaTexture* UMediaStreamLocalPlayer::GetMediaTexture() const
{
	return MediaTexture;
}

const FMediaStreamTextureConfig& UMediaStreamLocalPlayer::GetTextureConfig() const
{
	return TextureConfig;
}

void UMediaStreamLocalPlayer::SetTextureConfig(const FMediaStreamTextureConfig& InTextureConfig)
{
	TextureConfig = InTextureConfig;

	ApplyTextureConfig();
}

void UMediaStreamLocalPlayer::ApplyTextureConfig()
{
	if (IsValid(MediaTexture))
	{
		TextureConfig.ApplyConfig(*MediaTexture);
	}
}

bool UMediaStreamLocalPlayer::SetPlaylistIndex(int32 InIndex)
{
	PlaylistIndex = InIndex;

	return ApplyPlaylistIndex();
}

UMediaPlayer* UMediaStreamLocalPlayer::GetPlayer() const
{
	if (IsValid(Player.Get()))
	{
		return Player;
	}

	return nullptr;
}

bool UMediaStreamLocalPlayer::HasValidPlayer() const
{
	return IsValid(Player.Get());
}

const FMediaStreamPlayerConfig& UMediaStreamLocalPlayer::GetPlayerConfig() const
{
	return PlayerConfig;
}

void UMediaStreamLocalPlayer::SetPlayerConfig(const FMediaStreamPlayerConfig& InPlayerConfig)
{
	PlayerConfig = InPlayerConfig;

	ApplyPlayerConfig();
}

void UMediaStreamLocalPlayer::ApplyPlayerConfig()
{
	if (!IsValid(Player))
	{
		return;
	}

	// Stop media playing on open in the editor (only in PIE)
#if WITH_EDITOR
	bool bOverridePlayOnOpen = GIsEditor && !bIsPIE; // Handle -game
	bool bInitialPlayOnOpen = PlayerConfig.bPlayOnOpen;

	if (bOverridePlayOnOpen)
	{
		PlayerConfig.bPlayOnOpen = false;
	}
#endif

	PlayerConfig.ApplyConfig(*Player);

#if WITH_EDITOR
	if (bOverridePlayOnOpen)
	{
		PlayerConfig.bPlayOnOpen = bInitialPlayOnOpen;
	}
#endif
}

float UMediaStreamLocalPlayer::GetRequestedSeekTime() const
{
	return RequestedSeekTime;
}

bool UMediaStreamLocalPlayer::SetRequestedSeekTime(float InTime)
{
	RequestedSeekTime = InTime;

	return ApplyRequestedSeekTime();
}

bool UMediaStreamLocalPlayer::ApplyRequestedSeekTime()
{
	bool bSuccess = false;

	if (RequestedSeekTime >= 0 && IsValid(Player) && Player->SupportsSeeking())
	{
		bSuccess = Player->Seek(RequestedSeekTime);
	}

	RequestedSeekTime = -1.f;
	return bSuccess;
}

EMediaStreamPlaybackState UMediaStreamLocalPlayer::GetPlaybackState() const
{
	return PlaybackState;
}

bool UMediaStreamLocalPlayer::SetPlaybackState(EMediaStreamPlaybackState InState)
{
	PlaybackState = InState;

	return ApplyPlaybackState();
}

bool UMediaStreamLocalPlayer::ApplyPlaybackState()
{
	if (IsValid(Player))
	{
		switch (PlaybackState)
		{
			case EMediaStreamPlaybackState::Play:
				if (UMediaTimeStampInfo* TimeStamp = Player->GetTimeStamp())
				{
					const double TotalTime = Player->GetDuration().GetTotalSeconds();
					const double CurrentTime = TimeStamp->Time.GetTotalSeconds();

					if (!PlayerConfig.bLooping && FMath::IsNearlyEqual(TotalTime, CurrentTime, Player->GetVideoTrackFrameRate(INDEX_NONE, INDEX_NONE) * 0.5))
					{
						Player->Seek(0);
					}
				}

				return PlayerConfig.ApplyRate(*Player);

			case EMediaStreamPlaybackState::Pause:
				return Player->SetRate(0.f);
		}
	}

	return false;
}

int32 UMediaStreamLocalPlayer::GetPlaylistIndex() const
{
	return PlaylistIndex;
}

bool UMediaStreamLocalPlayer::ApplyPlaylistIndex()
{
	if (IsValid(Player) && PlaylistIndex >= 0)
	{
		if (UMediaPlaylist* Playlist = Player->GetPlaylist())
		{
			if (Player->GetPlaylistIndex() != PlaylistIndex)
			{
				return Player->OpenPlaylistIndex(Playlist, PlaylistIndex);
			}

			// Already correct
			return true;
		}
	}

	return false;
}

int32 UMediaStreamLocalPlayer::GetPlaylistNum() const
{
	if (UMediaPlaylist* Playlist = Player->GetPlaylist())
	{
		return Playlist->Num();
	}

	return 0;
}

UMediaStream* UMediaStreamLocalPlayer::GetSourceStream() const
{
	return GetMediaStream();
}

bool UMediaStreamLocalPlayer::Play()
{
	return SetPlaybackState(EMediaStreamPlaybackState::Play);
}

bool UMediaStreamLocalPlayer::Pause()
{
	return SetPlaybackState(EMediaStreamPlaybackState::Pause);
}

bool UMediaStreamLocalPlayer::Rewind()
{
	return SetRequestedSeekTime(0.f);
}

bool UMediaStreamLocalPlayer::FastForward()
{
	if (IsValid(Player))
	{
		return SetRequestedSeekTime(Player->GetDuration().GetTotalSeconds());
	}

	return false;
}

bool UMediaStreamLocalPlayer::Previous()
{
	const int32 PlaylistNum = GetPlaylistNum();

	if (PlaylistNum < 1)
	{
		return false;
	}

	if (PlaylistNum == 1)
	{
		return Rewind();
	}

	const int32 NextIndex = GetPlaylistIndex() - 1;

	if (NextIndex < 0)
	{
		if (GetPlayerConfig().bLooping)
		{
			return SetPlaylistIndex(PlaylistNum - 1);
		}

		return false;
	}

	return SetPlaylistIndex(NextIndex);
}

bool UMediaStreamLocalPlayer::Next()
{
	const int32 PlaylistNum = GetPlaylistNum();

	if (PlaylistNum < 1)
	{
		return false;
	}

	if (PlaylistNum == 1)
	{
		return Rewind();
	}

	const int32 NextIndex = GetPlaylistIndex() + 1;

	if (NextIndex >= PlaylistNum)
	{
		if (GetPlayerConfig().bLooping)
		{
			return SetPlaylistIndex(0);
		}

		return false;
	}

	return SetPlaylistIndex(NextIndex);
}

bool UMediaStreamLocalPlayer::Close()
{
	DeinitPlayer();
	return true;
}

void UMediaStreamLocalPlayer::Initialize()
{
	InitTexture();
	InitPlayer();

#if WITH_EDITOR
	InitEditorPlaybackStateEvent();
#endif
}

void UMediaStreamLocalPlayer::InitTexture()
{
	if (IsValid(MediaTexture))
	{
		ApplyTextureConfig();
	}
}

void UMediaStreamLocalPlayer::DeinitTexture()
{
}

void UMediaStreamLocalPlayer::InitPlayer()
{
#if WITH_EDITOR
	UMediaPlayer* CurrentPlayer = Player.Get();

	if (bPlayerSourceNeedsUpdate || !IsValid(Player))
	{
		Player = FMediaStreamSchemeHandlerManager::Get().CreateOrUpdateMediaPlayer(GetMediaStream(), Player.Get());
		bPlayerSourceNeedsUpdate = false;
	}	

	if (CurrentPlayer != Player)
	{
		UpdateSequencesWithCurrentPlayer();
	}
#else
	if (!IsValid(Player))
	{
		return;
	}
	else
	{
		UpdateSequencesWithCurrentPlayer();
	}
#endif

	const bool bIsPlayerValid = IsValid(Player);

	if (IsValid(MediaTexture))
	{
		MediaTexture->SetMediaPlayer(bIsPlayerValid ? Player : nullptr);

#if WITH_EDITOR
		MediaTexture->SetDefaultMediaPlayer(bIsPlayerValid ? Player : nullptr);
#endif

		MediaTexture->UpdateResource();
	}

	if (bIsPlayerValid)
	{
		if (!Player->OnMediaOpened.Contains(this, GET_FUNCTION_NAME_CHECKED(UMediaStreamLocalPlayer, OnMediaOpened)))
		{
			Player->OnMediaOpened.AddDynamic(this, &UMediaStreamLocalPlayer::OnMediaOpened);
		}

#if WITH_EDITOR
		Player->AffectedByPIEHandling = false;
#endif

		ApplyPlayerConfig();
	}
}

void UMediaStreamLocalPlayer::DeinitPlayer()
{
	if (Player && Player->IsValidLowLevel() && IsValid(Player))
	{
		Player->Close();
	}
}

void UMediaStreamLocalPlayer::OnMediaOpened(FString InOpenedUrl)
{
	ApplyPlayerConfig();
}

void UMediaStreamLocalPlayer::UpdateSequencesWithCurrentPlayer()
{
	UMediaStream* MediaStream = GetMediaStream();

	if (!MediaStream)
	{
		return;
	}

	for (UMovieSceneMediaSection* Section : TObjectRange<UMovieSceneMediaSection>())
	{
		const FGuid& ProxySource = Section->GetMediaSourceProxy().GetGuid();

		if (!ProxySource.IsValid())
		{
			continue;
		}

		UMovieSceneTrack* Track = Cast<UMovieSceneTrack>(Section->GetOuter());

		if (!Track)
		{
			continue;
		}

		UMovieScene* MovieScene = Cast<UMovieScene>(Track->GetOuter());

		if (!MovieScene)
		{
			continue;
		}

		ULevelSequence* LevelSequence = Cast<ULevelSequence>(MovieScene->GetOuter());

		if (!LevelSequence)
		{
			continue;
		}

		UWorld* World = LevelSequence->GetWorld();

		if (!World)
		{
			continue;
		}

		const FMovieSceneBindingReferences* References = LevelSequence->GetBindingReferences();

		if (!References)
		{
			continue;
		}

		const UE::UniversalObjectLocator::FResolveParams ResolveParams(World);

		TArray<UObject*, TInlineAllocator<1>> BoundObject;
		References->ResolveBinding(ProxySource, ResolveParams, BoundObject);

		if (BoundObject.IsEmpty() || BoundObject[0] != MediaStream)
		{
			continue;
		}

		Section->ExternalMediaPlayer = Player;
	}
}

#if WITH_EDITOR
void UMediaStreamLocalPlayer::InitEditorPlaybackStateEvent()
{
	if (!GIsEditor)
	{
		return;
	}

	FMediaStreamEditorPlaybackStateDelegate::RegistrationType& PIEEvent = FMediaStreamModule::Get().GetEditorPlaybackStateEvent();

	if (!PIEEvent.IsBoundToObject(this))
	{
		PIEEvent.AddUObject(this, &UMediaStreamLocalPlayer::OnEditorPlaybackStateEvent);
	}
}

void UMediaStreamLocalPlayer::DeinitEditorPlaybackStateEvent()
{
	if (!GIsEditor)
	{
		return;
	}

	FMediaStreamModule::Get().GetEditorPlaybackStateEvent().RemoveAll(this);
}

void UMediaStreamLocalPlayer::OnEditorPlaybackStateEvent(EMediaStreamPlaybackState InPlaybackState)
{
	if (bIsPIE || PlaybackState == EMediaStreamPlaybackState::Pause || !IsValid(Player))
	{
		return;
	}

	if (InPlaybackState == EMediaStreamPlaybackState::Play)
	{
		if (!FMath::IsNearlyZero(PlayerConfig.Rate))
		{
			Player->SetRate(PlayerConfig.Rate);
		}
	}
	else if (InPlaybackState == EMediaStreamPlaybackState::Pause)
	{
		if (!FMath::IsNearlyZero(Player->GetRate()))
		{
			Player->Pause();
		}
	}
}
#endif
