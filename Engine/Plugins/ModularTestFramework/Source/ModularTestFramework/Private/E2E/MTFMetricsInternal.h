// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "E2E/MTFMetrics.h"
#include "E2E/MTFWireMessages.h"
#include "HAL/CriticalSection.h"
#include "IMessageContext.h"
#include "UObject/NameTypes.h"

namespace UE::MTF::Private
{
	// Name of the built-in state channel that carries FMTFMetricsState.
	inline const FName& GetMetricsChannelName()
	{
		static const FName ChannelName(TEXT("MTF.Metrics"));
		return ChannelName;
	}

	// Controller side: the latest metrics snapshot of each worker. Thread safe; bus threads apply, the game thread merges.
	class FMTFControllerMetricStore
	{
	public:
		// Keeps Snapshot when its sequence is above the worker's last one; returns false for a replay or an older snapshot.
		bool ApplyPayload(const FMessageAddress& Worker, FMTFStatePushPayload&& Snapshot, double NowSeconds);

		// Any thread. How many snapshots ApplyPayload kept since the process started (Reset does not clear it).
		int32 GetAppliedSnapshotCount() const
		{
			FScopeLock ScopeLock(&Lock);
			return AppliedSnapshotCount;
		}

		// Game thread. Merges each worker's entries into OutSet; for last-value metrics the entry with the newest UpdateSeconds wins, whichever worker it came from.
		void MergeInto(FMTFMetricSet& OutSet) const;

		// Game thread. Drops the values but keeps each worker's last sequence, so a replay of a snapshot already applied is not taken as new.
		// A worker keeps its own values until it is told to reset (ResetWorkerMetricValues), and its next snapshot brings them back.
		// Notes whether any worker held a value, for ConsumeWorkerValuesToReset.
		void Reset();

		// Any thread. A game state channel snapshot arrived from a worker, or an op reply says the worker holds such a channel (FMTFOpReply::bWorkerHasStateChannels):
		// that worker holds a channel the test-end reset op must clear. The reply flag also covers a channel whose first state has not arrived yet.
		void NoteWorkerStateChannelPush();

		// True once, after a Reset that dropped a worker's value or a state channel push arrived: that worker needs a reset op. False when neither happened since the last call.
		bool ConsumeWorkerValuesToReset();

	private:
		struct FWorkerSnapshot
		{
			FMTFStatePushPayload Latest;
			double ReceiveSeconds = 0.0;
			int64 LastSequence = 0;
			bool bHasValue = false;
		};

		mutable FCriticalSection Lock;
		TMap<FMessageAddress, FWorkerSnapshot> Workers;
		int32 AppliedSnapshotCount = 0;
		bool bWorkerValuesToReset = false;
		bool bWorkerChannelsToReset = false;
	};

	FMTFControllerMetricStore& GetControllerMetricStore();

	// Worker side, game thread, inside a remote op. Sets the built-in metrics channel the first time a metric exists; does nothing before that or when state push is off.
	void EnsureMetricsChannel();

	// Worker reset or shutdown: drops the recorded values and forgets the channel (ResetWorkerStateChannels drops the channel itself).
	void ResetWorkerMetrics();

	// Worker, test end: drops the recorded values, keeps the channel; the reply to the op that calls this carries an empty snapshot that supersedes the old values.
	void ResetWorkerMetricValues();
}
