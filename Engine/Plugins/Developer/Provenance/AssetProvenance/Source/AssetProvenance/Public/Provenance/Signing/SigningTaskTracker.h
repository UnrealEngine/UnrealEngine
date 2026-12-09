// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreGlobals.h"
#include "Misc/AssertionMacros.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Templates/Identity.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenance
{
/**
 * Hands the results of tracked tasks to callbacks. Nothing calls back on its own: PollCompletion and WaitAndCallBack run the callbacks
 * of completed tasks on the calling thread. Every member is game thread only, so callbacks run on the game thread, and results are
 * moved out of their tasks and destroyed there. Call PollCompletion regularly, for example from a ticker.
 * Hold it as a member, and destroy it before the standards of its tasks are unregistered.
 */
class FSigningTaskTracker : public FNoncopyable
{
public:

	/** Waits for every tracked task, then destroys the results without calling back. Game thread only. */
	ASSETPROVENANCE_API ~FSigningTaskTracker();

	/** Tracks InTask. PollCompletion or WaitAndCallBack calls InOnCompleted once InTask completes. Game thread only. */
	template<typename ResultType>
	void Track(UE::Tasks::TTask<ResultType> InTask, TUniqueFunction<void(TIdentity_T<ResultType>&)> InOnCompleted)
	{
		check(IsInGameThread());
		TUniqueFunction<void()> CallBack = [Task = InTask, OnCompleted = MoveTemp(InOnCompleted)]() mutable
		{
			ResultType Result = MoveTemp(Task.GetResult());
			OnCompleted(Result);
		};
		TUniqueFunction<void()> Discard = [Task = InTask]() mutable
		{
			const ResultType Discarded = MoveTemp(Task.GetResult());
		};
		Pending.Add(FPendingTask{ .Task = MoveTemp(InTask), .OnCompleted = MoveTemp(CallBack), .DiscardResult = MoveTemp(Discard) });
	}

	/**
	 * Calls back for every tracked task that completed, in the order they were tracked, and stops tracking them. Game thread only.
	 * Callbacks can track new tasks. They must not destroy this tracker.
	 */
	ASSETPROVENANCE_API void PollCompletion();

	/**
	 * Waits for every tracked task, then calls back for each, in the order they were tracked. Game thread only.
	 * Does not wait for tasks that the callbacks track.
	 */
	ASSETPROVENANCE_API void WaitAndCallBack();

	/** @return Whether any tracked task has not called back yet. */
	bool HasPending() const { return !Pending.IsEmpty(); }

private:

	/** A tracked task and the callbacks that hand its result to the caller or destroy it. */
	struct FPendingTask
	{
		/**
		 * Lets the tracker wait for the task and check IsCompleted without knowing ResultType.
		 * OnCompleted and DiscardResult each hold the typed task, which they need to move the result out.
		 */
		UE::Tasks::FTask Task;

		/** Moves the result out of the task and calls the caller's callback with it. */
		TUniqueFunction<void()> OnCompleted;

		/** Moves the result out of the task and destroys it. */
		TUniqueFunction<void()> DiscardResult;
	};

	/** Tasks that have not called back yet, in the order they were tracked. */
	TArray<FPendingTask> Pending;
};
}
