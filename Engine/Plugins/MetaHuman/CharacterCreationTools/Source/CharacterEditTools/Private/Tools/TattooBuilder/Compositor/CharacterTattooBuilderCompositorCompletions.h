// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Async.h"
#include "Containers/Queue.h"
#include "HAL/PlatformTime.h"
#include "Templates/SharedPointer.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderCompositorTimings.h"
#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"

#include <atomic>

namespace UE::CharacterEditTools::Tattoo::Private
{
	/**
	 * Completions of one compositor, pushed from the render thread and delivered on the game thread, either by a posted
	 * game-thread task or by the compositor's Flush(). Callbacks of revisions older than CancelBefore are dropped.
	 */
	class FCompositorCompletions : public TSharedFromThis<FCompositorCompletions>
	{
	public:
		struct FItem
		{
			int64 Revision = 0;
			double SubmitSeconds = 0.0;
			FCharacterTattooBuilderCompositeStats Stats;
			FCharacterTattooBuilderStageTimings StageTimings;
			FOnCharacterTattooBuilderCompositeDone OnDone;
		};

		/** Any thread. */
		void Push(FItem&& InItem)
		{
			Items.Enqueue(MoveTemp(InItem));
			const TWeakPtr<FCompositorCompletions> WeakThis = AsShared();
			AsyncTask(ENamedThreads::GameThread, [WeakThis]()
			{
				if (const TSharedPtr<FCompositorCompletions> This = WeakThis.Pin())
				{
					This->Drain();
				}
			});
		}

		/** Game thread: runs the pending callbacks in submission order. */
		void Drain()
		{
			check(IsInGameThread());
			FItem Item;
			while (Items.Dequeue(Item))
			{
				Item.Stats.EndToEndMs = (FPlatformTime::Seconds() - Item.SubmitSeconds) * 1000.0;
				LastStats = Item.Stats;
				LastStageTimings = Item.StageTimings;
				LastCompletedRevision = Item.Revision;
				if (Item.Revision >= CancelledBefore.load())
				{
					Item.OnDone.ExecuteIfBound(Item.Revision, Item.Stats);
				}
			}
		}

		void CancelBefore(int64 InRevision)
		{
			int64 Current = CancelledBefore.load();
			while (InRevision > Current && !CancelledBefore.compare_exchange_weak(Current, InRevision))
			{
			}
		}

		/** Game thread, after Drain(). */
		FCharacterTattooBuilderStageTimings LastStageTimings;
		FCharacterTattooBuilderCompositeStats LastStats;
		int64 LastCompletedRevision = -1;

	private:
		TQueue<FItem, EQueueMode::Mpsc> Items;
		std::atomic<int64> CancelledBefore = TNumericLimits<int64>::Lowest();
	};
}
