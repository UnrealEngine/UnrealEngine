// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Net/Core/Trace/NetTrace.h"
#include "Iris/Serialization/NetBitStreamWriter.h"

#if UE_NET_TRACE_ENABLED

namespace UE::Net::Private
{

class FTestNetTraceCommitFixture : public FNetworkAutomationTestSuiteFixture
{
public:
	FTestNetTraceCommitFixture()
	: SavedVerbosity(FNetTrace::GetTraceVerbosity())
	{
		FNetTrace::SetTraceVerbosity(ENetTraceVerbosity::VeryVerbose);
	}

	virtual ~FTestNetTraceCommitFixture()
	{
		FNetTrace::SetTraceVerbosity(SavedVerbosity);
	}

	// Adds a named content event with explicit positions
	static void AddEvent(FNetTraceCollector* Collector, uint32 StartPos, uint32 EndPos)
	{
		FNetTrace::TracePacketContentEvent(*Collector, FNetTrace::TraceName(TEXT("NetTraceCommitTestEvent")), StartPos, EndPos, ENetTraceVerbosity::Trace);
	}

	static FNetTraceCommitId CommitCollectorWithEvent(uint32 GameInstanceId = 0)
	{
		FNetTraceCollector* Collector = UE_NET_TRACE_CREATE_COLLECTOR(ENetTraceVerbosity::Trace);
		AddEvent(Collector, 0U, 10U);
		const FNetTraceCommitId CommitId = UE_NET_TRACE_COMMIT_COLLECTOR(Collector, GameInstanceId);
		UE_NET_TRACE_DESTROY_COLLECTOR(Collector);
		return CommitId;
	}

private:
	uint32 SavedVerbosity;
};

// Commit of null/empty collector is invalid, commit with events returns distinct valid ids and resets the collector
UE_NET_TEST_FIXTURE(FTestNetTraceCommitFixture, CommitReturnsValidAndDistinctIds)
{
	FNetTraceCollector* NullCollector = nullptr;
	const FNetTraceCommitId NullCommitId = UE_NET_TRACE_COMMIT_COLLECTOR(NullCollector, 0);
	UE_NET_ASSERT_FALSE(NullCommitId.IsValid());

	FNetTraceCollector* Collector = UE_NET_TRACE_CREATE_COLLECTOR(ENetTraceVerbosity::Trace);
	UE_NET_ASSERT_NE(Collector, nullptr);

	// Empty collector commits to an invalid id
	const FNetTraceCommitId EmptyCommitId = UE_NET_TRACE_COMMIT_COLLECTOR(Collector, 0);
	UE_NET_ASSERT_FALSE(EmptyCommitId.IsValid());

	AddEvent(Collector, 0U, 10U);
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 1U);

	const FNetTraceCommitId FirstCommitId = UE_NET_TRACE_COMMIT_COLLECTOR(Collector, 0);
	UE_NET_ASSERT_TRUE(FirstCommitId.IsValid());

	// Commit resets the collector so it can be reused
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 0U);

	AddEvent(Collector, 0U, 20U);
	const FNetTraceCommitId SecondCommitId = UE_NET_TRACE_COMMIT_COLLECTOR(Collector, 0);
	UE_NET_ASSERT_TRUE(SecondCommitId.IsValid());
	UE_NET_ASSERT_GT(SecondCommitId.Value, FirstCommitId.Value);

	UE_NET_TRACE_DESTROY_COLLECTOR(Collector);
}

// Commit with tracing disabled is invalid, references with invalid id or null destination are no-ops
UE_NET_TEST_FIXTURE(FTestNetTraceCommitFixture, DisabledCommitAndInvalidReferenceAreNoOps)
{
	FNetTraceCollector* Collector = UE_NET_TRACE_CREATE_COLLECTOR(ENetTraceVerbosity::Trace);
	UE_NET_ASSERT_NE(Collector, nullptr);
	AddEvent(Collector, 0U, 10U);

	FNetTrace::SetTraceVerbosity(ENetTraceVerbosity::None);
	const FNetTraceCommitId DisabledCommitId = UE_NET_TRACE_COMMIT_COLLECTOR(Collector, 0);
	FNetTrace::SetTraceVerbosity(ENetTraceVerbosity::VeryVerbose);

	UE_NET_ASSERT_FALSE(DisabledCommitId.IsValid());
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 0U);

	// Invalid id does not add an event
	FNetTrace::TraceCommitIdReference(Collector, FNetTraceCommitId(), 0U, 10U);
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 0U);

	// Null destination does not crash
	const FNetTraceCommitId ValidCommitId = CommitCollectorWithEvent();
	UE_NET_ASSERT_TRUE(ValidCommitId.IsValid());
	FNetTrace::TraceCommitIdReference(nullptr, ValidCommitId, 0U, 10U);

	UE_NET_TRACE_DESTROY_COLLECTOR(Collector);
}

