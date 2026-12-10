// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

/**
 * The loader keeps the progress delegate of a context for as long as its requests are in flight. A context destroyed before they are done,
 * as when its container is removed, must not be reached by the callbacks that follow.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingContextDestroyedWhileLoadingTest, TEST_NAME_ROOT ".StreamingContext.DestroyedWhileLoading", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingContextDestroyedWhileLoadingTest::RunTest(const FString& Parameters)
{
	// The loader may warn about the missing package.
	AddExpectedMessagePlain(TEXT("EntityStreamingTestMissingPackage"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	TArray<FEntityStreamingContext::FAsyncLoadRequest> Requests;
	// A new name on every run: the loader warns only once per missing package name.
	Requests.Add({ .PackageToLoad = FName(*(TEXT("/Engine/EntityStreamingTestMissingPackage_") + FGuid::NewGuid().ToString())) });

	// The serialized delegate can be invoked from the loading thread.
	std::atomic<int32> NumSerialized = 0;
	std::atomic<int32> NumCompleted = 0;

	// The loader does not look at the request while it is suspended: the request is in flight when the context is destroyed.
	SuspendAsyncLoading();

	{
		FEntityStreamingContext Context(Requests, TEXT("FEntityStreamingContextDestroyedWhileLoadingTest"));
		Context.AsyncLoad(
			FEntityStreamingContext::FAsyncLoadCompletionDelegate().SetDelegate(FEntityStreamingContext::FAsyncLoadCompletionDelegate::DelegateType::CreateLambda(
				[&NumCompleted](FEntityStreamingContext::EResult Result)
				{
					NumCompleted++;
				})),
			FEntityStreamingContext::FAsyncLoadSerializedDelegate().SetDelegate(FEntityStreamingContext::FAsyncLoadSerializedDelegate::DelegateType::CreateLambda(
				[&NumSerialized](FEntityStreamingContext::EResult Result)
				{
					NumSerialized++;
				})));
	}

	ResumeAsyncLoading();

	// The loader reports the failure of the request to the progress delegate it kept.
	FlushAsyncLoading();
	FTSTicker::GetCoreTicker().Tick(0.0f);

	TestEqual(TEXT("Serialized delegate calls"), NumSerialized.load(), 0);
	TestEqual(TEXT("Completion delegate calls"), NumCompleted.load(), 0);

	return true;
}

} // namespace EntityStreamingTests

#endif // WITH_DEV_AUTOMATION_TESTS
