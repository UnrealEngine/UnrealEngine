// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PreprocessorHelpers.h"
#include "Misc/AutomationTest.h"

#include "WritableSignal.h"
#include "ComputedSignal.h"
#include "Effect.h"
#include "SlateSignal.h"

#include "Components/SceneComponent.h"
#include "Interfaces/Interface_AssetUserData.h"
#include "UObject/Package.h"

namespace UE::Signals::Tests
{
	// Signal traits must select storage matching the signal type.
	static_assert(std::is_same_v<TSignalTraits<int32>::FStorage, int32>, "Values should be stored by value.");
	static_assert(std::is_same_v<TSignal<int32>::FGetResult, const int32&>, "Values should be returned by const reference.");

	static_assert(std::is_same_v<TSignalTraits<IInterface_AssetUserData>::FStorage, TWeakInterfacePtr<IInterface_AssetUserData>>, "IInterfaces should be stored as TWeakInterfacePtr.");
	static_assert(std::is_same_v<TSignalTraits<USceneComponent>::FStorage, TWeakObjectPtr<USceneComponent>>, "UObjects should be stored as TWeakObjectPtr.");
	static_assert(std::is_same_v<TSignalTraits<const USceneComponent>::FStorage, TWeakObjectPtr<const USceneComponent>>, "Const UObjects should be stored as TWeakObjectPtr.");
	static_assert(std::is_same_v<TSignal<USceneComponent>::FValue, USceneComponent*> && std::is_same_v<TSignal<USceneComponent>::FGetResult, USceneComponent*>, "UObject signals should be set with and return raw pointers.");

	static_assert(std::is_same_v<TSignalTraits<int32*>::FStorage, int32*>, "Other pointers should be stored as raw pointers.");

	// Deliberately never defined, to cover pimpl and opaque handle signals.
	struct FOpaque;
	static_assert(std::is_same_v<TSignalTraits<FOpaque*>::FStorage, FOpaque*>, "Pointers to incomplete types should be stored as raw pointers.");
	static_assert(std::is_same_v<TWritableSignal<FOpaque*>::FValue, FOpaque*>, "Explicitly named signals of pointers to incomplete types should compile.");
	static_assert(std::is_same_v<TSignal<int32*>::FGetResult, int32*>, "Other pointers should be returned by value.");

	// Deducing a signal from a value must map UObject and IInterface pointers back to the pointee type.
	static_assert(std::is_same_v<TSignalObjectType_T<USceneComponent*>, USceneComponent>, "UObject pointers should map to the object type.");
	static_assert(std::is_same_v<TSignalObjectType_T<const USceneComponent*>, const USceneComponent>, "Const UObject pointers should map to the const object type.");
	static_assert(std::is_same_v<TSignalObjectType_T<IInterface_AssetUserData*>, IInterface_AssetUserData>, "IInterface pointers should map to the interface type.");
	static_assert(std::is_same_v<TSignalObjectType_T<TObjectPtr<USceneComponent>>, USceneComponent>, "TObjectPtrs should map to the object type.");
	static_assert(std::is_same_v<TSignalObjectType_T<const TObjectPtr<USceneComponent>>, USceneComponent>, "Const TObjectPtrs should map to the object type.");
	static_assert(std::is_same_v<TSignalObjectType_T<TObjectPtr<const USceneComponent>>, const USceneComponent>, "TObjectPtrs to const objects should map to the const object type.");
	static_assert(std::is_same_v<decltype(Writable(std::declval<TObjectPtr<USceneComponent>>())), TWritableSignal<USceneComponent>::FPtr>, "Writable() from a TObjectPtr should create a weakly held UObject signal.");
	static_assert(std::is_same_v<decltype(Writable(std::declval<TObjectPtr<USceneComponent>&>())), TWritableSignal<USceneComponent>::FPtr>, "Writable() from a TObjectPtr lvalue should create a weakly held UObject signal.");
	static_assert(std::is_same_v<decltype(ComputedLambda(std::declval<const TObjectPtr<USceneComponent>&(*)()>())), TComputedSignal<USceneComponent>::FPtr>, "ComputedLambda() returning a const TObjectPtr reference should create a weakly held UObject signal.");
	static_assert(std::is_same_v<TSignalObjectType_T<int32*>, int32*>, "Other pointers should map to themselves.");
	static_assert(std::is_same_v<TSignalObjectType_T<void*>, void*>, "Void pointers should map to themselves.");
	static_assert(std::is_same_v<TSignalObjectType_T<void(*)()>, void(*)()>, "Function pointers should map to themselves.");
	static_assert(std::is_same_v<TSignalObjectType_T<int32>, int32>, "Values should map to themselves.");

