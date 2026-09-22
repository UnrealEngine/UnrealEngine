// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PreprocessorHelpers.h"
#include "Misc/AutomationTest.h"

#include "WritableSignal.h"
#include "ComputedSignal.h"
#include "Effect.h"

namespace UE::Signals::Tests
{
	BEGIN_DEFINE_SPEC(FSignalsCoreTestFixture, "Signals.Core", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	
	END_DEFINE_SPEC(FSignalsCoreTestFixture)
	
		void FSignalsCoreTestFixture::Define()
	{
		It("WritableSignal stores values that can be retrieved", [this]
			{
				TWritableSignal<int32> Signal(0);
				AddErrorIfFalse(Signal.Get() == 0, TEXT("The current value should match the initial value."));
				Signal.Set(10);
				AddErrorIfFalse(Signal.Get() == 10, TEXT("Setting the value should change the current value."));
			});

		It("WritableSignal sends change messages when set", [this]
			{
				TWritableSignal<int32> Signal(0);
				int32 SentValue = -1;

				FDelegateHandle Handle = Signal.SubscribeLambda([&SentValue, &Signal]()
					{
						SentValue = Signal.Get();
					});
				AddErrorIfFalse(SentValue != Signal.Get(), TEXT("Subscribing to a signal doesn't send you the current value immediately."));

				Signal.Set(10);
				AddErrorIfFalse(SentValue == 10, TEXT("Setting a value should broadcast that value to subscribers."));

				Signal.Unsubscribe(Handle);
				Signal.Set(20);
				AddErrorIfFalse(SentValue == 10, TEXT("Unsubscribed targets should no longer be called by change events."));
			});

		It("ComputeSignal retrieve proper values", [this]
		{
			constexpr int32 ComputedValueA = 3;
			TComputedSignal<int32>::FPtr Signal = ComputedLambda([ComputedValueA]
				{
					return ComputedValueA;
				});

			AddErrorIfFalse(Signal->Get() == ComputedValueA, TEXT("The current value should match the expected computed value."));
		});

		It("ComputeSignal track signal change when set", [this]
			{
				constexpr int32 ComputedValueA = -5;
				TWritableSignal<int32>::FPtr Signal1 = Writable(1);
				TWritableSignal<int32>::FPtr Signal2 = Writable(2);
				TWritableSignal<int32>::FPtr Signal3 = Writable(3);

				TComputedSignal<int32>::FPtr ComputedSignal = ComputedLambda([&Signal1, &Signal2, &Signal3]
					{
						if (Signal1->Get() < Signal2->Get())
						{
							return Signal3->Get();
						}
						else
						{
							return ComputedValueA;
						}
					});

				TComputedSignal<int32>::FPtr ComputedSignal2 = ComputedLambda([&ComputedSignal]
					{
						return ComputedSignal->Get() + 1;
					});

				AddErrorIfFalse(ComputedSignal->Get() + 1 == ComputedSignal2->Get(), TEXT("Compute signal compute the right value"));

				Signal3->Set(10);
				AddErrorIfFalse(ComputedSignal->Get() == Signal3->Get(), TEXT("Compute signal update when a dependency change"));
				AddErrorIfFalse(ComputedSignal->Get() + 1 == ComputedSignal2->Get(), TEXT("ComputeSignal2 also update when the first one change"));

				Signal1->Set(5);
				AddErrorIfFalse(ComputedSignal->Get() == ComputedValueA, TEXT("Compute signal update when a dependency change"));
				AddErrorIfFalse(ComputedSignal->Get() + 1 == ComputedSignal2->Get(), TEXT("ComputeSignal2 also update when the first one change"));

				Signal2->Set(6);
				AddErrorIfFalse(ComputedSignal->Get() == Signal3->Get(), TEXT("Compute signal update when a dependency change"));
				AddErrorIfFalse(ComputedSignal->Get() + 1 == ComputedSignal2->Get(), TEXT("ComputeSignal2 also update when the first one change"));
			});


		It("ComputeSignal only compute when needed", [this]
			{
				constexpr int32 ComputedValueA = -5;
				TWritableSignal<int32>::FPtr Signal1 = Writable(1);
				TWritableSignal<int32>::FPtr Signal2 = Writable(2);
				TWritableSignal<int32>::FPtr Signal3 = Writable(3);

				int32 ComputeValueCount = 0;

				TComputedSignal<int32>::FPtr ComputedSignal = ComputedLambda([&Signal1, &Signal2, &Signal3, &ComputeValueCount]
					{
						++ComputeValueCount;
						if (Signal1->Get() < Signal2->Get())
						{
							return Signal3->Get();
						}
						else
						{
							return ComputedValueA;
						}
					});

				TComputedSignal<int32>::FPtr ComputedSignal2 = ComputedLambda([&ComputedSignal, &ComputeValueCount]
					{
						++ComputeValueCount;
						return ComputedSignal->Get() + 1;
					});

				ComputedSignal2->Get();
				AddErrorIfFalse(ComputeValueCount == 2, TEXT("We computed two values from the ComputedSignals"));

				ComputedSignal->Get();
				AddErrorIfFalse(ComputeValueCount == 2, TEXT("The value should be cached and we shouldn't compute a new value"));

				Signal3->Set(10);
				ComputedSignal->Get();
				AddErrorIfFalse(ComputeValueCount == 3, TEXT("We computed three values from the ComputedSignals"));
				ComputedSignal2->Get();
				AddErrorIfFalse(ComputeValueCount == 4, TEXT("We computed four values from the ComputedSignals"));

				Signal1->Set(5);
				ComputedSignal2->Get();
				AddErrorIfFalse(ComputeValueCount == 6, TEXT("We computed six values from the ComputedSignals"));

				Signal3->Set(15);
				ComputedSignal2->Get();
				AddErrorIfFalse(ComputeValueCount == 6, TEXT("We still have computed six values from the ComputedSignals since we are not tracking the signal3 at the moment"));

				Signal2->Set(6);
				ComputedSignal2->Get();
				AddErrorIfFalse(ComputeValueCount == 8, TEXT("We computed height values from the ComputedSignals"));
			});

		It("Effect executes its lambda when computed", [this]
			{
				int32 ExecutionCount = 0;

				FEffect::FPtr Effect = EffectLambda([&ExecutionCount]
					{
						++ExecutionCount;
					});

				AddErrorIfFalse(Effect->IsDirty(), TEXT("A newly created effect should start dirty so that it runs at least once."));
				AddErrorIfFalse(ExecutionCount == 0, TEXT("Creating an effect should not execute its lambda."));

				Effect->Compute();
				AddErrorIfFalse(ExecutionCount == 1, TEXT("Computing an effect should execute its lambda."));
				AddErrorIfFalse(!Effect->IsDirty(), TEXT("An effect should no longer be dirty once it has been computed."));
			});

		It("Effect is invalidated when a signal it read is changed", [this]
			{
				TWritableSignal<int32>::FPtr Signal = Writable(1);

				int32 ExecutionCount = 0;
				int32 ObservedValue = 0;

				FEffect::FPtr Effect = EffectLambda([&Signal, &ExecutionCount, &ObservedValue]
					{
						++ExecutionCount;
						ObservedValue = Signal->Get();
					});

				Effect->Compute();
				AddErrorIfFalse(ExecutionCount == 1, TEXT("Computing an effect should execute its lambda."));
				AddErrorIfFalse(ObservedValue == 1, TEXT("The effect should observe the current value of the signal it reads."));
				AddErrorIfFalse(!Effect->IsDirty(), TEXT("An effect should not be dirty immediately after being computed."));

				Signal->Set(10);
				AddErrorIfFalse(Effect->IsDirty(), TEXT("Changing a signal read by the effect should invalidate the effect."));
				AddErrorIfFalse(ExecutionCount == 1, TEXT("Invalidating an effect should not execute it again. The owner decides when to recompute."));

				Effect->Compute();
				AddErrorIfFalse(ExecutionCount == 2, TEXT("Recomputing an invalidated effect should execute its lambda again."));
				AddErrorIfFalse(ObservedValue == 10, TEXT("Recomputing the effect should observe the new value of the signal."));
				AddErrorIfFalse(!Effect->IsDirty(), TEXT("The effect should be clean again after being recomputed."));

				Signal->Set(20);
				AddErrorIfFalse(Effect->IsDirty(), TEXT("The effect should re-subscribe to its dependencies each time it is computed."));
			});

		It("Effect is invalidated by every signal it read", [this]
			{
				TWritableSignal<int32>::FPtr Signal1 = Writable(1);
				TWritableSignal<int32>::FPtr Signal2 = Writable(2);

				int32 ObservedSum = 0;

				FEffect::FPtr Effect = EffectLambda([&Signal1, &Signal2, &ObservedSum]
					{
						ObservedSum = Signal1->Get() + Signal2->Get();
					});

				Effect->Compute();
				AddErrorIfFalse(ObservedSum == 3, TEXT("The effect should observe the current value of every signal it reads."));

				Signal1->Set(10);
				AddErrorIfFalse(Effect->IsDirty(), TEXT("Changing the first signal read by the effect should invalidate the effect."));

				Effect->Compute();
				AddErrorIfFalse(ObservedSum == 12, TEXT("Recomputing the effect should observe the new value of the first signal."));

				Signal2->Set(20);
				AddErrorIfFalse(Effect->IsDirty(), TEXT("Changing the second signal read by the effect should invalidate the effect."));

				Effect->Compute();
				AddErrorIfFalse(ObservedSum == 30, TEXT("Recomputing the effect should observe the new value of the second signal."));
			});

		It("Effect only tracks the signals read by its most recent computation", [this]
			{
				TWritableSignal<bool>::FPtr Condition = Writable(true);
				TWritableSignal<int32>::FPtr SignalA = Writable(1);
				TWritableSignal<int32>::FPtr SignalB = Writable(2);

				int32 ObservedValue = 0;

				FEffect::FPtr Effect = EffectLambda([&Condition, &SignalA, &SignalB, &ObservedValue]
					{
						ObservedValue = Condition->Get() ? SignalA->Get() : SignalB->Get();
					});

				Effect->Compute();
				AddErrorIfFalse(ObservedValue == 1, TEXT("The effect should observe the signal selected by the condition."));

				SignalB->Set(20);
				AddErrorIfFalse(!Effect->IsDirty(), TEXT("Changing a signal that the effect did not read should not invalidate the effect."));

				SignalA->Set(10);
				AddErrorIfFalse(Effect->IsDirty(), TEXT("Changing a signal that the effect did read should invalidate the effect."));

				Effect->Compute();
				AddErrorIfFalse(ObservedValue == 10, TEXT("Recomputing the effect should observe the new value of the tracked signal."));

				Condition->Set(false);
				AddErrorIfFalse(Effect->IsDirty(), TEXT("Changing the condition signal should invalidate the effect."));

				Effect->Compute();
				AddErrorIfFalse(ObservedValue == 20, TEXT("Recomputing the effect should follow the new branch and observe the other signal."));

				SignalA->Set(100);
				AddErrorIfFalse(!Effect->IsDirty(), TEXT("The effect should stop tracking a signal that its latest computation no longer reads."));

				SignalB->Set(200);
				AddErrorIfFalse(Effect->IsDirty(), TEXT("The effect should track the signal that its latest computation started reading."));
			});

		It("Effect sends a change message when it is invalidated", [this]
			{
				TWritableSignal<int32>::FPtr Signal = Writable(1);

				FEffect::FPtr Effect = EffectLambda([&Signal]
					{
						Signal->Get();
					});

				int32 InvalidationCount = 0;
				FDelegateHandle Handle = Effect->SubscribeLambda([&InvalidationCount]
					{
						++InvalidationCount;
					});

				Effect->Compute();
				AddErrorIfFalse(InvalidationCount == 0, TEXT("Computing an effect should not notify its subscribers."));

				Signal->Set(10);
				AddErrorIfFalse(InvalidationCount == 1, TEXT("An effect should notify its subscribers when a signal it read is changed."));

				Signal->Set(20);
				AddErrorIfFalse(InvalidationCount == 1, TEXT("An already dirty effect should not notify its subscribers again until it is recomputed."));

				Effect->Unsubscribe(Handle);
				Effect->Compute();
				Signal->Set(30);
				AddErrorIfFalse(InvalidationCount == 1, TEXT("Unsubscribed targets should no longer be notified when the effect is invalidated."));
			});
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS