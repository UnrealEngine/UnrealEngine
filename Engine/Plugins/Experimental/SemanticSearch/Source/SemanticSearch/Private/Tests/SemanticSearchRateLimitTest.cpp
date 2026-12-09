// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/TaskGraphInterfaces.h"
#include "DerivedDataRequestOwner.h"
#include "EmbeddingProviders/SemanticHttpUtils.h"
#include "HAL/IConsoleManager.h"
#include "HttpModule.h"
#include "HttpRequestAdapter.h"
#include "ISemanticSearchModule.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeExit.h"
#include "SemanticSearchModule.h"

namespace UE::SemanticSearch::Private
{

/** Counts sends, and completes a send right away without a response, so nothing waits on a request this test starts. */
class FRateLimitTestHttpRequest : public FHttpRequestAdapterBase
{
public:
	FRateLimitTestHttpRequest()
		: FHttpRequestAdapterBase(FHttpModule::Get().CreateRequest())
	{
	}

	virtual bool ProcessRequest() override
	{
		++StartCount;
		OnProcessRequestComplete().ExecuteIfBound(AsShared(), nullptr, false);
		return true;
	}

	virtual void CancelRequest() override
	{
	}

	int32 StartCount = 0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSemanticSearchRateLimitTest,
	"System.SemanticSearch.RateLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSemanticSearchRateLimitTest::RunTest(const FString& Parameters)
{
	IConsoleManager& ConsoleManager = IConsoleManager::Get();
	IConsoleVariable* Enabled = ConsoleManager.FindConsoleVariable(TEXT("SemanticSearch.Enabled"));
	IConsoleVariable* Simulate = ConsoleManager.FindConsoleVariable(TEXT("SemanticSearch.Debug.SimulateRateLimitSeconds"));
	if (!TestNotNull(TEXT("Feature CVar is registered"), Enabled)
		|| !TestNotNull(TEXT("Simulation CVar is registered"), Simulate))
	{
		return false;
	}

	const int32 OriginalEnabled = Enabled->GetInt();
	const float OriginalSimulate = Simulate->GetFloat();
	ON_SCOPE_EXIT
	{
		Simulate->Set(OriginalSimulate, ECVF_SetByConsole);
		Enabled->Set(OriginalEnabled, ECVF_SetByConsole);
		ConsoleManager.CallAllConsoleVariableSinks();
		FSemanticSearchModule::ResetRateLimitForTesting();
	};
	Enabled->Set(1, ECVF_SetByConsole);
	ConsoleManager.CallAllConsoleVariableSinks();
	AddExpectedMessagePlain(TEXT("rate limiting requests"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

	TestEqual(TEXT("Retry-After in seconds"), ParseRetryAfterSeconds(TEXT("45")), 45.0);
	TestEqual(TEXT("A missing Retry-After waits a minute"), ParseRetryAfterSeconds(FString()), 60.0);
	const FString InTwoMinutes = (FDateTime::UtcNow() + FTimespan::FromSeconds(120.0)).ToHttpDate();
	TestTrue(TEXT("Retry-After as an HTTP date"), FMath::IsNearlyEqual(ParseRetryAfterSeconds(InTwoMinutes), 120.0, 5.0));

	FSemanticSearchModule::ResetRateLimitForTesting();
	int32 RateLimitedBroadcasts = 0;
	const FDelegateHandle RateLimitedHandle = ISemanticSearchModule::OnRateLimited().AddLambda([&RateLimitedBroadcasts]()
	{
		++RateLimitedBroadcasts;
	});
	ON_SCOPE_EXIT
	{
		ISemanticSearchModule::OnRateLimited().Remove(RateLimitedHandle);
	};
	auto FlushGameThreadTasks = []()
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	};

	auto ParseBody = [](const TSharedRef<FJsonObject>& Json, FEmbeddingResponse& Response)
	{
	};
	TArray<FEmbeddingResponse> Responses;
	auto OnComplete = [&Responses](FEmbeddingResponse&& Response)
	{
		Responses.Add(MoveTemp(Response));
	};

	// The simulated limit answers every request, interactive or not, without sending it.
	Simulate->Set(30.0f, ECVF_SetByConsole);
	const TSharedRef<FThrottledRequestQueue> Queue = MakeShared<FThrottledRequestQueue>();
	const TSharedRef<FRateLimitTestHttpRequest> SimulatedInteractiveHttp = MakeShared<FRateLimitTestHttpRequest>();
	const TSharedRef<FRateLimitTestHttpRequest> SimulatedIndexingHttp = MakeShared<FRateLimitTestHttpRequest>();
	DerivedData::FRequestOwner IndexingOwner(DerivedData::EPriority::Normal);
	DispatchHttpJsonRequest<FEmbeddingResponse>(SimulatedInteractiveHttp, Queue, nullptr, CopyTemp(OnComplete), CopyTemp(ParseBody));
	DispatchHttpJsonRequest<FEmbeddingResponse>(SimulatedIndexingHttp, Queue, &IndexingOwner, CopyTemp(OnComplete), CopyTemp(ParseBody));
	FlushGameThreadTasks();

	if (TestEqual(TEXT("Simulated rate limit completes both requests"), Responses.Num(), 2))
	{
		for (const FEmbeddingResponse& Response : Responses)
		{
			TestTrue(TEXT("Response is marked rate limited"), Response.bRateLimited);
			TestTrue(TEXT("Response explains the rate limit"), Response.ErrorMessage.Contains(TEXT("rate limiting")));
			TestTrue(TEXT("A rate limit doesn't fail the asset"), Response.FailureReason == EAssetIndexFailureReason::None);
		}
	}
	TestEqual(TEXT("Simulated requests aren't sent"), SimulatedInteractiveHttp->StartCount + SimulatedIndexingHttp->StartCount, 0);
	TestTrue(TEXT("The limit lasts for the Retry-After"), ISemanticSearchModule::GetRateLimitRemainingSeconds() > 25.0);
	TestEqual(TEXT("Only the request that starts a limit announces it"), RateLimitedBroadcasts, 1);

	// With the limit recorded, interactive requests fail without being sent, and indexing requests aren't rejected.
	Simulate->Set(0.0f, ECVF_SetByConsole);
	Responses.Reset();
	const TSharedRef<FRateLimitTestHttpRequest> InteractiveHttp = MakeShared<FRateLimitTestHttpRequest>();
	DispatchHttpJsonRequest<FEmbeddingResponse>(InteractiveHttp, Queue, nullptr, CopyTemp(OnComplete), CopyTemp(ParseBody));
	if (TestEqual(TEXT("Interactive request completes right away"), Responses.Num(), 1))
	{
		TestTrue(TEXT("Interactive request is rate limited"), Responses[0].bRateLimited);
	}
	TestEqual(TEXT("Interactive request isn't sent while limited"), InteractiveHttp->StartCount, 0);

	Responses.Reset();
	const TSharedRef<FThrottledRequestQueue> FullQueue = MakeShared<FThrottledRequestQueue>();
	FullQueue->MaxConcurrent = 0;
	const TSharedRef<FRateLimitTestHttpRequest> IndexingHttp = MakeShared<FRateLimitTestHttpRequest>();
	DispatchHttpJsonRequest<FEmbeddingResponse>(IndexingHttp, FullQueue, &IndexingOwner, CopyTemp(OnComplete), CopyTemp(ParseBody));
	TestEqual(TEXT("Indexing request waits for the service instead of failing"), Responses.Num(), 0);
	FullQueue->CancelPending();
	IndexingOwner.Wait();
	if (TestEqual(TEXT("Canceling the queued indexing request completes it"), Responses.Num(), 1))
	{
		TestFalse(TEXT("Queued indexing request wasn't rate limited"), Responses[0].bRateLimited);
	}

	// A queue that adapts to rate limits halves once per burst of rejections, recovers one request at a time once the
	// service is quiet, and never drops below one request or rises above where it started.
	{
		auto Complete = [](FThrottledRequestQueue& Queue, EThrottledRequestOutcome Outcome)
		{
			++Queue.InFlightCount;
			Queue.OnRequestComplete(0, Outcome);
		};

		FThrottledRequestQueue Fixed;
		Fixed.MaxConcurrent = 8;
		Complete(Fixed, EThrottledRequestOutcome::RateLimited);
		TestEqual(TEXT("A queue that doesn't adapt keeps its limit"), Fixed.MaxConcurrent, 8);

		FThrottledRequestQueue Adaptive;
		Adaptive.MaxConcurrent = 8;
		Adaptive.AdaptToRateLimits();
		Adaptive.MinSecondsBetweenDecreases = 1000.0;
		Adaptive.QuietSecondsBeforeIncrease = 0.0;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Complete(Adaptive, EThrottledRequestOutcome::RateLimited);
		}
		TestEqual(TEXT("A burst of rejections halves the limit once"), Adaptive.MaxConcurrent, 4);

		Complete(Adaptive, EThrottledRequestOutcome::NotAnswered);
		TestEqual(TEXT("A request the service didn't answer doesn't raise the limit"), Adaptive.MaxConcurrent, 4);
		for (int32 Index = 0; Index < 6; ++Index)
		{
			Complete(Adaptive, EThrottledRequestOutcome::Answered);
		}
		TestEqual(TEXT("Answers raise the limit back to where it started, and no further"), Adaptive.MaxConcurrent, 8);

		Adaptive.MinSecondsBetweenDecreases = 0.0;
		for (int32 Index = 0; Index < 5; ++Index)
		{
			Complete(Adaptive, EThrottledRequestOutcome::RateLimited);
		}
		TestEqual(TEXT("Rejections spaced apart keep halving, down to one request"), Adaptive.MaxConcurrent, 1);

		Adaptive.QuietSecondsBeforeIncrease = 1000.0;
		Complete(Adaptive, EThrottledRequestOutcome::Answered);
		TestEqual(TEXT("The limit stays down until the service has been quiet for a while"), Adaptive.MaxConcurrent, 1);
		TestEqual(TEXT("Completions release their slots"), Adaptive.InFlightCount, 0);
	}

	// A limit that starts after the last one lifted is announced again.
	FSemanticSearchModule::ResetRateLimitForTesting();
	TestEqual(TEXT("A lifted limit leaves no wait"), ISemanticSearchModule::GetRateLimitRemainingSeconds(), 0.0);
	FSemanticSearchModule::NoteRateLimited(30.0);
	FSemanticSearchModule::NoteRateLimited(45.0);
	FlushGameThreadTasks();
	TestEqual(TEXT("A new limit is announced once"), RateLimitedBroadcasts, 2);
	TestTrue(TEXT("A later rejection extends the limit"), ISemanticSearchModule::GetRateLimitRemainingSeconds() > 40.0);

	return true;
}

}

#endif // WITH_DEV_AUTOMATION_TESTS