	// Writable pointer signals must only accept implicit pointer conversions.
	template<typename SignalType, typename ArgType>
	constexpr bool TCanSet_V = requires(SignalType& Signal, const ArgType& Arg) { Signal.Set(Arg); };

	template<typename SignalType, typename ArgType>
	constexpr bool TCanConstruct_V = std::is_constructible_v<SignalType, const ArgType&>;

	static_assert(TCanSet_V<TWritableSignal<USceneComponent>, USceneComponent*>, "Setting a UObject signal from its own pointer type should be allowed.");
	static_assert(TCanSet_V<TWritableSignal<USceneComponent>, std::nullptr_t>, "Setting a UObject signal to nullptr should be allowed.");
	static_assert(TCanSet_V<TWritableSignal<UObject>, USceneComponent*>, "Setting a UObject signal from a derived pointer should be allowed.");
	static_assert(TCanSet_V<TWritableSignal<const USceneComponent>, USceneComponent*>, "Setting a const UObject signal from a mutable pointer should be allowed.");
	static_assert(TCanSet_V<TWritableSignal<USceneComponent>, TObjectPtr<USceneComponent>>, "Setting a UObject signal from a TObjectPtr should be allowed.");
	static_assert(!TCanSet_V<TWritableSignal<USceneComponent>, const USceneComponent*>, "Setting a UObject signal must not cast away const.");
	static_assert(!TCanSet_V<TWritableSignal<USceneComponent>, UObject*>, "Setting a UObject signal must not perform an unchecked downcast.");
	static_assert(!TCanSet_V<TWritableSignal<USceneComponent>, UPackage*>, "Setting a UObject signal must not reinterpret an unrelated pointer.");
	static_assert(!TCanSet_V<TWritableSignal<int32*>, const int32*>, "Setting a raw pointer signal must not cast away const.");
	static_assert(TCanSet_V<TWritableSignal<FOpaque*>, FOpaque*>, "Setting a pointer signal of an incomplete type should be allowed.");
	static_assert(TCanConstruct_V<TWritableSignal<FOpaque*>, FOpaque*>, "Constructing a pointer signal of an incomplete type should be allowed.");

	static_assert(TCanConstruct_V<TWritableSignal<UObject>, USceneComponent*>, "Constructing a UObject signal from a derived pointer should be allowed.");
	static_assert(!TCanConstruct_V<TWritableSignal<USceneComponent>, const USceneComponent*>, "Constructing a UObject signal must not cast away const.");
	static_assert(!TCanConstruct_V<TWritableSignal<USceneComponent>, UObject*>, "Constructing a UObject signal must not perform an unchecked downcast.");
	static_assert(!TCanConstruct_V<TWritableSignal<USceneComponent>, UPackage*>, "Constructing a UObject signal must not reinterpret an unrelated pointer.");

	// Writable value signals still accept explicit conversions.
	struct FExplicitValue
	{
		FExplicitValue() = default;
		explicit FExplicitValue(int32 InValue) : Value(InValue) {}
		int32 Value = 0;
	};
	static_assert(TCanSet_V<TWritableSignal<FExplicitValue>, int32>, "Setting a value signal via an explicit conversion should be allowed.");
	static_assert(TCanConstruct_V<TWritableSignal<FExplicitValue>, int32>, "Constructing a value signal via an explicit conversion should be allowed.");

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

