// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeMediaProfileSource.h"

#include "CompositeMediaProfileConsumer.h"
#include "MediaTexture.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfilePlaybackManager.h"

namespace UE::Composite::MediaProfileSource
{
	void TryOpen(UTexture* InTexture, UObject* InConsumer)
	{
		UMediaTexture* MediaTexture = Cast<UMediaTexture>(InTexture);
		if (!MediaTexture)
		{
			return;
		}

		UMediaProfile* ActiveMediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
		if (!ActiveMediaProfile)
		{
			return;
		}

		int32 MediaSourceIndex = INDEX_NONE;
		if (ActiveMediaProfile->GetPlaybackManager()->IsValidSourceMediaTexture(MediaTexture, MediaSourceIndex))
		{
			ActiveMediaProfile->GetPlaybackManager()->OpenSourceFromIndex(MediaSourceIndex, InConsumer);
		}
	}

	void TryClose(UObject* InConsumer)
	{
		UMediaProfile* ActiveMediaProfile = IMediaProfileManager::Get().GetCurrentMediaProfile();
		if (!ActiveMediaProfile)
		{
			return;
		}

		UMediaProfilePlaybackManager::FCloseSourceArgs Args;
		Args.Consumer = InConsumer;

		ActiveMediaProfile->GetPlaybackManager()->CloseSourcesForConsumer(Args);
	}

	void RefreshOpenSources(UObject* InConsumer)
	{
		// The CDO and archetype templates must never open playback; only live instances do.
		if (!InConsumer || InConsumer->IsTemplate())
		{
			return;
		}

		const ICompositeMediaProfileConsumer* Consumer = Cast<ICompositeMediaProfileConsumer>(InConsumer);
		if (!Consumer)
		{
			return;
		}

		// Close this consumer's sources first, then open the currently-active set: this both starts
		// newly active sources and releases any it no longer reports (mode switch, cleared texture).
		// TryClose is keyed to InConsumer, so other objects' sources (and shared ones) are safe.
		TryClose(InConsumer);

		TArray<UTexture*> ActiveTextures;
		Consumer->GetActiveMediaProfileTextures(ActiveTextures);

		for (UTexture* ActiveTexture : ActiveTextures)
		{
			TryOpen(ActiveTexture, InConsumer);
		}
	}
}
