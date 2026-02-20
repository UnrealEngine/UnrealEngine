// Copyright Epic Games, Inc. All Rights Reserved.

#include "Async/Future.h"
#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

#include "UntilFutureCommand.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(
	FUnitFutureCommandSpec,
	"AI.ToolsetRegistry.UntilFutureCommand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FUnitFutureCommandSpec)

void FUnitFutureCommandSpec::Define()
{
	using namespace UE::ToolsetRegistry::Internal;

	Describe(TEXT("FUntilFutureCommand"), [this]()
	{
		It(TEXT("should complete when a future completes"), [this]()
		{
			TSharedPtr<FString> ExpectedResult = MakeShared<FString>(TEXT("yo"));
			auto Promise = MakeShared<TPromise<FString>>();

			AddCommand(
				new FDelayedFunctionLatentCommand(
					[Promise, ExpectedResult]() -> void
					{
						Promise->SetValue(*ExpectedResult);
					},
					0.1f /* wait 100ms */));
			AddCommand(
				FUntilFutureCommand<FString>::Create(
					Promise->GetFuture(),
					[this, ExpectedResult](FString&& Result) -> void
					{
						TestEqual(TEXT("result"), Result, *ExpectedResult);
					}));
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS