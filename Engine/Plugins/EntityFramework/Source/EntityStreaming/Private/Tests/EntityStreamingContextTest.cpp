// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Streaming/EntityStreamingContext.h"

#include "Containers/Ticker.h"
#include "UObject/UObjectGlobals.h"

#define TEST_NAME_ROOT "System.Engine.EntityStreaming"

namespace EntityStreamingTests
{

/** A context whose only package is missing must still report serialization and completion, with EResult::Failed. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingContextFailedLoadCompletesTest, TEST_NAME_ROOT ".StreamingContext.FailedLoadCompletes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingContextFailedLoadCompletesTest::RunTest(const FString& Parameters)
{
	AddExpectedErrorPlain(TEXT("failed to load"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("EntityStreamingTestMissingPackage"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

	TArray<FEntityStreamingContext::FAsyncLoadRequest> Requests;
	// A new name on every run: the loader warns only once per missing package name.
	Requests.Add({ .PackageToLoad = FName(*(TEXT("/Engine/EntityStreamingTestMissingPackage_") + FGuid::NewGuid().ToString())) });

	int32 NumSerialized = 0;
	int32 NumCompleted = 0;
	FEntityStreamingContext::EResult SerializedResult = FEntityStreamingContext::EResult::Succeeded;
	FEntityStreamingContext::EResult CompletedResult = FEntityStreamingContext::EResult::Succeeded;

	FEntityStreamingContext Context(Requests, TEXT("FEntityStreamingContextFailedLoadCompletesTest"));
	Context.AsyncLoad(
		FEntityStreamingContext::FAsyncLoadCompletionDelegate().SetDelegate(FEntityStreamingContext::FAsyncLoadCompletionDelegate::DelegateType::CreateLambda(
			[&NumCompleted, &CompletedResult](FEntityStreamingContext::EResult Result)
			{
				NumCompleted++;
				CompletedResult = Result;
			})),
		FEntityStreamingContext::FAsyncLoadSerializedDelegate().SetDelegate(FEntityStreamingContext::FAsyncLoadSerializedDelegate::DelegateType::CreateLambda(
			[&NumSerialized, &SerializedResult](FEntityStreamingContext::EResult Result)
			{
				NumSerialized++;
				SerializedResult = Result;
			})));

	FlushAsyncLoading();

	// The completion is deferred to the core ticker when the failure is reported off the game thread.
	FTSTicker::GetCoreTicker().Tick(0.0f);

	TestEqual(TEXT("Serialized delegate calls"), NumSerialized, 1);
	TestEqual(TEXT("Completion delegate calls"), NumCompleted, 1);
	TestTrue(TEXT("Serialized result is Failed"), SerializedResult == FEntityStreamingContext::EResult::Failed);
	TestTrue(TEXT("Completion result is Failed"), CompletedResult == FEntityStreamingContext::EResult::Failed);

	return true;
}

} // namespace EntityStreamingTests

#endif // WITH_DEV_AUTOMATION_TESTS
