// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/PimplPtr.h"

/**
 * Editor toast covering a long-running process: one notification that opens in a pending state,
 * tracks progress as work completes, and settles into success or failure.
 *
 * Every method is safe to call from any thread. Slate may only be touched on the game thread, so this class
 * marshals internally rather than making each call site remember to.
 *
 * Progress reports are throttled where they are made, not after the thread hop: a long run would otherwise
 * post thousands of game-thread tasks to rewrite text faster than anyone can read it. A report inside the
 * throttle window returns after a couple of atomic loads. Only the most recent value is ever displayed, so
 * dropping the intervening ones loses nothing.
 *
 * Progress is a float so callers can report either whole units (frames) or a percentage (Total = 100).
 */
class METAHUMANTOOLSETCORE_API FMetaHumanToolsetNotifier : public TSharedFromThis<FMetaHumanToolsetNotifier>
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
	 * Caller-supplied toast text. Any empty entry falls back to a neutral built-in string, so a caller only
	 * sets what its domain needs (for example "frames" wording, or a percentage).
	 */
	struct FFormatConfig
	{
		FFormatConfig()
		{
			NumberFormat.SetMaximumFractionalDigits(0);
		}

		/** Subtext shown while pending, before the first progress report. */
		FText StartingSubText;

		/** Progress once a total is known. {0} = completed, {1} = total. */
		FText ProgressRatioFormat;

		/** Progress before a total is known. {0} = completed. */
		FText ProgressFormat;

		/** Subtext after Finish. {0} = last completed value, {1} = elapsed whole seconds. */
		FText ElapsedFormat;

		/** Title used when the notifier is released without Finish having been called. */
		FText AbandonedText;

		/** Formatting for {0} and {1}. Default: grouped, no fractional digits. */
		FNumberFormattingOptions NumberFormat;
	};

	/**
	 * Creates the notifier and shows the pending toast.
	 *
	 * Game thread only - the returned notifier may then be used from any thread. When Slate is not
	 * available, as in a commandlet, this still returns a valid notifier that quietly does nothing, so
	 * callers need no headless special case.
	 */
	static TSharedRef<FMetaHumanToolsetNotifier> Attach(
		const FText& InTitle,
		TOptional<FButtonInfo> InButtonInfo = NullOpt,
		const FFormatConfig& InFormatConfig = FFormatConfig());

	explicit FMetaHumanToolsetNotifier(const FText& InTitle, const FFormatConfig& InFormatConfig, FPrivateToken);
	~FMetaHumanToolsetNotifier();

	FMetaHumanToolsetNotifier(const FMetaHumanToolsetNotifier&) = delete;
	FMetaHumanToolsetNotifier& operator=(const FMetaHumanToolsetNotifier&) = delete;

	/**
	 * Publishes the total, once known: a frame count, or 100 for percentage progress.
	 *
	 * Optional: until this is called the toast reports a bare completed value rather than a ratio.
	 */
	void SetTotal(float InTotal);

	/** Reports how much work has finished, in the same units as SetTotal. */
	void UpdateProgress(float InCompleted);

	/**
	 * Replaces the toast title and redraws the latest progress immediately, bypassing the throttle.
	 *
	 * Meant for rare phase changes such as moving to the next item of a batch; ignored after Finish. Report
	 * the new item's starting progress before calling this so the redraw does not show the previous value.
	 */
	void SetTitle(const FText& InTitle);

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