		It("Effect does not track signals read in an untrack scope", [this]
			{
				TWritableSignal<int32>::FPtr Before = Writable(1);
				TWritableSignal<int32>::FPtr Untracked = Writable(2);
				TWritableSignal<int32>::FPtr After = Writable(3);

				int32 ObservedSum = 0;

				FEffect::FPtr Effect = EffectLambda([&Before, &Untracked, &After, &ObservedSum]
					{
						ObservedSum = Before->Get();
						{
							FUntrackScope Untrack;
							ObservedSum += Untracked->Get();
						}
						ObservedSum += After->Get();
					});

				Effect->Compute();
				AddErrorIfFalse(ObservedSum == 6, TEXT("Signals read in an untrack scope should still return their current value."));

				Untracked->Set(20);
				AddErrorIfFalse(!Effect->IsDirty(), TEXT("Changing a signal read in an untrack scope should not invalidate the effect."));

				Before->Set(10);
				AddErrorIfFalse(Effect->IsDirty(), TEXT("Signals read before an untrack scope should still be tracked."));

				Effect->Compute();
				AddErrorIfFalse(ObservedSum == 33, TEXT("Recomputing the effect should observe the latest value of the untracked signal."));

				After->Set(30);
				AddErrorIfFalse(Effect->IsDirty(), TEXT("Signals read after an untrack scope ends should be tracked again."));
			});

		It("ComputedSignal does not track signals read in an untrack scope", [this]
			{
				TWritableSignal<int32>::FPtr Tracked = Writable(1);
				TWritableSignal<int32>::FPtr Untracked = Writable(2);

				int32 ComputeCount = 0;

				TComputedSignal<int32>::FPtr ComputedSignal = ComputedLambda([&Untracked, &ComputeCount]
					{
						++ComputeCount;
						FUntrackScope Untrack;
						return Untracked->Get();
					});

				TComputedSignal<int32>::FPtr Sum = ComputedLambda([&Tracked, &Untracked]
					{
						const int32 UntrackedValue = [&Untracked]
						{
							FUntrackScope Untrack;
							return Untracked->Get();
						}();
						return Tracked->Get() + UntrackedValue;
					});

				AddErrorIfFalse(ComputedSignal->Get() == 2, TEXT("A computed signal should return the value read in an untrack scope."));
				AddErrorIfFalse(Sum->Get() == 3, TEXT("A computed signal should combine tracked and untracked values."));

				Untracked->Set(20);
				AddErrorIfFalse(ComputedSignal->Get() == 2, TEXT("Changing a signal read in an untrack scope should not recompute the computed signal."));
				AddErrorIfFalse(ComputeCount == 1, TEXT("The computed signal should not have been recomputed."));
				AddErrorIfFalse(Sum->Get() == 3, TEXT("Changing only an untracked signal should leave the cached value in place."));

				Tracked->Set(10);
				AddErrorIfFalse(Sum->Get() == 30, TEXT("Changing a tracked signal should recompute and observe the latest untracked value."));
			});

		It("ComputedSignal read in an untrack scope still tracks its own dependencies", [this]
			{
				TWritableSignal<int32>::FPtr Inner = Writable(1);

				TComputedSignal<int32>::FPtr InnerComputed = ComputedLambda([&Inner]
					{
						return Inner->Get() * 2;
					});

				int32 ObservedValue = 0;

				FEffect::FPtr Effect = EffectLambda([&InnerComputed, &ObservedValue]
					{
						FUntrackScope Untrack;
						ObservedValue = InnerComputed->Get();
					});

				Effect->Compute();
				AddErrorIfFalse(ObservedValue == 2, TEXT("The effect should observe the computed value."));

				Inner->Set(5);
				AddErrorIfFalse(!Effect->IsDirty(), TEXT("A computed signal read in an untrack scope should not become a dependency of the effect."));
				AddErrorIfFalse(InnerComputed->Get() == 10, TEXT("A computed signal first evaluated in an untrack scope should still track its own dependencies."));

				Inner->Set(7);
				AddErrorIfFalse(InnerComputed->Get() == 14, TEXT("The computed signal should keep tracking its dependencies after being read outside the untrack scope."));
			});

		It("Untrack scopes can be nested", [this]
			{
				TWritableSignal<int32>::FPtr Outer = Writable(1);
				TWritableSignal<int32>::FPtr Nested = Writable(2);
				TWritableSignal<int32>::FPtr Between = Writable(3);

				FEffect::FPtr Effect = EffectLambda([&Outer, &Nested, &Between]
					{
						FUntrackScope OuterUntrack;
						Outer->Get();
						{
							FUntrackScope NestedUntrack;
							Nested->Get();
						}
						Between->Get();
					});

				Effect->Compute();

				Outer->Set(10);
				Nested->Set(20);
				Between->Set(30);
				AddErrorIfFalse(!Effect->IsDirty(), TEXT("Ending a nested untrack scope should not resume tracking while an outer untrack scope is alive."));
			});

