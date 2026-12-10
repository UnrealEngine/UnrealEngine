// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::CharacterEditToolsEditor::Tests
{
	/**
	 * The steps of a test that waits for asynchronous work, run as one latent command: each wait is checked once per editor
	 * frame, so the editor ticks (tasks, the core ticker, rendering) between checks instead of a loop blocking the game thread
	 * inside RunTest. A wait that times out or an action that returns false fails the test, skips the remaining steps and runs
	 * the Finally steps, which always run.
	 */
	class FLatentTestSteps final : public IAutomationLatentCommand
	{
	public:
		explicit FLatentTestSteps(FAutomationTestBase& InTest)
			: Test(InTest)
		{
		}

		/** A test dropped by the framework before its steps ended still runs its cleanups. */
		virtual ~FLatentTestSteps() override
		{
			for (TFunction<void()>& Cleanup : Cleanups)
			{
				Cleanup();
			}
		}

		/** Runs InAction; false stops the test (the action reports why). */
		FLatentTestSteps& Then(TFunction<bool()> InAction)
		{
			FStep& Step = Steps.AddDefaulted_GetRef();
			Step.Action = MoveTemp(InAction);
			return *this;
		}

		/** Runs InAction, which cannot stop the test. */
		FLatentTestSteps& Do(TFunction<void()> InAction)
		{
			return Then([Action = MoveTemp(InAction)]()
			{
				Action();
				return true;
			});
		}

		/** Waits until InCondition holds; fails the test with InWhat when it does not within InTimeoutSeconds. */
		FLatentTestSteps& WaitUntil(const FString& InWhat, TFunction<bool()> InCondition, double InTimeoutSeconds = 30.0)
		{
			FStep& Step = Steps.AddDefaulted_GetRef();
			Step.What = InWhat;
			Step.Condition = MoveTemp(InCondition);
			Step.TimeoutSeconds = InTimeoutSeconds;
			return *this;
		}

		/** Lets InSeconds of editor frames run, for work that should not happen (a request that must not be sent). */
		FLatentTestSteps& WaitFor(double InSeconds)
		{
			FStep& Step = Steps.AddDefaulted_GetRef();
			Step.MinSeconds = InSeconds;
			return *this;
		}

		/** Runs InCleanup at the end, also when a step failed. */
		FLatentTestSteps& Finally(TFunction<void()> InCleanup)
		{
			Cleanups.Add(MoveTemp(InCleanup));
			return *this;
		}

		/** Queues the steps; they start on the next frame, after RunTest returns. */
		static void Enqueue(const TSharedRef<FLatentTestSteps>& InSteps)
		{
			FAutomationTestFramework::Get().EnqueueLatentCommand(InSteps);
		}

		virtual bool Update() override
		{
			while (!bFailed && NextStep < Steps.Num())
			{
				FStep& Step = Steps[NextStep];
				const double Now = FPlatformTime::Seconds();
				if (Step.StartTime < 0.0)
				{
					Step.StartTime = Now;
				}
				if (Step.MinSeconds > 0.0 && Now - Step.StartTime < Step.MinSeconds)
				{
					return false;
				}
				if (Step.Condition && !Step.Condition())
				{
					if (Now - Step.StartTime < Step.TimeoutSeconds)
					{
						return false;
					}
					Test.AddError(FString::Printf(TEXT("Timed out after %.1f s waiting until: %s"), Step.TimeoutSeconds, *Step.What));
					bFailed = true;
					break;
				}
				if (Step.Action && !Step.Action())
				{
					bFailed = true;
					break;
				}
				++NextStep;
			}

			for (TFunction<void()>& Cleanup : Cleanups)
			{
				Cleanup();
			}
			Cleanups.Reset();
			return true;
		}

	private:
		struct FStep
		{
			FString What;
			TFunction<bool()> Condition;
			TFunction<bool()> Action;
			double TimeoutSeconds = 0.0;
			double MinSeconds = 0.0;
			double StartTime = -1.0;
		};

		FAutomationTestBase& Test;
		TArray<FStep> Steps;
		TArray<TFunction<void()>> Cleanups;
		int32 NextStep = 0;
		bool bFailed = false;
	};
}

#endif
