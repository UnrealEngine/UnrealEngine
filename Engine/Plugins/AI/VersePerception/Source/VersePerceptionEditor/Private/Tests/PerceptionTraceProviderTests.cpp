// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "PerceptionTraceProvider.h"
#include "PerceptionTraceTimeline.h"

namespace UE::VersePerception::Editor::Tests
{
	/** Detector id used by every test. */
	constexpr uint64 Detector = 10;

	/** First emitter id. */
	constexpr uint64 EmitterA = 20;

	/** Second emitter id. */
	constexpr uint64 EmitterB = 21;

	/** Entity the first emitter's detections attribute to. */
	constexpr uint64 EntityA = 30;

	/** First receiver id. */
	constexpr uint64 ReceiverA = 40;

	/** Second receiver id. */
	constexpr uint64 ReceiverB = 41;

	/** Payload whose value identifies it. */
	FDetectionPayload MakePayload(float Value)
	{
		FDetectionPayload Payload;
		Payload.Position = FVector(Value, 0.0, 0.0);
		Payload.DetectorPosition = FVector(0.0, Value, 0.0);
		Payload.Value = Value;
		return Payload;
	}

	/** Appends a sight transition for Emitter on the shared detector. */
	void AppendSight(FPerceptionTraceProvider& Provider, double Time, uint64 Emitter, EState State, bool bBaseline = false, float Value = 1.f)
	{
		Provider.AppendTransition(Time, Detector, Emitter, EntityA, ESense::Sight, State, bBaseline, MakePayload(Value));
	}

	/** Spans of the shared detector for Emitter over all time. */
	TArray<FDetectionSpan> GetSpans(const FPerceptionTraceProvider& Provider, uint64 Emitter)
	{
		TArray<FDetectionSpan> Spans;
		Provider.EnumerateSpans(Detector, Emitter, 0.0, TNumericLimits<double>::Max(), [&Spans](const FDetectionSpan& Span) { Spans.Add(Span); });
		return Spans;
	}

