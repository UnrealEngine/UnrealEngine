// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/PimplPtr.h"

/**
 * Editor toast covering a single depth generation run: one notification that opens in a pending state,
 * tracks frames as the pipeline completes them, and settles into success or failure.
 *
 * Every method is safe to call from any thread. The generation service raises its callbacks on whichever
 * thread drives the pipeline - a worker, for this toolset - and Slate may only be touched on the game
 * thread, so this class marshals internally rather than making each call site remember to.
 *
 * Progress reports are throttled where they are made, not after the thread hop: a long take would
 * otherwise post thousands of game-thread tasks to rewrite text faster than anyone can read it, and
 * nearly all of them would be discarded on arrival having already paid for the hop. A report inside the
 * throttle window returns after a couple of atomic loads. Only the most recent count is ever displayed,
 * so dropping the intervening ones loses nothing.
 */
class FMetaHumanDepthGeneratorNotifier : public TSharedFromThis<FMetaHumanDepthGeneratorNotifier>
{
private:

	struct FPrivateToken { explicit FPrivateToken() = default; };

public:

	struct FButtonInfo
	{
		FText Text;
		FSimpleDelegate Delegate;
	};

	/**
	 * Creates the notifier and shows the pending toast.
	 *
	 * Game thread only - the returned notifier may then be used from any thread. When Slate is not
	 * available, as in a commandlet, this still returns a valid notifier that quietly does nothing, so
	 * callers need no headless special case.
	 */
	static TSharedRef<FMetaHumanDepthGeneratorNotifier> Attach(const FText& InTitle, TOptional<FButtonInfo> InButtonInfo);

	explicit FMetaHumanDepthGeneratorNotifier(const FText& InTitle, FPrivateToken);
	~FMetaHumanDepthGeneratorNotifier();

	FMetaHumanDepthGeneratorNotifier(const FMetaHumanDepthGeneratorNotifier&) = delete;
	FMetaHumanDepthGeneratorNotifier& operator=(const FMetaHumanDepthGeneratorNotifier&) = delete;

	/**
	 * Publishes the total frame count, once the pipeline has been built and knows it.
	 *
	 * Optional: until this is called the toast reports a bare processed count rather than a ratio.
	 */
	void SetTotalFrameCount(int32 InTotalFrameCount);

	/** Reports how many frames the pipeline has finished. */
	void UpdateProgress(int32 InCompletedFrameCount);

	/** Settles the toast as succeeded. The first Finish call wins; later progress is ignored. */
	void FinishSuccess(const FText& InMessage);

	/** Settles the toast as failed, offering a link to the output log. */
	void FinishFailure(const FText& InMessage);

private:

	class FImpl;

	/** Runs InWork against the implementation on the game thread, keeping this notifier alive until it does. */
	void RunOnGameThread(TUniqueFunction<void(FImpl&)> InWork);

	TPimplPtr<FImpl> Impl;
};
