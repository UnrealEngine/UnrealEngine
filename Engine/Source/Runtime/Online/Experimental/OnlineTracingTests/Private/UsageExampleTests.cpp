// Copyright Epic Games, Inc. All Rights Reserved.

#include "Async/Async.h"
#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformProcess.h"
#include "Online/Trace/OnlineTracing.h"
#include "Online/Trace/TraceProvider.h"
#include "SpanTestUtils.h"
#include "TestHarness.h"
#include "Templates/Tuple.h"
#include "Templates/UnrealTemplate.h"

// Usage examples 1 to 4 from the OnlineTracing design page, written against the API as a game module would write
// them. They run with no provider installed, so they record nothing. HTTP and task types are replaced by small local
// stand-ins.

// Example 1: declare a scope and keys.
UE_ONLINE_TRACE_DECLARE_SCOPE_EXTERN(ONLINETRACINGTESTS_API, ProfileTrace);
UE_ONLINE_TRACE_DECLARE_SCOPE_EXTERN(ONLINETRACINGTESTS_API, ReplayTrace);

namespace UE::MyGame::ProfileAttributes
{
	UE_ONLINE_TRACE_DECLARE_ATTRIBUTE(HttpStatus, Int64, "http.response.status_code", None);
	UE_ONLINE_TRACE_DECLARE_ATTRIBUTE(ItemCount, Int64, "fn.profile.item_count", None);
}

UE_ONLINE_TRACE_DEFINE_SCOPE(ProfileTrace, "Profile");
UE_ONLINE_TRACE_DEFINE_SCOPE(ReplayTrace, "Replay");

namespace UE::MyGame
{

namespace
{
	/** Stands in for IHttpRequest. */
	class FExampleHttpRequest
	{
	public:
		void SetHeader(const FString& HeaderName, const FString& HeaderValue)
		{
			Headers.Emplace(HeaderName, HeaderValue);
		}

		const FString* FindHeader(const TCHAR* HeaderName) const
		{
			const TPair<FString, FString>* const Header = Headers.FindByPredicate([HeaderName](const TPair<FString, FString>& Candidate)
			{
				return Candidate.Key.Equals(HeaderName, ESearchCase::CaseSensitive);
			});
			return Header ? &Header->Value : nullptr;
		}

	private:
		TArray<TPair<FString, FString>> Headers;
	};

	/** Stands in for IHttpResponse. */
	struct FExampleHttpResponse
	{
		int32 ResponseCode = 0;

		int32 GetResponseCode() const
		{
			return ResponseCode;
		}
	};

	bool IsOk(const int32 Status)
	{
		return Status >= 200 && Status < 300;
	}

	struct FProfileDelta
	{
		TArray<int32> Items;
	};

	// Example 2: trace synchronous work.
	class FProfileCache
	{
	public:
		void ApplyDelta(const FProfileDelta& Delta)
		{
			UE_ONLINE_TRACE_SCOPED_SPAN(Span, ProfileTrace, "Profile.ApplyDelta");
			UE_ONLINE_TRACE_SET_ATTR(Span, UE::MyGame::ProfileAttributes::ItemCount, Delta.Items.Num());
			ApplyItems(Delta);
		}

		int32 NumApplied = 0;
		UE::Online::Trace::FSpanContext ContextDuringApply;

	private:
		void ApplyItems(const FProfileDelta& Delta)
		{
			NumApplied += Delta.Items.Num();
			ContextDuringApply = UE::Online::Trace::GetCurrentSpanContext();
		}
	};

	// Example 3: trace an async request; the owner holds the span.
	class FProfileFetch
	{
		UE::Online::Trace::FOwnedSpan Span;

	public:
		void Start(FExampleHttpRequest& Request)
		{
			using namespace UE::Online::Trace;
			Span = UE_ONLINE_TRACE_START_SPAN(ProfileTrace, "Profile.Fetch", { .Kind = ESpanKind::Client });
			InjectTraceparent(Request, Span.GetContext());
		}

		void OnComplete(const FExampleHttpResponse* Response, const bool bProcessed)
		{
			const int32 Status = Response ? Response->GetResponseCode() : 0;
			UE_ONLINE_TRACE_SET_ATTR(Span, UE::MyGame::ProfileAttributes::HttpStatus, Status);
			if (bProcessed && IsOk(Status))
			{
				UE_ONLINE_TRACE_SET_OK(Span);
			}
			else
			{
				UE_ONLINE_TRACE_SET_ERROR(Span, bProcessed ? "http.error_status" : "http.no_response");
			}
			Span.End();
		}

		const UE::Online::Trace::FSpanContext& GetContext() const
		{
			return Span.GetContext();
		}
	};

	struct FReplayChunk
	{
		int32 Size = 0;
	};

