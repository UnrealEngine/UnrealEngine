// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Audio/ActiveSoundCompletion.h"

#include "Async/TaskGraphInterfaces.h"
#include "AudioThread.h"
#include "Components/AudioComponent.h"
#include "Containers/Map.h"
#include "Stats/Stats.h"
#include "Templates/SharedPointer.h"

namespace Audio
{
	namespace ActiveSoundCompletionPrivate
	{
		/**
		 * One registration. Shared rather than stored by value, so a delivery runs the registered instance itself (a
		 * stateful callback keeps its state between calls) and keeps it alive while it runs, since the callback may
		 * unregister the id or register others and so remove or rehash the entry.
		 */
		using FRegisteredDelegate = TSharedRef<FOnActiveSoundComplete>;

		/** Only ever touched on the game thread, which is where every registration and every delivery happens. */
		TMap<uint64, FRegisteredDelegate>& GetRegisteredDelegates()
		{
			static TMap<uint64, FRegisteredDelegate> RegisteredDelegates;
			return RegisteredDelegates;
		}

		/**
		 * Runs Delegate if it is still the one registered for the id. Compared by instance, so a delegate the component's
		 * own callbacks unregistered or replaced while hearing the completion hears nothing of it.
		 */
		void Deliver(const uint64 AudioComponentID, const bool bFailedToStart, const FRegisteredDelegate& Delegate)
		{
			const FRegisteredDelegate* Registered = GetRegisteredDelegates().Find(AudioComponentID);
			if (Registered && &Registered->Get() == &Delegate.Get())
			{
				Delegate->ExecuteIfBound(AudioComponentID, bFailedToStart);
			}
		}
	}

	void RegisterOnActiveSoundComplete(const uint64 AudioComponentID, FOnActiveSoundComplete Delegate)
	{
		check(IsInGameThread());

		// Every sound started with no id at all reports under zero, so a delegate registered there would hear about all of them.
		if (!ensureMsgf(AudioComponentID != 0, TEXT("Completion delegates must be registered under a created audio component id, never 0")))
		{
			return;
		}

		TMap<uint64, ActiveSoundCompletionPrivate::FRegisteredDelegate>& RegisteredDelegates = ActiveSoundCompletionPrivate::GetRegisteredDelegates();
		ensureMsgf(!RegisteredDelegates.Contains(AudioComponentID), TEXT("Audio component id %llu already has a completion delegate registered; replacing it"), AudioComponentID);
		RegisteredDelegates.Add(AudioComponentID, MakeShared<FOnActiveSoundComplete>(MoveTemp(Delegate)));
	}

	void UnregisterOnActiveSoundComplete(const uint64 AudioComponentID)
	{
		check(IsInGameThread());

		ActiveSoundCompletionPrivate::GetRegisteredDelegates().Remove(AudioComponentID);
	}

	void ReportActiveSoundComplete(const uint64 AudioComponentID, const bool bFailedToStart)
	{
		check(IsInAudioThread());

		DECLARE_CYCLE_STAT(TEXT("FGameThreadAudioTask.PlaybackCompleted"), STAT_AudioPlaybackCompleted, STATGROUP_TaskGraphTasks);

		FAudioThread::RunCommandOnGameThread([AudioComponentID, bFailedToStart]()
		{
			using namespace ActiveSoundCompletionPrivate;

			// Taken before the component hears of the completion, so a delegate its own callbacks register for the id is
			// not handed a completion that was reported before it existed.
			TSharedPtr<FOnActiveSoundComplete> Registered;
			if (const FRegisteredDelegate* Found = GetRegisteredDelegates().Find(AudioComponentID))
			{
				Registered = *Found;
			}

			// The id resolves to no component when one was destroyed mid-playback, or when the sound was started
			// straight on the device under an id that never had a component.
			if (UAudioComponent* AudioComponent = UAudioComponent::GetAudioComponentFromID(AudioComponentID))
			{
				AudioComponent->PlaybackCompleted(bFailedToStart);
			}

			// Right after the component, and under the same terms as its OnAudioFinished: with no audio thread running,
			// this is still inside the FAudioDevice call that finished the sound.
			if (Registered.IsValid())
			{
				Deliver(AudioComponentID, bFailedToStart, Registered.ToSharedRef());
			}
		}, GET_STATID(STAT_AudioPlaybackCompleted));
	}
}
