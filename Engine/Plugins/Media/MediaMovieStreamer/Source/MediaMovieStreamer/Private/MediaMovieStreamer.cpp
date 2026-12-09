// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MediaMovieStreamer.h"

#include "HAL/PlatformTime.h"
#include "IMediaModule.h"
#include "MediaMovieAssets.h"
#include "MediaMovieStreamerModule.h"
#include "MediaMovieTimeSource.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "MediaPlaylist.h"
#include "MediaSoundComponent.h"
#include "MediaSource.h"
#include "MediaTexture.h"

#include "Modules/ModuleManager.h"
#include "RenderingThread.h"

DEFINE_LOG_CATEGORY(LogMediaMovieStreamer);

FMediaMovieStreamer::FMediaMovieStreamer()
	: bIsPlaying(false)
	, bIsMediaControlledExternally(false)
{
	MovieViewport = MakeShareable(new FMovieViewport());
}

FMediaMovieStreamer::~FMediaMovieStreamer()
{
	Cleanup();
}

void FMediaMovieStreamer::SetIsMediaControlledExternally(bool bInIsMediaControlledExternally)
{
	bIsMediaControlledExternally = bInIsMediaControlledExternally;
}

void FMediaMovieStreamer::SetMediaPlayer(UMediaPlayer* InMediaPlayer)
{
	// Tell MovieAssets about this so it does not get garbage collected.
	UMediaMovieAssets* MovieAssets = FMediaMovieStreamerModule::GetMovieAssets();
	if (MovieAssets != nullptr)
	{
		MovieAssets->SetMediaPlayer(InMediaPlayer, this);
	}

	MediaPlayer = InMediaPlayer;
}

void FMediaMovieStreamer::SetMediaSoundComponent(UMediaSoundComponent* InMediaSoundComponent)
{
	// Tell MovieAssets about this so it does not get garbage collected.
	UMediaMovieAssets* MovieAssets = FMediaMovieStreamerModule::GetMovieAssets();
	if (MovieAssets != nullptr)
	{
		MovieAssets->SetMediaSoundComponent(InMediaSoundComponent);
	}

	MediaSoundComponent = InMediaSoundComponent;
}

void FMediaMovieStreamer::SetMediaSource(UMediaSource* InMediaSource)
{
	// Tell MovieAssets about this so it does not get garbage collected.
	UMediaMovieAssets* MovieAssets = FMediaMovieStreamerModule::GetMovieAssets();
	if (MovieAssets != nullptr)
	{
		MovieAssets->SetMediaSource(InMediaSource);
	}

	MediaSource = InMediaSource;
}

void FMediaMovieStreamer::SetMediaTexture(UMediaTexture* InMediaTexture)
{
	// Tell MovieAssets about this so it does not get garbage collected.
	UMediaMovieAssets* MovieAssets = FMediaMovieStreamerModule::GetMovieAssets();
	if (MovieAssets != nullptr)
	{
		MovieAssets->SetMediaTexture(InMediaTexture);
	}

	MediaTexture = InMediaTexture;
}

void FMediaMovieStreamer::OnMediaEnd()
{
	// Do we control the media?
	if (bIsMediaControlledExternally == false)
	{
		bIsPlaying = false;
	}
}

bool FMediaMovieStreamer::Init(const TArray<FString>& InMoviePaths, TEnumAsByte<EMoviePlaybackType> InPlaybackType)
{
	MovieViewport->SetTexture(nullptr);
	
	// Do we control the media?
	if (bIsMediaControlledExternally == false)
	{
		// Play source.
		if ((MediaPlayer.IsValid()) && (MediaSource.IsValid()))
		{
			bIsPlaying = true;
			MediaPlayer->OpenSource(MediaSource.Get());

			Texture = MakeShareable(new FSlateTexture2DRHIRef(nullptr, 0, 0));
		}
	}
	
	// Set time source as the normal one does not update when the game thread is blocked.
	IMediaModule* MediaModule = GetMediaModule();
	if (MediaModule != nullptr)
	{
		PreviousTimeSource = MediaModule->GetTimeSource();
		MediaModule->SetTimeSource(MakeShareable(new FMediaMovieTimeSource));
	}

	return true;
}

