// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PreprocessorHelpers.h"
#include "Misc/AutomationTest.h"

#include "WritableSignal.h"
#include "ComputedSignal.h"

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
			TComputedSignal<int32>::FPtr Signal = MakeShared<TComputedSignal<int32>>(
				TComputedSignal<int32>::FComputeEvent::CreateLambda([ComputedValueA]
					{
						return ComputedValueA;
					}));

			AddErrorIfFalse(Signal->Get() == ComputedValueA, TEXT("The current value should match the expected computed value."));
		});

		It("ComputeSignal track signal change when set", [this]
			{
				constexpr int32 ComputedValueA = -5;
				TWritableSignal<int32>::FPtr Signal1 = MakeShared<TWritableSignal<int32>>(1);
				TWritableSignal<int32>::FPtr Signal2 = MakeShared<TWritableSignal<int32>>(2);
				TWritableSignal<int32>::FPtr Signal3 = MakeShared<TWritableSignal<int32>>(3);

				TComputedSignal<int32>::FPtr ComputedSignal = MakeShared<TComputedSignal<int32>>(
					TComputedSignal<int32>::FComputeEvent::CreateLambda([&Signal1, &Signal2, &Signal3]()
						{
							if (Signal1->Get() < Signal2->Get())
							{
								return Signal3->Get();
							}
							else
							{
								return ComputedValueA;
							}
						}));

				TComputedSignal<int32>::FPtr ComputedSignal2 = MakeShared<TComputedSignal<int32>>(
					TComputedSignal<int32>::FComputeEvent::CreateLambda([&ComputedSignal]()
						{
							return ComputedSignal->Get() + 1;
						}));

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
				TWritableSignal<int32>::FPtr Signal1 = MakeShared<TWritableSignal<int32>>(1);
				TWritableSignal<int32>::FPtr Signal2 = MakeShared<TWritableSignal<int32>>(2);
				TWritableSignal<int32>::FPtr Signal3 = MakeShared<TWritableSignal<int32>>(3);

				int32 ComputeValueCount = 0;

				TComputedSignal<int32>::FPtr ComputedSignal = MakeShared<TComputedSignal<int32>>(
					TComputedSignal<int32>::FComputeEvent::CreateLambda([&Signal1, &Signal2, &Signal3, &ComputeValueCount]()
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
						}));

				TComputedSignal<int32>::FPtr ComputedSignal2 = MakeShared<TComputedSignal<int32>>(
					TComputedSignal<int32>::FComputeEvent::CreateLambda([&ComputedSignal, &ComputeValueCount]()
						{
							++ComputeValueCount;
							return ComputedSignal->Get() + 1;
						}));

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
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS