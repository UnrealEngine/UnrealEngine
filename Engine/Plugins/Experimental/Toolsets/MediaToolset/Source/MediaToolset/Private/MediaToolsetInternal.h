// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "Templates/SharedPointer.h"

class UToolCallAsyncResultImage;

/** This module's own log category, shared so any part of it can report a breach of its invariants. */
DECLARE_LOG_CATEGORY_EXTERN(LogMediaToolset, Log, All);

namespace UE::MediaToolset::Private
{
	void StartImageRead(const FString& FullPath, UToolCallAsyncResultImage* Result);

	/**
	 * A unit of work the module owns until it finishes, so shutdown can reach it.
	 *
	 * Ticked from the module's own ticker rather than a queued callback, which lets
	 * an unload cancel and drain live work instead of depending on callbacks still
	 * being pumped while the module goes away.
	 */
	class FMediaRequest
	{
	public:
		virtual ~FMediaRequest() = default;

		/**
		 * Advances this request, returning false once it is finished and may be dropped.
		 *
		 * Game thread only, and may publish this request's result, so it can run arbitrary listener
		 * code before it returns.
		 */
		virtual bool Tick() = 0;

		/** Asks this request to stop as soon as it can. May be called from any thread. */
		virtual void Cancel() = 0;

		/**
		 * Blocks until this request's work has stopped and its result is settled.
		 *
		 * A timed-out shutdown performs no other join, so this must leave nothing of this module's
		 * behind -- no live thread, no queued callable -- before the module unloads.
		 *
		 * Does not remove itself from the live request list; the caller owns that.
		 */
		virtual void Drain() = 0;
	};

	/**
	 * Whether a request's result object may still be touched.
	 *
	 * A result is a UObject that engine teardown may already have destroyed by the time a request
	 * reaches it, and reading one is no safer than writing one. Ask before any access, not only
	 * before a publish. Game thread only.
	 */
	bool CanTouchResultObject();

	void InitializeRequests();
	bool IsAcceptingRequests();
	void AddRequest(const TSharedRef<FMediaRequest>& Request);
	void ShutdownRequests();

	/**
	 * Tracks a request's worker thread for as long as it is unjoined.
	 *
	 * This is what lets the module answer whether any of its own code is still executing, which a
	 * settled result does not say. Game thread only, and each call must be paired with the other.
	 */
	void NoteWorkerThreadStarted();
	void NoteWorkerThreadJoined();

	/** Whether this module has nothing outstanding at all. Game thread only. */
	bool AreRequestsIdle();

	/**
	 * Asks every live request to stop. Returns immediately, before any of them has stopped; work
	 * already under way settles once it notices. Game thread only.
	 */
	void RequestCancellationOfAllRequests();

	/**
	 * Cancels every live request and ticks until all of them have settled, released their readers
	 * and joined their threads. The caller must already have stopped accepting requests, or work
	 * added mid-drain would never let it reach idle. A false return means work outlived
	 * TimeoutSeconds and is still live, and the caller must then join it itself through Drain().
	 * Game thread only.
	 */
	bool DrainRequests(double TimeoutSeconds);
#if WITH_DEV_AUTOMATION_TESTS
	/**
	 * Drains like teardown does, then accepts work again before returning so later tests can
	 * still dispatch requests. False means the drain timed out, and work is then still live
	 * and the module stays closed to new requests.
	 */
	bool DrainRequestsForTesting(double TimeoutSeconds);
#endif
}