	// Example 4: hand work to another thread. A dedicated thread stands in for UE::Tasks::Launch.
	class FReplayIndexer
	{
	public:
		TFuture<UE::Online::Trace::FSpanContext> Rebuild(TArray<FReplayChunk>&& Chunks)
		{
			UE_ONLINE_TRACE_SCOPED_SPAN(Span, ReplayTrace, "Replay.Rebuild");
			return Async(EAsyncExecution::Thread, [Parent = Span.GetContext(), Chunks = MoveTemp(Chunks)]()
			{
				UE_ONLINE_TRACE_ACTIVATE(Parent);
				UE_ONLINE_TRACE_SPAN(ReplayTrace, "Replay.Index");
				return IndexReplayChunks(Chunks);
			});
		}

	private:
		static UE::Online::Trace::FSpanContext IndexReplayChunks(const TArray<FReplayChunk>& Chunks)
		{
			return UE::Online::Trace::GetCurrentSpanContext();
		}
	};
}

TEST_CASE("Usage - example 1: a declared scope and keys", "[OnlineTracing][Usage]")
{
	CHECK(ProfileTrace.GetName().Equals(ANSITEXTVIEW("Profile"), ESearchCase::CaseSensitive));
	CHECK_FALSE(ProfileTrace.IsEnabled());
	CHECK(ProfileAttributes::HttpStatus.GetName().Equals(ANSITEXTVIEW("http.response.status_code"), ESearchCase::CaseSensitive));
	CHECK(ProfileAttributes::ItemCount.GetType() == UE::Online::Trace::EAttributeType::Int64);
	CHECK(ProfileAttributes::ItemCount.GetSensitivity() == UE::Online::Trace::EAttributeSensitivity::None);
}

TEST_CASE("Usage - example 2: a scoped span around synchronous work", "[OnlineTracing][Usage]")
{
	using namespace UE::Online::Trace;
	REQUIRE(GetTraceProvider() == nullptr);

	FProfileCache Cache;
	Cache.ApplyDelta(FProfileDelta{ { 1, 2, 3 } });
	CHECK(Cache.NumApplied == 3);
	CHECK_FALSE(Cache.ContextDuringApply.IsValid());

	const FSpanContext Caller = TestUtils::MakeContext(1, ETraceFlags::Sampled);
	const FSpanActivation Activation(Caller);
	Cache.ApplyDelta(FProfileDelta{ { 4 } });
	CHECK(TestUtils::IsSameContext(Cache.ContextDuringApply, Caller));
}

TEST_CASE("Usage - example 3: an owned span across an async request", "[OnlineTracing][Usage]")
{
	using namespace UE::Online::Trace;
	REQUIRE(GetTraceProvider() == nullptr);

	SECTION("With nothing current, the request carries no traceparent.")
	{
		FExampleHttpRequest Request;
		FProfileFetch Fetch;
		Fetch.Start(Request);
		CHECK(Request.FindHeader(TEXT("traceparent")) == nullptr);
		const FExampleHttpResponse Response{ 200 };
		Fetch.OnComplete(&Response, true);
	}

	SECTION("Under a caller's span, the request continues its trace.")
	{
		const FSpanContext Caller = TestUtils::MakeContext(2, ETraceFlags::Sampled);
		const FSpanActivation Activation(Caller);
		FExampleHttpRequest Request;
		FProfileFetch Fetch;
		Fetch.Start(Request);
		CHECK(TestUtils::IsSameContext(Fetch.GetContext(), Caller));

		const FString* const Traceparent = Request.FindHeader(TEXT("traceparent"));
		REQUIRE(Traceparent != nullptr);
		CHECK(TestUtils::IsSameContext(ParseTraceparent(*Traceparent, EPeerTrust::Trusted), FSpanContext(Caller.GetTraceId(), Caller.GetSpanId(), ETraceFlags::Sampled, ESpanContextOrigin::TrustedRemote)));

		Fetch.OnComplete(nullptr, false);
	}
}

TEST_CASE("Usage - example 4: a captured context activated on a worker thread", "[OnlineTracing][Usage]")
{
	using namespace UE::Online::Trace;
	REQUIRE(GetTraceProvider() == nullptr);

	// Without threads Async would run the work right here, where the caller's context is already current.
	if (!FPlatformProcess::SupportsMultithreading())
	{
		SKIP("This platform runs no other threads.");
	}
	const FSpanContext Caller = TestUtils::MakeContext(3, ETraceFlags::Sampled);
	const FSpanActivation Activation(Caller);

	FReplayIndexer Indexer;
	TFuture<FSpanContext> OnWorker = Indexer.Rebuild(TArray<FReplayChunk>{ FReplayChunk{ 10 }, FReplayChunk{ 20 } });
	TestUtils::RequireFinished(OnWorker);
	CHECK(TestUtils::IsSameContext(OnWorker.Get(), Caller));
	CHECK(TestUtils::IsSameContext(GetCurrentSpanContext(), Caller));
}

} // UE::MyGame
