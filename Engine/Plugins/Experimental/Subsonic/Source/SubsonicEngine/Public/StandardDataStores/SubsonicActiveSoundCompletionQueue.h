// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
		 * One recorded while settling waits for the next call rather than joining this one. Those still to settle stay
		 * counted by Num while Settle runs, as a listener a settled completion raises may count what is still to come.
		 */
		void SettleAll(TFunctionRef<void(uint64 AudioComponentID, bool bFailedToStart)> Settle)
		{
			// A call from inside Settle leaves the rest to the call under way.
			if (!Settling.IsEmpty())
			{
				return;
			}

			Settling = MoveTemp(Pending);
			for (NumSettled = 0; NumSettled < Settling.Num();)
			{
				const FPendingCompletion Completion = Settling[NumSettled++];
				Settle(Completion.AudioComponentID, Completion.bFailedToStart);
			}
			Settling.Reset();
			NumSettled = 0;
		}

		/**
		 * Drops every recorded completion, for an owner whose sounds are all gone, including those a SettleAll under way has
		 * yet to settle.
		 */
		void Reset()
		{
			Pending.Reset();
			Settling.Reset();
			NumSettled = 0;
		}

		/** The completions recorded that have not been settled yet. */
		int32 Num() const
		{
			return Pending.Num() + Settling.Num() - NumSettled;
		}

		/** The completions recorded under AudioComponentID that have not been settled yet. */
		int32 Num(const uint64 AudioComponentID) const
		{
			int32 NumForID = 0;
			for (const FPendingCompletion& Completion : Pending)
			{
				NumForID += Completion.AudioComponentID == AudioComponentID ? 1 : 0;
			}
			for (int32 Index = NumSettled; Index < Settling.Num(); ++Index)
			{
				NumForID += Settling[Index].AudioComponentID == AudioComponentID ? 1 : 0;
			}
			return NumForID;
		}

	private:
		struct FPendingCompletion
		{
			uint64 AudioComponentID = 0;
			bool bFailedToStart = false;
		};

		TArray<FPendingCompletion> Pending;

		// The completions a SettleAll under way settles, of which the first NumSettled are settled.
		TArray<FPendingCompletion> Settling;
		int32 NumSettled = 0;
	};
} // namespace UE::Subsonic
