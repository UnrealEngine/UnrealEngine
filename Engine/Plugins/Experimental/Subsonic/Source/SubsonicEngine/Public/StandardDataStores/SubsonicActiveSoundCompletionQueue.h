// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"


namespace UE::Subsonic
{
	/**
	 * Completions the audio device reported for named sounds, held until the owning data store's next tick settles them.
	 *
	 * With no audio thread, the device reports a completion inline: a start it rejects from inside the start itself, and a
	 * stop from inside the device's stop processing. Settling a completion drops a finished instance from the store and
	 * raises OnFinished, whose listeners execute Subsonic events, which may themselves start and stop sounds. None of that
	 * may run inside an action or while the store is being walked, so recording is all a report does. The data store
	 * settles what was recorded at the top of its tick.
	 */
	class UE_INTERNAL FActiveSoundCompletionQueue
	{
	public:
		/** Safe from any game-thread context: it touches no instance and runs no listener. */
		void Record(const uint64 AudioComponentID, const bool bFailedToStart)
		{
			Pending.Add({ AudioComponentID, bFailedToStart });
		}

		/**
		 * Hands every completion recorded so far to Settle, in the order they were recorded.
		 * One recorded while settling waits for the next call rather than joining this one.
		 */
		void SettleAll(TFunctionRef<void(uint64 AudioComponentID, bool bFailedToStart)> Settle)
		{
			TArray<FPendingCompletion> Completions = MoveTemp(Pending);
			for (const FPendingCompletion& Completion : Completions)
			{
				Settle(Completion.AudioComponentID, Completion.bFailedToStart);
			}
		}

		/** Drops every recorded completion, for an owner whose sounds are all gone. */
		void Reset()
		{
			Pending.Reset();
		}

		int32 Num() const
		{
			return Pending.Num();
		}

	private:
		struct FPendingCompletion
		{
			uint64 AudioComponentID = 0;
			bool bFailedToStart = false;
		};

		TArray<FPendingCompletion> Pending;
	};
} // namespace UE::Subsonic