bool FMediaMovieStreamer::BeginDetachedHold()
{
	check(IsInGameThread());

	// A playlist that opens its next item when one ends, or a sound component that ticks itself, would still update this media from the game thread.
	UMediaPlaylist* Playlist = MediaPlayer.IsValid() ? MediaPlayer->GetPlaylist() : nullptr;
	const UMediaSoundComponent* SoundComponent = MediaSoundComponent.Get();

	const TCHAR* RefusalReason = nullptr;
	if (!bIsMediaControlledExternally)
	{
		RefusalReason = TEXT("the media is not controlled externally");
	}
	else if (!MediaPlayer.IsValid())
	{
		RefusalReason = TEXT("there is no media player");
	}
	else if (!MediaTexture.IsValid())
	{
		RefusalReason = TEXT("there is no media texture");
	}
	else if (Playlist != nullptr && Playlist->Num() > 1)
	{
		RefusalReason = TEXT("the media player has a playlist of more than one item");
	}
	else if (SoundComponent != nullptr && SoundComponent->IsRegistered() && SoundComponent->IsComponentTickEnabled())
	{
		RefusalReason = TEXT("the media sound component ticks itself");
	}

	if (RefusalReason != nullptr)
	{
		UE_LOGF(LogMediaMovieStreamer, Warning, "Refusing a detached hold because %ls.", RefusalReason);
		return false;
	}

	// The engine loop keeps running during the hold, so the time source Init swapped in for a blocked one goes back.
	IMediaModule* MediaModule = GetMediaModule();
	if ((MediaModule != nullptr) && (PreviousTimeSource != nullptr))
	{
		MediaModule->SetTimeSource(PreviousTimeSource);
		PreviousTimeSource.Reset();
	}

	// From here to Cleanup only the movie's thread updates this media, so the game thread can keep running the engine loop.
	bIsHoldingMedia = true;
	HeldPlayer.Reset(MediaPlayer.Get());
	HeldTexture.Reset(MediaTexture.Get());
	HeldSoundComponent.Reset(MediaSoundComponent.Get());
	HeldPlayerFacade = HeldPlayer->GetPlayerFacade();
	HeldTimecode = FTimespan::MinValue();
	HeldPlayer->UnregisterWithMediaModule();
	HeldTexture->SetTickedByMediaClock(false);

	if (HeldSoundComponent)
	{
		HeldSoundComponent->RemoveClockSink();
	}

	return true;
}

void FMediaMovieStreamer::PreviousViewportInterface(const TSharedPtr<ISlateViewport>& PreviousViewportInterface)
{
	// Use the size of the previous viewport as our default,
	// as we may not have a size ourselves if we don't have a texture.
	FIntPoint ViewportSize(ForceInitToZero);
	if (PreviousViewportInterface.IsValid())
	{
		ViewportSize = PreviousViewportInterface->GetSize();
	}

	MovieViewport->SetDefaultSize(ViewportSize);
}

void FMediaMovieStreamer::ForceCompletion()
{
}

bool FMediaMovieStreamer::Tick(FRHICommandListBase& RHICmdList, float DeltaTime)
{
	check(IsInRenderingThread());

	// Do we control the media?
	if (bIsMediaControlledExternally == false)
	{
		// Get media texture.
		if (MediaTexture != nullptr)
		{
			FTextureResource* TextureResource = MediaTexture->GetResource();
			if (TextureResource != nullptr)
			{
				FRHITexture* RHITexture2D = TextureResource->GetTexture2DRHI();
				if (RHITexture2D != nullptr)
				{
					// Get slate texture.
					FSlateTexture2DRHIRef* CurrentTexture = Texture.Get();
					if (CurrentTexture)
					{
						if (!CurrentTexture->IsInitialized())
						{
							CurrentTexture->InitResource(RHICmdList);
						}

						// Update the slate texture.
						FTextureRHIRef ref = RHITexture2D;
						CurrentTexture->SetRHIRef(ref, MediaTexture->GetWidth(), MediaTexture->GetHeight());

						// Update viewport.
						if (MovieViewport->GetViewportRenderTargetTexture() == nullptr)
						{
							MovieViewport->SetTexture(Texture);
						}
					}
				}
			}
		}
	}

	return !bIsPlaying;
}

TSharedPtr<class ISlateViewport> FMediaMovieStreamer::GetViewportInterface()
{
	return MovieViewport;
}

float FMediaMovieStreamer::GetAspectRatio() const
{
	return 1.0f;
}

FString FMediaMovieStreamer::GetMovieName()
{
	return FString();
}

bool FMediaMovieStreamer::IsLastMovieInPlaylist()
{
	return true;
}