// Reference record fields, offset scope handling and zero-size reference survival
UE_NET_TEST_FIXTURE(FTestNetTraceCommitFixture, ReferenceRecordFieldsAreCorrect)
{
	const FNetTraceCommitId CommitId = CommitCollectorWithEvent();
	UE_NET_ASSERT_TRUE(CommitId.IsValid());

	FNetTraceCollector* Collector = UE_NET_TRACE_CREATE_COLLECTOR(ENetTraceVerbosity::Trace);
	UE_NET_ASSERT_NE(Collector, nullptr);

	FNetTrace::TraceCommitIdReference(Collector, CommitId, 100U, 50U);
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 1U);
	{
		const FNetTracePacketContentEvent& Event = Collector->EditEvent(0U);
		UE_NET_ASSERT_EQ(Event.EventType, (uint32)ENetTracePacketContentEventType::CommitReference);
		UE_NET_ASSERT_EQ(Event.CommitId, CommitId.Value);
		UE_NET_ASSERT_EQ(Event.StartPos, 100U);
		UE_NET_ASSERT_EQ(Event.EndPos, 150U);
		UE_NET_ASSERT_EQ(Event.NestingLevel, 0U);
	}

	// Active stream offset is applied to the reference position
	FNetTrace::PushStreamOffset(Collector, 1000U);
	FNetTrace::TraceCommitIdReference(Collector, CommitId, 10U, 20U);
	FNetTrace::PopStreamOffset(Collector);
	{
		const FNetTracePacketContentEvent& Event = Collector->EditEvent(1U);
		UE_NET_ASSERT_EQ(Event.StartPos, 1010U);
		UE_NET_ASSERT_EQ(Event.EndPos, 1030U);
	}

	// A zero-size reference is kept, it must not be rolled back like empty scopes
	FNetTrace::TraceCommitIdReference(Collector, CommitId, 200U, 0U);
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 3U);
	{
		const FNetTracePacketContentEvent& Event = Collector->EditEvent(2U);
		UE_NET_ASSERT_EQ(Event.StartPos, 200U);
		UE_NET_ASSERT_EQ(Event.EndPos, 200U);
	}

	// The commit id reference macro reads the position from the stream
	alignas(4) uint8 Buffer[16] = {};
	FNetBitStreamWriter Writer;
	Writer.InitBytes(Buffer, sizeof(Buffer));
	Writer.WriteBits(0U, 24U);
	UE_NET_TRACE_COMMIT_ID_REFERENCE(Collector, CommitId, Writer, 32U, ENetTraceVerbosity::Trace);
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 4U);
	{
		const FNetTracePacketContentEvent& Event = Collector->EditEvent(3U);
		UE_NET_ASSERT_EQ(Event.StartPos, 24U);
		UE_NET_ASSERT_EQ(Event.EndPos, 56U);
	}

	UE_NET_TRACE_DESTROY_COLLECTOR(Collector);
}

// The commit id reference macro is gated on verbosity so it cannot outlive a scope that is not active
UE_NET_TEST_FIXTURE(FTestNetTraceCommitFixture, ReferenceMacroRespectsVerbosity)
{
	const FNetTraceCommitId CommitId = CommitCollectorWithEvent();
	UE_NET_ASSERT_TRUE(CommitId.IsValid());

	FNetTraceCollector* Collector = UE_NET_TRACE_CREATE_COLLECTOR(ENetTraceVerbosity::Trace);
	UE_NET_ASSERT_NE(Collector, nullptr);

	alignas(4) uint8 Buffer[16] = {};
	FNetBitStreamWriter Writer;
	Writer.InitBytes(Buffer, sizeof(Buffer));

	FNetTrace::SetTraceVerbosity(ENetTraceVerbosity::Trace);
	UE_NET_TRACE_COMMIT_ID_REFERENCE(Collector, CommitId, Writer, 32U, ENetTraceVerbosity::Verbose);
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 0U);

	// Requesting at or below the current verbosity still emits
	UE_NET_TRACE_COMMIT_ID_REFERENCE(Collector, CommitId, Writer, 32U, ENetTraceVerbosity::Trace);
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 1U);

	FNetTrace::SetTraceVerbosity(ENetTraceVerbosity::VeryVerbose);
	UE_NET_TRACE_COMMIT_ID_REFERENCE(Collector, CommitId, Writer, 32U, ENetTraceVerbosity::Verbose);
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 2U);

	UE_NET_TRACE_DESTROY_COLLECTOR(Collector);
}

