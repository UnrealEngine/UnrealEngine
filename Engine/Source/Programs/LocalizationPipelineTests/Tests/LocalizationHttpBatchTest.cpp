// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationHttpBatch.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
	/** Answers requests to a few fake URLs from the HTTP module's own mock responses, so nothing leaves the machine. A
	 * mocked request never starts, and its completion is delivered while it is being sent, which is the path a request
	 * that cannot start takes too. */
	class FScopedMockResponses
	{
	public:
		FScopedMockResponses()
		{
			FHttpModule::Get();
			MockResponses = IConsoleManager::Get().FindConsoleVariable(TEXT("http.UrlPatternsToMockResponse"));
			REQUIRE(MockResponses != nullptr);
			PreviousValue = MockResponses->GetString();
			MockResponses->Set(TEXT("localization-test.invalid/ok->200 localization-test.invalid/refused->401 localization-test.invalid/broken->500 ")
				TEXT("localization-test.invalid/busy->429"), ECVF_SetByCode);
		}

		~FScopedMockResponses()
		{
			MockResponses->Set(*PreviousValue, ECVF_SetByCode);
		}

	private:
		IConsoleVariable* MockResponses = nullptr;
		FString PreviousValue;
	};

	FHttpBatch::FRequestFactory MakeFactory(const TCHAR* Path, int32& OutNumBuilt)
	{
		return [Path, &OutNumBuilt]()
		{
			++OutNumBuilt;
			const FHttpRequestRef Request = FHttpModule::Get().CreateRequest();
			Request->SetURL(FString::Printf(TEXT("https://localization-test.invalid/%s"), Path));
			Request->SetVerb(TEXT("GET"));
			return Request;
		};
	}
}

TEST_CASE("System::Localization::Pipeline::HttpBatch::Run", "[LocalizationPipeline]")
{
	const FScopedMockResponses MockResponses;

	SECTION("Each request completes exactly once, even when its completion arrives while it is being sent")
	{
		int32 NumBuilt = 0;
		int32 NumCompleted = 0;
		int32 LastResponseCode = 0;

		FHttpBatch Batch;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Batch.Add(MakeFactory(TEXT("ok"), NumBuilt), [&NumCompleted, &LastResponseCode](FHttpRequestPtr, FHttpResponsePtr Response, bool)
			{
				++NumCompleted;
				LastResponseCode = Response.IsValid() ? Response->GetResponseCode() : 0;
			});
		}

		CHECK(Batch.Run());
		CHECK(NumBuilt == 3);
		CHECK(NumCompleted == 3);
		CHECK(LastResponseCode == 200);
	}

	// A mocked request completes while it is being sent, so these cannot see how many are in flight at once: they check
	// that a batch larger than that limit still sends everything, and a short timeout makes a slot that is never freed
	// fail the test rather than hang it.
	SECTION("A batch larger than what is kept in flight at once still sends and completes every request")
	{
		int32 NumBuilt = 0;
		int32 NumCompleted = 0;

		FHttpBatch Batch;
		for (int32 Index = 0; Index < 50; ++Index)
		{
			Batch.Add(MakeFactory(TEXT("ok"), NumBuilt), [&NumCompleted](FHttpRequestPtr, FHttpResponsePtr, bool) { ++NumCompleted; });
		}

		CHECK(Batch.Run(/*TimeoutSeconds*/30.0));
		CHECK(NumBuilt == 50);
		CHECK(NumCompleted == 50);
	}

	SECTION("Retries share the slots with requests never sent, and every request still gets all its attempts")
	{
		int32 NumBuilt = 0;
		int32 NumCompleted = 0;

		FHttpBatch Batch;
		Batch.SetRenewAuthorization([]() {});
		for (int32 Index = 0; Index < 20; ++Index)
		{
			Batch.Add(MakeFactory(TEXT("refused"), NumBuilt), [&NumCompleted](FHttpRequestPtr, FHttpResponsePtr, bool) { ++NumCompleted; });
		}

		CHECK(Batch.Run(/*TimeoutSeconds*/30.0));
		CHECK(NumBuilt == 20 * FHttpBatch::MaxAttempts);
		CHECK(NumCompleted == 20);
	}

	SECTION("A refused request is sent again once the authorization is renewed, up to the attempt limit")
	{
		int32 NumBuilt = 0;
		int32 NumCompleted = 0;
		int32 NumRenewals = 0;

		FHttpBatch Batch;
		Batch.SetRenewAuthorization([&NumRenewals]() { ++NumRenewals; });
		Batch.Add(MakeFactory(TEXT("refused"), NumBuilt), [&NumCompleted](FHttpRequestPtr, FHttpResponsePtr, bool) { ++NumCompleted; });

		CHECK(Batch.Run());
		CHECK(NumBuilt == FHttpBatch::MaxAttempts);
		CHECK(NumRenewals == FHttpBatch::MaxAttempts - 1);
		CHECK(NumCompleted == 1);
	}

	SECTION("Without a way to renew the authorization, a refused request is not sent again")
	{
		int32 NumBuilt = 0;
		int32 NumCompleted = 0;

		FHttpBatch Batch;
		Batch.Add(MakeFactory(TEXT("refused"), NumBuilt), [&NumCompleted](FHttpRequestPtr, FHttpResponsePtr, bool) { ++NumCompleted; });

		CHECK(Batch.Run());
		CHECK(NumBuilt == 1);
		CHECK(NumCompleted == 1);
	}

	SECTION("A status that is an answer, 429 included, is final, as in UAT's client")
	{
		int32 NumBuilt = 0;
		int32 NumCompleted = 0;

		FHttpBatch Batch;
		Batch.Add(MakeFactory(TEXT("busy"), NumBuilt), [&NumCompleted](FHttpRequestPtr, FHttpResponsePtr, bool) { ++NumCompleted; });

		CHECK(Batch.Run());
		CHECK(NumBuilt == 1);
		CHECK(NumCompleted == 1);
	}

	SECTION("A cancelled batch stops waiting, and its outstanding completions are never called")
	{
		int32 NumBuilt = 0;
		int32 NumCompleted = 0;

		// A request refused and renewed each time stays outstanding, so the batch is still waiting when it is cancelled
		FHttpBatch Batch;
		Batch.SetShouldCancel([]() { return true; });
		Batch.SetRenewAuthorization([]() {});
		Batch.Add(MakeFactory(TEXT("refused"), NumBuilt), [&NumCompleted](FHttpRequestPtr, FHttpResponsePtr, bool) { ++NumCompleted; });

		const double StartTime = FPlatformTime::Seconds();
		CHECK_FALSE(Batch.Run());
		CHECK(FPlatformTime::Seconds() - StartTime < 10.0);
		CHECK(NumBuilt < FHttpBatch::MaxAttempts);
		CHECK(NumCompleted == 0);
	}

	SECTION("A request that may have been acted on is not sent again when the server fails")
	{
		int32 NumBuilt = 0;
		int32 NumCompleted = 0;
		int32 ResponseCode = 0;

		FHttpBatch Batch;
		Batch.Add(MakeFactory(TEXT("broken"), NumBuilt), [&NumCompleted, &ResponseCode](FHttpRequestPtr, FHttpResponsePtr Response, bool)
		{
			++NumCompleted;
			ResponseCode = Response.IsValid() ? Response->GetResponseCode() : 0;
		}, FHttpBatch::ERetryPolicy::OnlyIfRefused);

		CHECK(Batch.Run());
		CHECK(NumBuilt == 1);
		CHECK(NumCompleted == 1);
		CHECK(ResponseCode == 500);
	}
}

}
