// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"

#include "LoreResult.h"

/**
 * Which thread an asynchronous operation's future is fulfilled on.
 *
 * The hop onto it happens before the promise is set, never inside the continuation: a continuation
 * attached to the future runs the moment the promise is fulfilled, so fulfilling on a Lore worker
 * thread would mean caller code had already started running inside Lore's runtime.
 */
enum class ELoreCompletionThread : uint8
{
	/**
	 * A UE background worker, never the game thread and never the thread that delivered END.
	 *
	 * The default, because it matches where this work runs today: post-call side effects already
	 * execute on the source-control command thread once a blocking call has returned.
	 */
	WorkerThread,

	/** The game thread, for a continuation that touches Slate, UObjects or provider state. */
	GameThread,
};

class FLoreFuture;

namespace LoreCore
{
	LORECORE_API FLoreResult WaitFor(FLoreFuture& Future);
}

/**
 * A future for a LoreCore asynchronous call that also records the thread its result is delivered on.
 * Block on it only through LoreCore::WaitFor.
 */
class FLoreFuture
{
public:
	FLoreFuture() = default;

	FLoreFuture(TFuture<FLoreResult>&& InFuture, ELoreCompletionThread InCompletionThread)
		: Future(MoveTemp(InFuture))
		, CompletionThread(InCompletionThread)
	{
	}

	FLoreFuture(FLoreFuture&&) = default;
	FLoreFuture& operator=(FLoreFuture&&) = default;
	FLoreFuture(const FLoreFuture&) = delete;
	FLoreFuture& operator=(const FLoreFuture&) = delete;

	/** The thread this future's result is delivered on. */
	ELoreCompletionThread GetCompletionThread() const
	{
		return CompletionThread;
	}

	/** Whether this future still holds a result to wait for or consume. False once WaitFor has consumed it. */
	bool IsValid() const
	{
		return Future.IsValid();
	}

	/** Whether the result has been delivered. */
	bool IsReady() const
	{
		return Future.IsReady();
	}

	/** Waits at most Duration for the result to be delivered, without consuming it. Use LoreCore::WaitFor to wait without a bound. */
	bool WaitFor(const FTimespan& Duration) const
	{
		return Future.WaitFor(Duration);
	}

	/** Attaches a continuation that receives the result, as TFuture::Next does. */
	template <typename FuncType>
	auto Next(FuncType&& Continuation)
	{
		return Future.Next(Forward<FuncType>(Continuation));
	}

	/** Attaches a continuation that receives this future, as TFuture::Then does. */
	template <typename FuncType>
	auto Then(FuncType&& Continuation)
	{
		return Future.Then(Forward<FuncType>(Continuation));
	}

	/** Releases the plain future, dropping the completion thread. Existing callers that store a TFuture keep compiling. */
	operator TFuture<FLoreResult>() &&
	{
		return MoveTemp(Future);
	}

private:
	friend FLoreResult LoreCore::WaitFor(FLoreFuture& Future);

	FLoreResult Consume()
	{
		return Future.Consume();
	}

	TFuture<FLoreResult> Future;
	ELoreCompletionThread CompletionThread = ELoreCompletionThread::WorkerThread;
};

namespace LoreCore
{

/**
 * Blocks until Future resolves and returns its result, consuming the future.
 *
 * Never call it on the game thread for a future whose completion thread is
 * ELoreCompletionThread::GameThread: that result is delivered by a core ticker which cannot tick
 * while the game thread blocks here, so the wait would never return; WaitFor fails an ensure instead and returns an error result carrying the diagnostic, without waiting; the future stays valid and still resolves on the game thread.
 * Use ELoreCompletionThread::WorkerThread for calls you block on, or attach a continuation with
 * Next(). A worker thread waiting on a GameThread future still hangs if the game thread is itself
 * blocked on that worker.
 */
LORECORE_API FLoreResult WaitFor(FLoreFuture& Future);

/** The rvalue form of WaitFor, for a call whose future is waited on in place. */
inline FLoreResult WaitFor(FLoreFuture&& Future)
{
	return WaitFor(Future);
}

} // namespace LoreCore