	/** Delivery spans of the shared detector for Receiver over all time. */
	TArray<FDeliverySpan> GetDeliverySpans(const FPerceptionTraceProvider& Provider, uint64 Receiver)
	{
		TArray<FDeliverySpan> Spans;
		Provider.EnumerateDeliverySpans(Detector, {}, Receiver, 0.0, TNumericLimits<double>::Max(), [&Spans](const FDeliverySpan& Span) { Spans.Add(Span); });
		return Spans;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionTraceSpanPairingTest, "UE.VersePerception.Trace.SpanPairing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionTraceSpanPairingTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::Tests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		AppendSight(Provider, 1.0, EmitterA, EState::Active, false, 0.5f);
		AppendSight(Provider, 2.0, EmitterA, EState::Inactive, false, 0.25f);
		AppendSight(Provider, 3.0, EmitterA, EState::Active);
		AppendSight(Provider, 1.5, EmitterB, EState::Active);
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	TestTrue(TEXT("The detector has detector data"), Provider.HasDetectorData(Detector));
	TestFalse(TEXT("An emitter has no detector data"), Provider.HasDetectorData(EmitterA));

	const TArray<FDetectionSpan> SpansA = GetSpans(Provider, EmitterA);
	if (!TestEqual(TEXT("Emitter A has two spans"), SpansA.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("First span starts at its Active"), SpansA[0].StartTime, 1.0);
	TestTrue(TEXT("First span ends at its Inactive"), SpansA[0].EndTime.IsSet() && SpansA[0].EndTime.GetValue() == 2.0);
	TestEqual(TEXT("Start payload is the Active's"), SpansA[0].StartPayload.Value, 0.5f);
	TestTrue(TEXT("End payload is the Inactive's"), SpansA[0].EndPayload.IsSet() && SpansA[0].EndPayload->Value == 0.25f);
	TestEqual(TEXT("The span keeps its detected entity"), SpansA[0].DetectedEntityId, EntityA);
	TestFalse(TEXT("Second span is still open at the end"), SpansA[1].EndTime.IsSet());

	TestEqual(TEXT("Two detections are active at 1.75"), Provider.GetActiveDetections(Detector, 1.75).Num(), 2);
	TestEqual(TEXT("One detection is active at 2.5"), Provider.GetActiveDetections(Detector, 2.5).Num(), 1);
	TestEqual(TEXT("Open spans stay active long after"), Provider.GetActiveDetections(Detector, 100.0).Num(), 2);

	const TConstArrayView<uint64> Emitters = Provider.GetEmitters(Detector);
	TestTrue(TEXT("Emitters are listed in first-seen order"), Emitters.Num() == 2 && Emitters[0] == EmitterA && Emitters[1] == EmitterB);

	const TOptional<double> Next = Provider.FindAdjacentTransitionTime(Detector, EmitterA, 1.0, true);
	const TOptional<double> Previous = Provider.FindAdjacentTransitionTime(Detector, {}, 3.0, false);
	TestTrue(TEXT("Stepping forward finds the Inactive"), Next.IsSet() && Next.GetValue() == 2.0);
	TestTrue(TEXT("Stepping back over all emitters finds the Inactive"), Previous.IsSet() && Previous.GetValue() == 2.0);

	FTimelineRow Row;
	BuildEmitterTimeline(Provider, Detector, EmitterA, 0.0, 10.0, 5.0, [](uint64) { return FString(TEXT("Entity")); }, Row);
	if (TestEqual(TEXT("The timeline has a window per span"), Row.Windows.Num(), 2))
	{
		TestEqual(TEXT("A closed window ends at its Inactive"), Row.Windows[0].EndTime, 2.0);
		TestEqual(TEXT("An open window runs to the end of the recording"), Row.Windows[1].EndTime, 5.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionTraceBaselineTest, "UE.VersePerception.Trace.Baseline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionTraceBaselineTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::Tests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		AppendSight(Provider, 1.0, EmitterA, EState::Active, false, 0.5f);
		AppendSight(Provider, 1.0, EmitterA, EState::Active, true, 0.9f);
		AppendSight(Provider, 1.0, EmitterB, EState::Active, true, 0.7f);
		Provider.AppendDelivery(1.0, Detector, EmitterA, ReceiverA, /*SubscriptionId*/ 1, EState::Active, true, false);
		Provider.AppendDelivery(1.0, Detector, EmitterA, ReceiverA, /*SubscriptionId*/ 1, EState::Active, true, true);
		Provider.AppendDelivery(1.0, Detector, EmitterB, ReceiverA, /*SubscriptionId*/ 1, EState::Active, true, true);
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	const TArray<FDetectionSpan> SpansA = GetSpans(Provider, EmitterA);
	TestTrue(TEXT("A baseline Active is ignored while a span is open"), SpansA.Num() == 1 && SpansA[0].StartPayload.Value == 0.5f);
	const TArray<FDetectionSpan> SpansB = GetSpans(Provider, EmitterB);
	TestTrue(TEXT("A baseline Active opens a span when none is open"), SpansB.Num() == 1 && SpansB[0].StartPayload.Value == 0.7f && !SpansB[0].EndTime.IsSet());
	TestEqual(TEXT("A baseline delivery is ignored while its span is open, honoured otherwise"), GetDeliverySpans(Provider, ReceiverA).Num(), 2);
	int32 Decisions = 0;
	Provider.EnumerateDecisions(Detector, {}, ReceiverA, 0.0, 10.0, [&Decisions](const FDeliveryDecision&) { ++Decisions; });
	TestEqual(TEXT("A baseline delivery records no decision"), Decisions, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionTraceSubscriptionsTest, "UE.VersePerception.Trace.Subscriptions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionTraceSubscriptionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::Tests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendDelivery(1.0, Detector, EmitterA, ReceiverA, /*SubscriptionId*/ 1, EState::Active, true, false);
		Provider.AppendDelivery(1.0, Detector, EmitterA, ReceiverA, /*SubscriptionId*/ 2, EState::Active, true, false);
		Provider.AppendDelivery(2.0, Detector, EmitterA, ReceiverA, /*SubscriptionId*/ 1, EState::Inactive, true, false);
	}

	{
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		const TArray<FDeliverySpan> Held = GetDeliverySpans(Provider, ReceiverA);
		const FDeliverySpan* First = Held.FindByPredicate([](const FDeliverySpan& Span) { return Span.SubscriptionId == 1; });
		const FDeliverySpan* Second = Held.FindByPredicate([](const FDeliverySpan& Span) { return Span.SubscriptionId == 2; });
		TestTrue(TEXT("Each subscription of a receiver holds its own Active"), Held.Num() == 2 && First != nullptr && Second != nullptr);
		TestTrue(TEXT("One subscription's Inactive ends only its own Active"), First != nullptr && First->EndTime.IsSet() && Second != nullptr && !Second->EndTime.IsSet());
	}

	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendDetectionsReset(3.0, Detector, ReceiverA, /*SubscriptionId*/ 2);
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	const TArray<FDeliverySpan> Held = GetDeliverySpans(Provider, ReceiverA);
	const FDeliverySpan* Second = Held.FindByPredicate([](const FDeliverySpan& Span) { return Span.SubscriptionId == 2; });
	TestTrue(TEXT("A subscription reset ends that subscription's Actives"), Second != nullptr && Second->EndTime.IsSet() && Second->EndTime.GetValue() == 3.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionTraceResetTest, "UE.VersePerception.Trace.Reset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionTraceResetTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::Tests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		AppendSight(Provider, 1.0, EmitterA, EState::Active);
		AppendSight(Provider, 1.0, EmitterB, EState::Active);
		Provider.AppendDelivery(1.0, Detector, EmitterA, ReceiverA, /*SubscriptionId*/ 1, EState::Active, true, false);
		Provider.AppendDelivery(1.0, Detector, EmitterA, ReceiverB, /*SubscriptionId*/ 1, EState::Active, true, false);
		Provider.AppendDetectionsReset(2.0, Detector, ReceiverA, /*SubscriptionId*/ 1);
	}

	{
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		const TArray<FDeliverySpan> HeldA = GetDeliverySpans(Provider, ReceiverA);
		const TArray<FDeliverySpan> HeldB = GetDeliverySpans(Provider, ReceiverB);
		TestTrue(TEXT("A receiver reset closes that receiver's deliveries"), HeldA.Num() == 1 && HeldA[0].EndTime.IsSet() && HeldA[0].EndTime.GetValue() == 2.0);
		TestTrue(TEXT("A receiver reset leaves other receivers' deliveries open"), HeldB.Num() == 1 && !HeldB[0].EndTime.IsSet());
		TestEqual(TEXT("A receiver reset leaves detections open"), Provider.GetActiveDetections(Detector, 2.5).Num(), 2);
	}

	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendDetectionsReset(3.0, Detector, 0, 0);
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	TestEqual(TEXT("A whole-detector reset closes every detection"), Provider.GetActiveDetections(Detector, 3.5).Num(), 0);
	const TArray<FDetectionSpan> SpansA = GetSpans(Provider, EmitterA);
	TestTrue(TEXT("A reset closes spans without an end payload"), SpansA.Num() == 1 && SpansA[0].EndTime.IsSet() && SpansA[0].EndTime.GetValue() == 3.0 && !SpansA[0].EndPayload.IsSet());
	const TArray<FDeliverySpan> HeldB = GetDeliverySpans(Provider, ReceiverB);
	TestTrue(TEXT("A whole-detector reset closes every delivery"), HeldB.Num() == 1 && HeldB[0].EndTime.IsSet() && HeldB[0].EndTime.GetValue() == 3.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionTracePointsTest, "UE.VersePerception.Trace.Points",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionTracePointsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::Tests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendTransition(1.0, Detector, EmitterA, EntityA, ESense::Touch, EState::Instant, false, MakePayload(0.f));
		Provider.AppendDelivery(1.0, Detector, EmitterA, ReceiverA, /*SubscriptionId*/ 1, EState::Instant, true, false);
		Provider.AppendDelivery(1.0, Detector, EmitterA, ReceiverB, /*SubscriptionId*/ 1, EState::Instant, false, false);
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	TArray<FDetectionInstant> Instants;
	Provider.EnumerateInstants(Detector, {}, 0.0, 10.0, [&Instants](const FDetectionInstant& Instant) { Instants.Add(Instant); });
	TestTrue(TEXT("An Instant becomes a point"), Instants.Num() == 1 && Instants[0].Time == 1.0 && Instants[0].Sense == ESense::Touch);
	TestEqual(TEXT("An Instant opens no span"), Provider.GetActiveDetections(Detector, 1.0).Num(), 0);
	TestEqual(TEXT("An Instant delivery holds nothing"), GetDeliverySpans(Provider, ReceiverA).Num(), 0);
	TestFalse(TEXT("A receiver that was only offered filtered events has no receiver data"), Provider.HasReceiverData(ReceiverB));

	FTimelineRow FilteredRow;
	BuildReceiverTimeline(Provider, Detector, EmitterA, ReceiverB, 0.0, 10.0, 10.0, FilteredRow);
	TestTrue(TEXT("A filtered offer draws nothing on the receiver"), FilteredRow.Points.IsEmpty() && FilteredRow.Windows.IsEmpty());

	FTimelineRow DeliveredRow;
	BuildReceiverTimeline(Provider, Detector, EmitterA, ReceiverA, 0.0, 10.0, 10.0, DeliveredRow);
	TestTrue(TEXT("A delivered Instant is a delivered point"), DeliveredRow.Points.Num() == 1 && DeliveredRow.Points[0].Color == GetDeliveredColor());

	const TArray<TPair<uint64, uint64>> Sources = GetReceiverSources(Provider, ReceiverA);
	TestTrue(TEXT("The receiver lists the source that delivered to it"), Sources.Num() == 1 && Sources[0].Key == Detector && Sources[0].Value == EmitterA);
	TestTrue(TEXT("A receiver lists no source that only offered it filtered events"), GetReceiverSources(Provider, ReceiverB).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionTracePoseBlendTest, "UE.VersePerception.Trace.PoseBlend",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionTracePoseBlendTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::Tests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendPose(1.0, Detector, FVector(0.0, 0.0, 0.0), FQuat::Identity);
		Provider.AppendPose(1.1, Detector, FVector(10.0, 0.0, 0.0), FQuat::Identity);
		Provider.AppendPose(2.0, Detector, FVector(100.0, 0.0, 0.0), FQuat::Identity);
	}
	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	const TOptional<FPoseSample> Halfway = Provider.FindInterpolatedPose(Detector, 1.05);
	TestTrue(TEXT("A pose between close samples is blended"), Halfway.IsSet() && FMath::IsNearlyEqual(Halfway->Location.X, 5.0, 0.01));
	const TOptional<FPoseSample> Held = Provider.FindInterpolatedPose(Detector, 1.5);
	TestTrue(TEXT("A pose between samples far apart holds the earlier one"), Held.IsSet() && FMath::IsNearlyEqual(Held->Location.X, 10.0, 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionTraceShapesTest, "UE.VersePerception.Trace.Shapes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionTraceShapesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::Tests;
	using UE::VersePerception::Trace::EShapeKind;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendPose(1.0, Detector, FVector(1.0, 0.0, 0.0), FQuat::Identity);
		Provider.AppendPose(3.0, Detector, FVector(3.0, 0.0, 0.0), FQuat::Identity);
		Provider.AppendShapeCleared(5.0, Detector, EShapeKind::Pose);
		Provider.AppendSightCone(1.0, Detector, 0.5f, 0.6f, 100.f, 120.f, 0.f);
		Provider.AppendSightCone(2.0, Detector, 0.5f, 0.6f, 200.f, 220.f, 0.f);
		Provider.AppendShapeCleared(4.0, Detector, EShapeKind::SightCone);

		FVolumeSample Volume;
		Volume.Time = 1.0;
		Volume.WorldAabb = FBox(FVector(-1.0), FVector(1.0));
		Volume.Spheres = { 0.f, 0.f, 0.f, 1.f };
		Provider.AppendSpatialVolume(EmitterA, MoveTemp(Volume));
		Provider.AppendShapeCleared(2.0, EmitterA, EShapeKind::SpatialVolume);
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	TestNull(TEXT("No pose before the first sample"), Provider.FindPose(Detector, 0.5));
	const FPoseSample* Pose = Provider.FindPose(Detector, 2.0);
	TestTrue(TEXT("A pose holds until the next sample"), Pose != nullptr && Pose->Location.X == 1.0);
	Pose = Provider.FindPose(Detector, 3.0);
	TestTrue(TEXT("A pose applies from its own time"), Pose != nullptr && Pose->Location.X == 3.0);
	TestNull(TEXT("No pose after it is cleared"), Provider.FindPose(Detector, 5.0));


	TestNull(TEXT("No cone before the first sample"), Provider.FindCone(Detector, 0.5));
	const FConeSample* Cone = Provider.FindCone(Detector, 1.5);
	TestTrue(TEXT("A cone holds until the next sample"), Cone != nullptr && Cone->Range == 100.f);
	Cone = Provider.FindCone(Detector, 3.5);
	TestTrue(TEXT("The later cone applies after its time"), Cone != nullptr && Cone->Range == 200.f);
	TestNull(TEXT("No cone after it is cleared"), Provider.FindCone(Detector, 4.0));

	const FVolumeSample* Volume = Provider.FindVolume(EmitterA, 1.5);
	TestTrue(TEXT("A volume holds until it is cleared"), Volume != nullptr && Volume->Spheres.Num() == 4);
	TestNull(TEXT("No volume after it is cleared"), Provider.FindVolume(EmitterA, 2.5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionTraceLabelsTest, "UE.VersePerception.Trace.Labels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionTraceLabelsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::Tests;

	FPerceptionTraceProvider Provider;
	uint32 SerialBefore = 0;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		SerialBefore = Provider.GetChangeSerial();
		Provider.AppendParticipantLabel(Detector, TEXT("MazeGame > entity_122"));
		Provider.AppendParticipantLabel(Detector, TEXT("AwareEntity"));
	}

	uint32 SerialAfterLabels = 0;
	{
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		const FString* Label = Provider.FindLabel(Detector);
		TestTrue(TEXT("The latest label wins"), Label != nullptr && *Label == TEXT("AwareEntity"));
		TestNull(TEXT("An unlabelled object has no label"), Provider.FindLabel(EmitterA));

		auto Fallback = [](uint64 ObjectId) { return FString::Printf(TEXT("Object %llu"), ObjectId); };
		TestEqual(TEXT("A label resolves to itself"), ResolveLabel(Provider, Detector, Fallback), FString(TEXT("AwareEntity")));
		TestEqual(TEXT("A missing label falls back"), ResolveLabel(Provider, EmitterA, Fallback), FString::Printf(TEXT("Object %llu"), EmitterA));

		SerialAfterLabels = Provider.GetChangeSerial();
		TestNotEqual(TEXT("A label moves the change serial"), SerialAfterLabels, SerialBefore);
	}

	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendPose(1.0, Detector, FVector::ZeroVector, FQuat::Identity);
	}
	{
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		TestEqual(TEXT("A pose leaves the change serial"), Provider.GetChangeSerial(), SerialAfterLabels);
	}

	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		AppendSight(Provider, 1.0, EmitterA, EState::Active);
	}
	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	TestNotEqual(TEXT("A transition moves the change serial"), Provider.GetChangeSerial(), SerialAfterLabels);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