// Multiple references to the same id interleave with scope events at correct order and levels
UE_NET_TEST_FIXTURE(FTestNetTraceCommitFixture, ReferencesInterleaveWithScopeEvents)
{
	const FNetTraceCommitId CommitId = CommitCollectorWithEvent();
	UE_NET_ASSERT_TRUE(CommitId.IsValid());

	FNetTraceCollector* Collector = UE_NET_TRACE_CREATE_COLLECTOR(ENetTraceVerbosity::Trace);
	UE_NET_ASSERT_NE(Collector, nullptr);

	// Reference emitted inside an open scope inherits its nesting level and does not disturb the scope
	const uint32 ScopeEventIndex = FNetTrace::BeginPacketContentEvent(*Collector, ENetTracePacketContentEventType::Object, 0U);
	Collector->EditEvent(ScopeEventIndex).ObjectId = 0U;
	FNetTrace::TraceCommitIdReference(Collector, CommitId, 10U, 30U);
	FNetTrace::EndPacketContentEvent(*Collector, ScopeEventIndex, 100U);

	FNetTrace::TraceCommitIdReference(Collector, CommitId, 100U, 50U);

	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 3U);

	const FNetTracePacketContentEvent& ScopeEvent = Collector->EditEvent(0U);
	UE_NET_ASSERT_EQ(ScopeEvent.EventType, (uint32)ENetTracePacketContentEventType::Object);
	UE_NET_ASSERT_EQ(ScopeEvent.StartPos, 0U);
	UE_NET_ASSERT_EQ(ScopeEvent.EndPos, 100U);
	UE_NET_ASSERT_EQ(ScopeEvent.NestingLevel, 0U);

	const FNetTracePacketContentEvent& NestedReference = Collector->EditEvent(1U);
	UE_NET_ASSERT_EQ(NestedReference.EventType, (uint32)ENetTracePacketContentEventType::CommitReference);
	UE_NET_ASSERT_EQ(NestedReference.NestingLevel, 1U);
	UE_NET_ASSERT_EQ(NestedReference.CommitId, CommitId.Value);

	const FNetTracePacketContentEvent& TopLevelReference = Collector->EditEvent(2U);
	UE_NET_ASSERT_EQ(TopLevelReference.EventType, (uint32)ENetTracePacketContentEventType::CommitReference);
	UE_NET_ASSERT_EQ(TopLevelReference.NestingLevel, 0U);
	UE_NET_ASSERT_EQ(TopLevelReference.CommitId, CommitId.Value);

	UE_NET_TRACE_DESTROY_COLLECTOR(Collector);
}

// Test nested commit
UE_NET_TEST_FIXTURE(FTestNetTraceCommitFixture, NestedCommitIsSupported)
{
	const FNetTraceCommitId InnerCommitId = CommitCollectorWithEvent();
	UE_NET_ASSERT_TRUE(InnerCommitId.IsValid());

	FNetTraceCollector* Collector = UE_NET_TRACE_CREATE_COLLECTOR(ENetTraceVerbosity::Trace);
	UE_NET_ASSERT_NE(Collector, nullptr);

	AddEvent(Collector, 0U, 10U);
	FNetTrace::TraceCommitIdReference(Collector, InnerCommitId, 10U, 20U);
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 2U);
	UE_NET_ASSERT_EQ(Collector->EditEvent(1U).EventType, (uint32)ENetTracePacketContentEventType::CommitReference);

	const FNetTraceCommitId OuterCommitId = UE_NET_TRACE_COMMIT_COLLECTOR(Collector, 0);
	UE_NET_ASSERT_TRUE(OuterCommitId.IsValid());
	UE_NET_ASSERT_GT(OuterCommitId.Value, InnerCommitId.Value);
	UE_NET_ASSERT_EQ(Collector->GetEventCount(), 0U);

	UE_NET_TRACE_DESTROY_COLLECTOR(Collector);
}

}

#endif // UE_NET_TRACE_ENABLED
