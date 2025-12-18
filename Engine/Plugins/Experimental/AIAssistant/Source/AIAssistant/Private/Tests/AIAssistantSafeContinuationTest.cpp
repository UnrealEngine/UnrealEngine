// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantSafeContinuation.h"
#include "Tests/AIAssistantTestFlags.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

class FMoveOnly
{
public:
	FMoveOnly(int32 InValue) : Value(InValue) {}
	FMoveOnly(const FMoveOnly&) = delete;
	FMoveOnly& operator=(const FMoveOnly&) = delete;
	FMoveOnly(FMoveOnly&& Other) noexcept : Value(Other.Value) { Other.Value = 0; }
	FMoveOnly& operator=(FMoveOnly&& Other) noexcept
	{
		if (this != &Other)
		{
			Value = Other.Value;
			Other.Value = 0;
		}
		return *this;
	}
	int32 GetValue() const { return Value; }
private:
	int32 Value;
};

BEGIN_DEFINE_SPEC(
	AIAssistantSafeContinuationSpec, "AI.Assistant", AIAssistantTest::Flags)
END_DEFINE_SPEC(AIAssistantSafeContinuationSpec)

void AIAssistantSafeContinuationSpec::Define()
{
	Describe(TEXT("SafeContinuation"), [this]
		{
			Describe(TEXT("Returns Void"), [this]
				{
					It(TEXT("Runs the predicate when the weak pointer is valid"), [this]
						{
							TSharedPtr<int32> Obj = MakeShared<int32>();
							*Obj = 42;
							TWeakPtr<int32> WeakObj = Obj;

							bool bRan = false;
							int32* ObservedPtr = nullptr;
							int32 ObservedValue = 0;

							auto Cont = SafeContinuation(WeakObj,
								[&](auto SafeObj, int32 Value)
								{
									bRan = true;
									ObservedPtr = SafeObj.Get();
									ObservedValue = Value;
								});

							Cont(27);

							(void)TestTrue(TEXT("Predicate ran"), bRan);
							(void)TestEqual(TEXT("This pointer passed to predicate"), ObservedPtr, Obj.Get());
							(void)TestEqual(TEXT("Argument forwarded"), ObservedValue, 27);
						});

					It(TEXT("Does not run the predicate when the weak pointer is invalid"), [this]
						{
							TSharedPtr<int32> Obj = MakeShared<int32>();
							TWeakPtr<int32> WeakObj = Obj;

							bool bRan = false;

							auto Cont = SafeContinuation(WeakObj,
								[&](auto SafeObj, int32 Value)
								{
									bRan = true;
								});

							Obj.Reset();
							Cont(27);

							(void)TestFalse(TEXT("Predicate did not run"), bRan);
						});
				});

			Describe(TEXT("Returns Value"), [this]
				{
					It(TEXT("Returns the predicate result when the weak pointer is valid"), [this]
						{
							TSharedPtr<int32> Obj = MakeShared<int32>();
							TWeakPtr<int32> WeakObj = Obj;

							bool bRan = false;
							int32* ObservedPtr = nullptr;
							int32 ObservedValue = 0;

							auto Cont = SafeContinuationOr(WeakObj,  [] { return -1; },
								[&](auto SafeObj, int32 Value)
								{
									bRan = true;
									ObservedPtr = SafeObj.Get();
									ObservedValue = Value;
									return Value * 2;
								});

							int32 Result = Cont(27);

							(void)TestTrue(TEXT("Predicate ran"), bRan);
							(void)TestEqual(TEXT("This pointer passed to predicate"), ObservedPtr, Obj.Get());
							(void)TestEqual(TEXT("Argument forwarded"), ObservedValue, 27);
							(void)TestEqual(TEXT("Result is predicate result"), Result, 54);
						});

					It(TEXT("Returns the default value and does not call predicate when the weak pointer is invalid"), [this]
						{
							TSharedPtr<int32> Obj = MakeShared<int32>();
							TWeakPtr<int32> WeakObj = Obj;
							
							bool bRan = false;

							auto Cont = SafeContinuationOr(WeakObj, [] { return -1; },
								[&](auto SafeObj, int32 Value)
								{
									bRan = true;
									return Value * 2;
								});

							Obj.Reset();
							int32 Result = Cont(27);

							(void)TestFalse(TEXT("Predicate did not run"), bRan);
							(void)TestEqual(TEXT("Result is default value"), Result, -1);
						});

					
					It(TEXT("should be indempotent even when called with move-only types"), [this]
						{
							TSharedPtr<int32> Obj = MakeShared<int32>(0);
							TWeakPtr<int32> WeakObj = Obj;

							int32 bRunCount = 0;

							auto Cont = SafeContinuationOr(WeakObj,  [] { return FMoveOnly(-1); },
								[&](auto SafeObj, FMoveOnly Value)
								{
									bRunCount++;
									return FMoveOnly(Value.GetValue() * 2);
								});


							FMoveOnly GoodResult = Cont(FMoveOnly(27));
							Obj.Reset();
							FMoveOnly BadResult = Cont(100);

							(void)TestEqual(TEXT("Predicate run count"), bRunCount, 1);
							(void)TestEqual(
								TEXT("GoodResult is predicate result"), GoodResult.GetValue(), 54);
							(void)TestEqual(
								TEXT("BadResult is factory-constructed default value"),
								BadResult.GetValue(), -1);
						});
				});
		});
}

#endif