		It("Untrack scope outside of any computation has no effect", [this]
			{
				TWritableSignal<int32>::FPtr Signal = Writable(1);
				{
					FUntrackScope Untrack;
					AddErrorIfFalse(Signal->Get() == 1, TEXT("Signals read in an untrack scope outside of a computation should return their value."));
				}

				FEffect::FPtr Effect = EffectLambda([&Signal]
					{
						Signal->Get();
					});

				Effect->Compute();
				Signal->Set(10);
				AddErrorIfFalse(Effect->IsDirty(), TEXT("Tracking should work normally after an untrack scope outside of a computation ends."));
			});

		It("Raw pointer signal stores and returns pointers", [this]
			{
				int32 ValueA = 1;
				int32 ValueB = 2;

				TWritableSignal<int32*> Signal(&ValueA);
				AddErrorIfFalse(Signal.Get() == &ValueA, TEXT("The current pointer should match the initial pointer."));

				int32 ChangeCount = 0;
				Signal.SubscribeLambda([&ChangeCount]
					{
						++ChangeCount;
					});

				Signal.Set(&ValueB);
				AddErrorIfFalse(Signal.Get() == &ValueB, TEXT("Setting the pointer should change the current pointer."));
				AddErrorIfFalse(ChangeCount == 1, TEXT("Setting the pointer should broadcast a change message."));

				Signal.Set(nullptr);
				AddErrorIfFalse(Signal.Get() == nullptr, TEXT("The pointer should be clearable with nullptr."));
				AddErrorIfFalse(ChangeCount == 2, TEXT("Clearing the pointer should broadcast a change message."));
			});

		It("UObject signal stores objects weakly", [this]
			{
				USceneComponent* ObjectA = NewObject<USceneComponent>(GetTransientPackage());
				USceneComponent* ObjectB = NewObject<USceneComponent>(GetTransientPackage());

				TWritableSignal<USceneComponent>::FPtr Signal = Writable(ObjectA);
				AddErrorIfFalse(Signal->Get() == ObjectA, TEXT("The current object should match the initial object."));

				int32 ChangeCount = 0;
				Signal->SubscribeLambda([&ChangeCount]
					{
						++ChangeCount;
					});

				Signal->Set(ObjectB);
				AddErrorIfFalse(Signal->Get() == ObjectB, TEXT("Setting the object should change the current object."));
				AddErrorIfFalse(ChangeCount == 1, TEXT("Setting the object should broadcast a change message."));

				ObjectB->MarkAsGarbage();
				AddErrorIfFalse(Signal->Get() == nullptr, TEXT("A garbage object should not be returned by the signal."));

				ObjectA->MarkAsGarbage();
			});

		It("Const UObject signal stores objects weakly", [this]
			{
				USceneComponent* Object = NewObject<USceneComponent>(GetTransientPackage());

				TWritableSignal<const USceneComponent> Signal(Object);
				AddErrorIfFalse(Signal.Get() == Object, TEXT("The current object should match the initial object."));

				Object->MarkAsGarbage();
				AddErrorIfFalse(Signal.Get() == nullptr, TEXT("A garbage object should not be returned by the signal."));
			});

