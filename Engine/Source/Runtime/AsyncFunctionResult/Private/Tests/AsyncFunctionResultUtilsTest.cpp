// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Containers/Ticker.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(
	FAsyncFunctionResultUtilsSpec,
	"System.AsyncFunctionResult.Utils",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FAsyncFunctionResultUtilsSpec)

void FAsyncFunctionResultUtilsSpec::Define()
{
	Describe(TEXT("MakeErrorResult"), [this]()
		{
			It(TEXT("returns a result that has already failed with the error."), [this]()
				{
					UAsyncFunctionResultString* Result =
						UE::AsyncFunctionResult::MakeErrorResult<UAsyncFunctionResultString>(TEXT("Tool: bad argument."));
					TestTrue(TEXT("IsComplete"), Result->bIsComplete);
					TestEqual(TEXT("Error"), Result->Error, FString(TEXT("Tool: bad argument.")));
				});
		});

	Describe(TEXT("RunOnNextTick"), [this]()
		{
			It(TEXT("runs the function on the next core tick, not before, and lets it complete the result."), [this]()
				{
					bool bRan = false;
					UAsyncFunctionResultString* Result = UE::AsyncFunctionResult::RunOnNextTick<UAsyncFunctionResultString>(
						[&bRan](const TStrongObjectPtr<UAsyncFunctionResultString>& PendingResult)
						{
							bRan = true;
							PendingResult->SetValue(TEXT("Done"));
						});
					TStrongObjectPtr<UAsyncFunctionResultString> StrongResult(Result);
					TestFalse(TEXT("NotRunYet"), bRan);
					TestFalse(TEXT("PendingAfterCall"), Result->bIsComplete);

					FTSTicker::GetCoreTicker().Tick(0.0f);

					TestTrue(TEXT("Ran"), bRan);
					TestTrue(TEXT("IsComplete"), Result->bIsComplete);
					TestEqual(TEXT("Value"), Result->Value, FString(TEXT("Done")));
				});

			It(TEXT("keeps the result alive while the function holds it."), [this]()
				{
					TStrongObjectPtr<UAsyncFunctionResultVoid> Held;
					const TWeakObjectPtr<UAsyncFunctionResultVoid> Started = UE::AsyncFunctionResult::RunOnNextTick<UAsyncFunctionResultVoid>(
						[&Held](const TStrongObjectPtr<UAsyncFunctionResultVoid>& PendingResult)
						{
							Held = PendingResult;
						});
					FTSTicker::GetCoreTicker().Tick(0.0f);
					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

					if (TestTrue(TEXT("StillValid"), Started.IsValid() && Held.Get() == Started.Get()))
					{
						TestTrue(TEXT("Completes later"), Held->SetCompleted());
					}
				});
		});

	Describe(TEXT("FormatFailure"), [this]()
		{
			It(TEXT("gives the reason after the function name."), [this]()
				{
					TestEqual(TEXT("Reason"),
						UE::AsyncFunctionResult::FormatFailure(TEXT("Tool"), TEXT("no such file")),
						FString(TEXT("Tool: no such file")));
				});

			It(TEXT("gives the whole reason when it is a view into a longer string."), [this]()
				{
					const FStringView Reason = FStringView(TEXT("no such file; trailing text")).Left(12);
					TestEqual(TEXT("ViewReason"),
						UE::AsyncFunctionResult::FormatFailure(TEXT("Tool"), Reason),
						FString(TEXT("Tool: no such file")));
				});

			It(TEXT("points at the log when there is no reason."), [this]()
				{
					TestEqual(TEXT("NoReason"),
						UE::AsyncFunctionResult::FormatFailure(TEXT("Tool")),
						FString(TEXT("Tool: the operation failed; see the log for details.")));
					TestEqual(TEXT("EmptyReason"),
						UE::AsyncFunctionResult::FormatFailure(TEXT("Tool"), FString()),
						FString(TEXT("Tool: the operation failed; see the log for details.")));
				});
		});

	Describe(TEXT("FormatCanceled"), [this]()
		{
			It(TEXT("says the operation was canceled."), [this]()
				{
					TestEqual(TEXT("Canceled"),
						UE::AsyncFunctionResult::FormatCanceled(TEXT("Tool")),
						FString(TEXT("Tool: the operation was canceled.")));
				});
		});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