void FMediaMovieStreamer::Cleanup()
{
	if (bIsHoldingMedia)
	{
		// The movie's thread is done with the media, so the engine loop updates it again.
		bIsHoldingMedia = false;
		HeldPlayerFacade.Reset();

		if (HeldPlayer)
		{
			HeldPlayer->RegisterWithMediaModule();
		}

		if (HeldTexture)
		{
			HeldTexture->SetTickedByMediaClock(true);
		}

		// BeginDetachedHold only held a sound component that doesn't tick itself, so its clock sink is what updated it before.
		if (HeldSoundComponent)
		{
			HeldSoundComponent->AddClockSink();
		}

		HeldPlayer.Reset();
		HeldTexture.Reset();
		HeldSoundComponent.Reset();
	}

	// Do we control the media?
	if (bIsMediaControlledExternally == false && !IsEngineExitRequested())
	{
		// Remove our hold on the assets.
		UMediaMovieAssets* MovieAssets = FMediaMovieStreamerModule::GetMovieAssets();
		if (MovieAssets != nullptr)
		{
			MovieAssets->SetMediaPlayer(nullptr, nullptr);
			MovieAssets->SetMediaSoundComponent(nullptr);
			MovieAssets->SetMediaSource(nullptr);
		}

		MediaPlayer.Reset();
		MediaSoundComponent.Reset();
		MediaSource.Reset();

		MovieViewport->SetTexture(NULL);

		FSlateTexture2DRHIRef* CurrentTexture = Texture.Get();
		if (CurrentTexture != nullptr)
		{
			// Remove any reference to UMediaTexture so we can let MediaFramework release it.
			ENQUEUE_RENDER_COMMAND(ResetMovieTexture)(
				[CurrentTexture](FRHICommandListImmediate& RHICmdList)
			{
				CurrentTexture->SetRHIRef(nullptr, 0, 0);
			});
			BeginReleaseResource(CurrentTexture);
			FlushRenderingCommands();
			Texture.Reset();
		}
	}

	// Restore previous time source.
	IMediaModule* MediaModule = GetMediaModule();
	if ((MediaModule != nullptr) && (PreviousTimeSource != nullptr))
	{
		MediaModule->SetTimeSource(PreviousTimeSource);
	}
}

FTextureRHIRef FMediaMovieStreamer::GetTexture()
{
	return nullptr;
}

FMediaMovieStreamer::FOnCurrentMovieClipFinished& FMediaMovieStreamer::OnCurrentMovieClipFinished()
{
	return OnCurrentMovieClipFinishedDelegate;
}

void FMediaMovieStreamer::TickPreEngine()
{
	// During a detached hold this updates only the held media, in the order IMediaModule ticks its clock. The engine loop
	// updates the rest of the media framework and the external tick listeners itself, so they are skipped here. While the
	// game thread is blocked during the hold, such as inside a map load, nothing updates them until it returns.
	if (bIsHoldingMedia)
	{
		const FTimespan Timecode = FTimespan::FromSeconds(FPlatformTime::Seconds());
		HeldDeltaTime = (HeldTimecode == FTimespan::MinValue()) ? FTimespan::Zero() : Timecode - HeldTimecode;
		HeldTimecode = Timecode;
		HeldPlayerFacade->TickInput(HeldDeltaTime, HeldTimecode);

		if (HeldSoundComponent)
		{
			HeldSoundComponent->UpdatePlayer();
		}
	}
	else if (IMediaModule* MediaModule = GetMediaModule())
	{
		MediaModule->TickPreEngine();
	}
	if (!bIsHoldingMedia && MovieStreamerPreEngineTick.IsBound())
	{
		MovieStreamerPreEngineTick.Broadcast();
	}
}

void FMediaMovieStreamer::TickPostEngine()
{
	if (bIsHoldingMedia)
	{
		HeldPlayerFacade->TickFetch(HeldDeltaTime, HeldTimecode);

		if (HeldTexture)
		{
			HeldTexture->TickResource(HeldTimecode);
		}
	}
	else if (IMediaModule* MediaModule = GetMediaModule())
	{
		MediaModule->TickPostEngine();
	}
	if (!bIsHoldingMedia && MovieStreamerPostEngineTick.IsBound())
	{
		MovieStreamerPostEngineTick.Broadcast();
	}
}

void FMediaMovieStreamer::TickPostRender()
{
	if (bIsHoldingMedia)
	{
		HeldPlayerFacade->TickOutput(HeldDeltaTime, HeldTimecode);
	}
	else if (IMediaModule* MediaModule = GetMediaModule())
	{
		MediaModule->TickPostRender();
	}
	if (!bIsHoldingMedia && MovieStreamerPostRenderTick.IsBound())
	{
		MovieStreamerPostRenderTick.Broadcast();
	}
}

IMediaModule* FMediaMovieStreamer::GetMediaModule()
{
	static const FName MediaModuleName(TEXT("Media"));
	IMediaModule* MediaModule = FModuleManager::LoadModulePtr<IMediaModule>(MediaModuleName);
	return MediaModule;
}

