// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FakeTraceProvider.h"
#include "Online/Trace/OnlineTracingMacros.h"
#include "Online/Trace/Span.h"
#include "Online/Trace/SpanActivation.h"
#include "Online/Trace/SpanContext.h"
#include "Online/Trace/SpanHandle.h"
#include "SpanTestUtils.h"
#include "TestDeclarations.h"
#include "TestHarness.h"
#include "Templates/UnrealTemplate.h"

#include <initializer_list>
#include <type_traits>

namespace UE::Online::Trace
{

static_assert(std::is_copy_constructible_v<FSpanHandle> && std::is_copy_assignable_v<FSpanHandle>);
static_assert(!std::is_copy_constructible_v<FOwnedSpan> && !std::is_copy_assignable_v<FOwnedSpan>);
static_assert(std::is_nothrow_move_constructible_v<FOwnedSpan> && std::is_nothrow_move_assignable_v<FOwnedSpan>);
static_assert(!std::is_copy_constructible_v<FScopedSpan> && !std::is_move_constructible_v<FScopedSpan>);
static_assert(!std::is_copy_constructible_v<FSpanActivation> && !std::is_move_constructible_v<FSpanActivation>);

// An activation takes owning spans only as lvalues, never a temporary FOwnedSpan or FScopedSpan that would end at
// once; handles and contexts own nothing and may be temporaries.
static_assert(std::is_constructible_v<FSpanActivation, const FOwnedSpan&>);
static_assert(std::is_constructible_v<FSpanActivation, const FScopedSpan&>);
static_assert(std::is_constructible_v<FSpanActivation, FSpanHandle>);
static_assert(std::is_constructible_v<FSpanActivation, FSpanContext>);
static_assert(!std::is_constructible_v<FSpanActivation, FOwnedSpan>);
static_assert(!std::is_constructible_v<FSpanActivation, const FOwnedSpan>);
static_assert(!std::is_constructible_v<FSpanActivation, FScopedSpan>);

// A parent likewise: a temporary owning span ends with the statement that made it, so its child would outlive it.
static_assert(std::is_constructible_v<FSpanParent, const FOwnedSpan&>);
static_assert(std::is_constructible_v<FSpanParent, FSpanHandle>);
static_assert(!std::is_constructible_v<FSpanParent, FOwnedSpan&&>);
static_assert(!std::is_constructible_v<FSpanParent, FOwnedSpan>);
static_assert(!std::is_constructible_v<FSpanParent, const FOwnedSpan>);

// The write macros take spans that outlive them, never a temporary owning span.
template <typename SpanType>
concept CWritableSpan = requires(SpanType&& Span) { Private::GetSpanHandle(Forward<SpanType>(Span)); };

static_assert(CWritableSpan<FOwnedSpan&> && CWritableSpan<const FScopedSpan&> && CWritableSpan<FSpanHandle>);
static_assert(!CWritableSpan<FOwnedSpan> && !CWritableSpan<const FOwnedSpan>);
static_assert(!CWritableSpan<FScopedSpan> && !CWritableSpan<const FScopedSpan>);
static_assert(std::is_same_v<decltype(Private::GetSpanHandle(DeclVal<const FSpanHandle>())), FSpanHandle>);

TEST_CASE("FSpanHandle - GetContext() in every state", "[OnlineTracing][SpanHandle]")
{
	SECTION("Null: a default handle and an empty owned span.")
	{
		const FSpanHandle Handle;
		CHECK_FALSE(Handle.IsValid());
		CHECK_FALSE(Handle.IsRecording());
		CHECK_FALSE(Handle.IsSampled());
		CHECK_FALSE(Handle.GetContext().IsValid());

		const FOwnedSpan Empty;
		CHECK_FALSE(Empty.IsValid());
		CHECK_FALSE(Empty.GetContext().IsValid());
		CHECK_FALSE(Empty.GetHandle().GetContext().IsValid());
	}

	SECTION("Pass-through, before and after End().")
	{
		const FSpanContext Parent = TestUtils::MakeContext(1, ETraceFlags::Sampled);
		FOwnedSpan Span = StartSpan(OnlineTracingTestScope, "Handle.PassThrough", { .Parent = Parent });
		const FSpanHandle Handle = Span.GetHandle();
		CHECK(Handle.IsValid());
		CHECK(Handle.IsSampled());
		CHECK_FALSE(Handle.IsRecording());
		CHECK(TestUtils::IsSameContext(Handle.GetContext(), Parent));

		Span.End();
		CHECK(TestUtils::IsSameContext(Span.GetContext(), Parent));
		CHECK(TestUtils::IsSameContext(Handle.GetContext(), Parent));
	}

	SECTION("Recording, then ended.")
	{
		Test::FFakeTraceProvider Provider;
		Provider.EnableScope(OnlineTracingTestScope);

		FOwnedSpan Span = StartSpan(OnlineTracingTestScope, "Handle.Recording");
		const FSpanHandle Handle = Span.GetHandle();
		REQUIRE(Provider.GetNumStarted() == 1);
		const FSpanContext AtStart = Provider.GetStarted(0).Context;
		CHECK(Handle.IsValid());
		CHECK(Handle.IsRecording());
		CHECK(Handle.IsSampled());
		CHECK(TestUtils::IsSameContext(Handle.GetContext(), AtStart));

		Span.End();
		CHECK_FALSE(Handle.IsRecording());
		CHECK(Handle.IsValid());
		CHECK(TestUtils::IsSameContext(Handle.GetContext(), AtStart));
		CHECK(TestUtils::IsSameContext(Span.GetContext(), AtStart));
	}

	SECTION("Not recorded: a new span id in the same trace, keeping a local parent's sampled flag.")
	{
		Test::FFakeTraceProvider Provider;
		Provider.EnableScope(OnlineTracingTestScope);
		Provider.SetRecordNewSpans(false);

		for (const ETraceFlags ParentFlags : { ETraceFlags::None, ETraceFlags::Sampled })
		{
			const FSpanContext Parent = TestUtils::MakeContext(2, ParentFlags);
			const FOwnedSpan Span = StartSpan(OnlineTracingTestScope, "Handle.NotRecorded", { .Parent = Parent });
			CHECK(Span.IsValid());
			CHECK_FALSE(Span.IsRecording());
			CHECK(Span.IsSampled() == (ParentFlags == ETraceFlags::Sampled));
			CHECK(Span.GetContext().GetTraceId() == Parent.GetTraceId());
			CHECK_FALSE(Span.GetContext().GetSpanId() == Parent.GetSpanId());
		}

		// A root or a parent from an untrusted peer is the provider's to decide, and this one chose not to sample.
		const FSpanContext Untrusted = TestUtils::MakeContext(2, ETraceFlags::None, ESpanContextOrigin::UntrustedRemote);
		const FOwnedSpan UnderUntrusted = StartSpan(OnlineTracingTestScope, "Handle.NotRecordedUntrusted", { .Parent = Untrusted });
		CHECK_FALSE(UnderUntrusted.IsRecording());
		CHECK_FALSE(UnderUntrusted.IsSampled());
		const FOwnedSpan Root = StartSpan(OnlineTracingTestScope, "Handle.NotRecordedRoot", { .Parent = FSpanParent::Root() });
		CHECK_FALSE(Root.IsRecording());
		CHECK_FALSE(Root.IsSampled());
	}

	SECTION("Recorded under a parent from an untrusted peer: the provider decides, and samples what it records.")
	{
		Test::FFakeTraceProvider Provider;
		Provider.EnableScope(OnlineTracingTestScope);

		const FSpanContext Untrusted = TestUtils::MakeContext(2, ETraceFlags::Sampled, ESpanContextOrigin::UntrustedRemote);
		REQUIRE_FALSE(Untrusted.IsSampled());
		FOwnedSpan Span = StartSpan(OnlineTracingTestScope, "Handle.RecordedUntrusted", { .Parent = Untrusted });
		CHECK(Span.IsRecording());
		CHECK(Span.IsSampled());
		CHECK(Span.GetContext().GetTraceId() == Untrusted.GetTraceId());
		Span.End();
	}
}

TEST_CASE("FSpanHandle - End() repeated and from another thread is harmless", "[OnlineTracing][SpanHandle]")
{
	SECTION("Without a provider.")
	{
		const FSpanContext Parent = TestUtils::MakeContext(3, ETraceFlags::Sampled);
		FOwnedSpan Span = StartSpan(OnlineTracingTestScope, "Handle.End", { .Parent = Parent });
		const FSpanHandle Handle = Span.GetHandle();
		Span.End();
		Span.End();
		Handle.End();
		TestUtils::RunOnOtherThread([Handle]()
		{
			Handle.End();
		});
		CHECK(TestUtils::IsSameContext(Span.GetContext(), Parent));

		FOwnedSpan Empty;
		Empty.End();
		Empty.End();
		CHECK_FALSE(Empty.IsValid());
	}

	SECTION("With a provider: the span ends and stays ended.")
	{
		Test::FFakeTraceProvider Provider;
		Provider.EnableScope(OnlineTracingTestScope);
		{
			FOwnedSpan Span = StartSpan(OnlineTracingTestScope, "Handle.End");
			const FSpanHandle Handle = Span.GetHandle();
			TestUtils::RunOnOtherThread([Handle]()
			{
				Handle.End();
			});
			REQUIRE(Provider.GetNumStarted() == 1);
			CHECK(Provider.GetStarted(0).bEnded);
			CHECK_FALSE(Span.IsRecording());
			Span.End();
			Handle.End();
			UE_ONLINE_TRACE_SET_OK(Handle);
			CHECK_FALSE(Handle.IsRecording());
		}
		REQUIRE(Provider.GetNumStarted() == 1);
		const Test::FFakeTraceProvider::FStartedSpan Started = Provider.GetStarted(0);
		CHECK(Started.bEnded);
		// The other thread, Span.End() and Handle.End() each reach the provider once; the owner, once ended, lets go of it.
		CHECK(Started.NumEndCalls == 3);
		CHECK(Started.Writes.IsEmpty());
		CHECK(Started.NumWritesAfterEnd == 0);
	}
}

TEST_CASE("FOwnedSpan - moves transfer the span; move-assign ends the span it held", "[OnlineTracing][SpanHandle]")
{
	Test::FFakeTraceProvider Provider;
	Provider.EnableScope(OnlineTracingTestScope);

	SECTION("Move-construct.")
	{
		FOwnedSpan First = StartSpan(OnlineTracingTestScope, "Handle.First");
		const FSpanContext Context = First.GetContext();

		FOwnedSpan Second(MoveTemp(First));
		REQUIRE(Provider.GetNumStarted() == 1);
		CHECK_FALSE(First.IsValid());
		CHECK_FALSE(First.IsRecording());
		CHECK_FALSE(First.GetContext().IsValid());
		CHECK(Second.IsRecording());
		CHECK(TestUtils::IsSameContext(Second.GetContext(), Context));
		CHECK_FALSE(Provider.GetStarted(0).bEnded);

		First.End();
		CHECK_FALSE(Provider.GetStarted(0).bEnded);
	}

	SECTION("Move-assign ends the span it held.")
	{
		FOwnedSpan Held = StartSpan(OnlineTracingTestScope, "Handle.Held");
		FOwnedSpan Incoming = StartSpan(OnlineTracingTestScope, "Handle.Incoming");
		const FSpanContext IncomingContext = Incoming.GetContext();

		Held = MoveTemp(Incoming);
		REQUIRE(Provider.GetNumStarted() == 2);
		CHECK(Provider.GetStarted(0).bEnded);
		CHECK_FALSE(Provider.GetStarted(1).bEnded);
		CHECK(TestUtils::IsSameContext(Held.GetContext(), IncomingContext));
		CHECK(Held.IsRecording());
		CHECK_FALSE(Incoming.IsValid());
	}

	SECTION("Move-assign onto itself keeps the span.")
	{
		FOwnedSpan Span = StartSpan(OnlineTracingTestScope, "Handle.Self");
		const FSpanContext Context = Span.GetContext();
		// Through a reference, as code that moves a span onto itself would.
		FOwnedSpan& Same = Span;
		Span = MoveTemp(Same);
		REQUIRE(Provider.GetNumStarted() == 1);
		CHECK(Span.IsRecording());
		CHECK(TestUtils::IsSameContext(Span.GetContext(), Context));
		CHECK_FALSE(Provider.GetStarted(0).bEnded);
	}

	SECTION("Move-assign into an empty span ends nothing.")
	{
		FOwnedSpan Held;
		Held = StartSpan(OnlineTracingTestScope, "Handle.Assigned");
		REQUIRE(Provider.GetNumStarted() == 1);
		CHECK(Held.IsRecording());
		CHECK_FALSE(Provider.GetStarted(0).bEnded);
	}

	SECTION("Destruction ends an abandoned span.")
	{
		{
			const FOwnedSpan Abandoned = StartSpan(OnlineTracingTestScope, "Handle.Abandoned");
			CHECK(Abandoned.IsRecording());
		}
		REQUIRE(Provider.GetNumStarted() == 1);
		CHECK(Provider.GetStarted(0).bEnded);
	}
}

TEST_CASE("FOwnedSpan - an empty span is inert", "[OnlineTracing][SpanHandle]")
{
	Test::FFakeTraceProvider Provider;
	Provider.EnableScope(OnlineTracingTestScope);
	{
		FOwnedSpan Empty;
		CHECK_FALSE(Empty.IsValid());
		CHECK_FALSE(Empty.IsRecording());
		CHECK_FALSE(Empty.IsSampled());
		CHECK_FALSE(Empty.GetContext().IsValid());
		CHECK_FALSE(Empty.GetHandle().IsValid());
		Empty.End();

		FOwnedSpan Other;
		Empty = MoveTemp(Other);
		CHECK_FALSE(Empty.IsValid());
	}
	CHECK(Provider.GetNumStarted() == 0);
}

TEST_CASE("FOwnedSpan - once ended it never calls its recorder again and may outlive it", "[OnlineTracing][SpanHandle]")
{
	Test::FFakeTraceProvider Provider;
	Provider.EnableScope(OnlineTracingTestScope);
	{
		FOwnedSpan Span = StartSpan(OnlineTracingTestScope, "Handle.EndedOwner");
		REQUIRE(Span.IsRecording());
		Span.End();
		CHECK_FALSE(Span.IsRecording());
		CHECK(Span.IsValid());
		Span.End();
	}
	REQUIRE(Provider.GetNumStarted() == 1);
	CHECK(Provider.GetStarted(0).NumEndCalls == 1);
}

} // UE::Online::Trace