		It("Interface signal stores interfaces weakly", [this]
			{
				USceneComponent* ObjectA = NewObject<USceneComponent>(GetTransientPackage());
				USceneComponent* ObjectB = NewObject<USceneComponent>(GetTransientPackage());
				IInterface_AssetUserData* InterfaceA = Cast<IInterface_AssetUserData>(ObjectA);
				IInterface_AssetUserData* InterfaceB = Cast<IInterface_AssetUserData>(ObjectB);
				AddErrorIfFalse(InterfaceA != nullptr && InterfaceB != nullptr, TEXT("The test objects should implement the test interface."));

				TWritableSignal<IInterface_AssetUserData>::FPtr Signal = Writable(InterfaceA);
				AddErrorIfFalse(Signal->Get() == InterfaceA, TEXT("The current interface should match the initial interface."));

				int32 ChangeCount = 0;
				Signal->SubscribeLambda([&ChangeCount]
					{
						++ChangeCount;
					});

				Signal->Set(InterfaceB);
				AddErrorIfFalse(Signal->Get() == InterfaceB, TEXT("Setting the interface should change the current interface."));
				AddErrorIfFalse(ChangeCount == 1, TEXT("Setting the interface should broadcast a change message."));

				ObjectB->MarkAsGarbage();
				AddErrorIfFalse(Signal->Get() == nullptr, TEXT("An interface on a garbage object should not be returned by the signal."));

				ObjectA->MarkAsGarbage();
			});

		It("UObject signals can be converted to attributes", [this]
			{
				USceneComponent* ObjectA = NewObject<USceneComponent>(GetTransientPackage());
				USceneComponent* ObjectB = NewObject<USceneComponent>(GetTransientPackage());

				TWritableSignal<USceneComponent>::FPtr Signal = Writable(ObjectA);
				TAttribute<USceneComponent*> Attribute = Signal->ToAttribute();
				TAttribute<USceneComponent*> StrongAttribute = Signal->ToStrongAttribute();
				AddErrorIfFalse(Attribute.Get() == ObjectA, TEXT("The attribute should return the signal's current object."));
				AddErrorIfFalse(StrongAttribute.Get() == ObjectA, TEXT("The strong attribute should return the signal's current object."));

				Signal->Set(ObjectB);
				AddErrorIfFalse(Attribute.Get() == ObjectB, TEXT("The attribute should follow changes to the signal."));
				AddErrorIfFalse(StrongAttribute.Get() == ObjectB, TEXT("The strong attribute should follow changes to the signal."));

				ObjectA->MarkAsGarbage();
				ObjectB->MarkAsGarbage();
			});

		It("ComputedSignal of a UObject tracks its dependencies", [this]
			{
				USceneComponent* ObjectA = NewObject<USceneComponent>(GetTransientPackage());
				USceneComponent* ObjectB = NewObject<USceneComponent>(GetTransientPackage());

				TWritableSignal<bool>::FPtr UseA = Writable(true);
				TComputedSignal<USceneComponent>::FPtr ComputedSignal = ComputedLambda([&UseA, ObjectA, ObjectB]
					{
						return UseA->Get() ? ObjectA : ObjectB;
					});

				AddErrorIfFalse(ComputedSignal->Get() == ObjectA, TEXT("The computed signal should return the computed object."));

				UseA->Set(false);
				AddErrorIfFalse(ComputedSignal->Get() == ObjectB, TEXT("The computed signal should recompute when a dependency changes."));

				ObjectB->MarkAsGarbage();
				AddErrorIfFalse(ComputedSignal->Get() == nullptr, TEXT("The computed signal should not return a garbage object."));

				ObjectA->MarkAsGarbage();
			});

		It("ComputedSignal of a TObjectPtr stores objects weakly", [this]
			{
				TObjectPtr<USceneComponent> Object = NewObject<USceneComponent>(GetTransientPackage());

				TComputedSignal<USceneComponent>::FPtr ComputedSignal = ComputedLambda([&Object]
					{
						return Object;
					});
				AddErrorIfFalse(ComputedSignal->Get() == Object, TEXT("The computed signal should return the computed object."));

				Object->MarkAsGarbage();
				AddErrorIfFalse(ComputedSignal->Get() == nullptr, TEXT("The computed signal should not return a garbage object."));
			});

		It("SlateSignal of a UObject stores its default value weakly", [this]
			{
				USceneComponent* Object = NewObject<USceneComponent>(GetTransientPackage());

				TSlateSignal<USceneComponent, EInvalidateWidgetReason::Paint> SlateSignal(Object);
				AddErrorIfFalse(SlateSignal.Get() == Object, TEXT("An unbound slate signal should return its default object."));

				Object->MarkAsGarbage();
				AddErrorIfFalse(SlateSignal.Get() == nullptr, TEXT("A garbage default object should not be returned by the slate signal."));
			});
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS