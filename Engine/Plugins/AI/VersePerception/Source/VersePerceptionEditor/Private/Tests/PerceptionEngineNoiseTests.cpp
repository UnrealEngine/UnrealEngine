// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "PerceptionDetails.h"
#include "PerceptionRewindOverlay.h"
#include "PerceptionTraceProvider.h"
#include "PerceptionTraceTimeline.h"

namespace UE::VersePerception::Editor::EngineNoiseTests
{
	/** Hearing detector id. */
	constexpr uint64 Detector = 10;

	/** The actor_hearing_emitter_component stand-in. */
	constexpr uint64 StandIn = 20;

	/** Entity of the actor that made the noises. */
	constexpr uint64 Instigator = 30;

	/** Receiver of the deliveries. */
	constexpr uint64 Receiver = 40;

	/** Location of every noise. */
	const FVector NoiseLocation(100.0, 200.0, 0.0);

	/** Names objects without a label by id. */
	FString NameById(uint64 ObjectId)
	{
		return FString::Printf(TEXT("Object %llu"), ObjectId);
	}

	/** A noise at Time from the stand-in. */
	FEngineNoise MakeNoise(double Time, float Reach, uint32 DetectorsReached = 1, bool bDefaultReach = false, uint64 InstigatorId = Instigator)
	{
		FEngineNoise Noise;
		Noise.Time = Time;
		Noise.InstigatorEntityId = InstigatorId;
		Noise.EmitterId = DetectorsReached > 0 ? StandIn : 0;
		Noise.Location = NoiseLocation;
		Noise.Reach = Reach;
		Noise.Loudness = 60.f;
		Noise.bDefaultReach = bDefaultReach;
		Noise.DetectorsReached = DetectorsReached;
		return Noise;
	}

	/** The overlay at ScrubTime. */
	FOverlayFrame BuildFrame(const FPerceptionTraceProvider& Provider, double ScrubTime, bool bDrawNoises = true)
	{
		FOverlayFrame Frame;
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		BuildOverlayFrame(Provider, ScrubTime, [](uint64) { return true; }, [](uint64 ObjectId) { return NameById(ObjectId); }, Frame, bDrawNoises);
		return Frame;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionEngineNoiseProviderTest, "UE.VersePerception.EngineNoise.Provider",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionEngineNoiseProviderTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::EngineNoiseTests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendEngineNoise(MakeNoise(2.0, 500.f));
		Provider.AppendEngineNoise(MakeNoise(1.0, 400.f));
		Provider.AppendEngineNoise(MakeNoise(3.0, 600.f, 0));
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	TestEqual(TEXT("Every append changes the serial"), Provider.GetChangeSerial(), 3u);
	TestTrue(TEXT("Noises alone count as recorded perception"), Provider.HasAnyData());

	TArray<double> Times;
	Provider.EnumerateEngineNoises(0.0, 10.0, [&Times](const FEngineNoise& Noise) { Times.Add(Noise.Time); });
	TestTrue(TEXT("Noises are kept in time order"), Times == TArray<double>{ 1.0, 2.0, 3.0 });
	Times.Reset();
	Provider.EnumerateEngineNoises(1.5, 2.5, [&Times](const FEngineNoise& Noise) { Times.Add(Noise.Time); });
	TestTrue(TEXT("Enumeration honours the range"), Times == TArray<double>{ 2.0 });

	const FEngineNoise* Found = Provider.FindEngineNoise(StandIn, 2.0 + 1e-9);
	TestTrue(TEXT("A noise is found by stand-in and time"), Found != nullptr && Found->Reach == 500.f);
	TestNull(TEXT("A different time finds nothing"), Provider.FindEngineNoise(StandIn, 2.01));
	TestNull(TEXT("A different emitter finds nothing"), Provider.FindEngineNoise(StandIn + 1, 2.0));
	TestNull(TEXT("Emitter 0 never matches"), Provider.FindEngineNoise(0, 3.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionEngineNoiseOverlayTest, "UE.VersePerception.EngineNoise.Overlay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionEngineNoiseOverlayTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::EngineNoiseTests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendEngineNoise(MakeNoise(1.0, 800.f));
		Provider.AppendEngineNoise(MakeNoise(5.0, 300.f, 0));
	}

	const FOverlayFrame Within = BuildFrame(Provider, 1.3);
	if (TestEqual(TEXT("A noise within its window draws one ring"), Within.NoiseRings.Num(), 1))
	{
		const FNoiseRingDrawData& Ring = Within.NoiseRings[0];
		TestTrue(TEXT("Halfway through its window the ripple is half the noise's reach, at its location"), FMath::IsNearlyEqual(Ring.Radius, 400.f, 0.1f) && Ring.Location == NoiseLocation);
		TestTrue(TEXT("The ring fades with age"), Ring.Color.A > 0 && Ring.Color.A < 255 && Ring.Thickness > 0.f && Ring.Thickness < 2.f);

		TArray<FLineDrawData> Lines;
		TArray<FMarkerDrawData> Markers;
		AppendNoiseRingDrawData(Ring, Lines, Markers);
		TestTrue(TEXT("The ring draws 48 segments and a center marker"), Lines.Num() == 48 && Markers.Num() == 1 && Markers[0].Location == NoiseLocation);
		TestTrue(TEXT("Segments lie on the ring"), FMath::IsNearlyEqual(FVector::Dist(Lines[10].Start, NoiseLocation), static_cast<double>(Ring.Radius), 0.01));
	}
	TestTrue(TEXT("No ring after the window"), BuildFrame(Provider, 1.0 + NoiseRingSeconds + 0.01).NoiseRings.IsEmpty());
	TestTrue(TEXT("No ring before the noise"), BuildFrame(Provider, 0.9).NoiseRings.IsEmpty());
	TestTrue(TEXT("The CVar switch turns rings off"), BuildFrame(Provider, 1.3, false).NoiseRings.IsEmpty());

	const FOverlayFrame Reached = BuildFrame(Provider, 1.0);
	const FOverlayFrame Unreached = BuildFrame(Provider, 5.0);
	const FColor Hearing = GetSenseColor(ESense::Hearing).ToFColor(true);
	auto IsNear = [](const FColor& Lhs, const FColor& Rhs) { return FMath::Abs(Lhs.R - Rhs.R) <= 1 && FMath::Abs(Lhs.G - Rhs.G) <= 1 && FMath::Abs(Lhs.B - Rhs.B) <= 1; };
	TestTrue(TEXT("A noise that a detector heard is drawn in the hearing color"), Reached.NoiseRings.Num() == 1 && IsNear(Reached.NoiseRings[0].Color, Hearing));
	TestTrue(TEXT("A noise that nobody heard is drawn in another color"), Unreached.NoiseRings.Num() == 1 && !IsNear(Unreached.NoiseRings[0].Color, Hearing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionEngineNoiseCapTest, "UE.VersePerception.EngineNoise.Cap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionEngineNoiseCapTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::EngineNoiseTests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		for (int32 Index = 0; Index < 100; ++Index)
		{
			Provider.AppendEngineNoise(MakeNoise(1.0 + 0.001 * Index, 100.f + Index, 1, false, Instigator + Index));
		}
	}

	const FOverlayFrame Frame = BuildFrame(Provider, 1.2);
	TestEqual(TEXT("Rings are capped"), Frame.NoiseRings.Num(), MaxNoiseRings);
	TestTrue(TEXT("The newest ring comes first"), !Frame.NoiseRings.IsEmpty() && FMath::IsNearlyEqual(Frame.NoiseRings[0].Age, 0.101, 1e-6)
		&& Frame.NoiseRings[0].Age < Frame.NoiseRings.Last().Age);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionEngineNoiseHeardBySelectedTest, "UE.VersePerception.EngineNoise.HeardBySelected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionEngineNoiseHeardBySelectedTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::EngineNoiseTests;

	// The detector hears a noise at 1.0 s. A second noise at 1.05 s from another instigator reaches nobody.
	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendEngineNoise(MakeNoise(1.0, 500.f));
		Provider.AppendEngineNoise(MakeNoise(1.05, 500.f, 0, false, Instigator + 1));
		FDetectionPayload Payload;
		Payload.Position = NoiseLocation;
		Payload.Value = 60.f;
		Provider.AppendTransition(1.0, Detector, StandIn, Instigator, ESense::Hearing, EState::Instant, false, Payload);
	}

	auto BuildSelected = [&Provider](uint64 SelectedId)
	{
		FOverlayFrame Frame;
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		BuildOverlayFrame(Provider, 1.2, [](uint64) { return true; }, [](uint64 ObjectId) { return NameById(ObjectId); }, Frame, true,
			[SelectedId](uint64 ObjectId) { return ObjectId == SelectedId; });
		return Frame;
	};
	const FOverlayFrame DetectorSelected = BuildSelected(Detector);
	TestTrue(TEXT("A selected detector shows the ripple of the noise it heard"), DetectorSelected.NoiseRings.Num() == 1 && FMath::IsNearlyEqual(DetectorSelected.NoiseRings[0].Age, 0.2, 1e-6));
	TestTrue(TEXT("Another entity's selection shows neither ripple"), BuildSelected(Detector + 100).NoiseRings.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionEngineNoiseRippleSlotsTest, "UE.VersePerception.EngineNoise.RippleSlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionEngineNoiseRippleSlotsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::EngineNoiseTests;

	// One instigator makes a noise every 30 ms from 1.005 s to 1.275 s, in the slots that start at 1.0 s and 1.25 s. Only the noise at 1.125 s is heard.
	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		for (int32 Index = 0; Index < 10; ++Index)
		{
			Provider.AppendEngineNoise(MakeNoise(1.005 + 0.03 * Index, 600.f, Index == 4 ? 1 : 0));
		}
		Provider.AppendEngineNoise(MakeNoise(1.1, 900.f, 1, false, Instigator + 1));
	}

	const FColor Hearing = GetSenseColor(ESense::Hearing).ToFColor(true);
	const FOverlayFrame Frame = BuildFrame(Provider, 1.3);
	TestEqual(TEXT("Each instigator draws one ripple per slot"), Frame.NoiseRings.Num(), 3);
	const FNoiseRingDrawData* Heard = Frame.NoiseRings.FindByPredicate([](const FNoiseRingDrawData& Ring) { return FMath::IsNearlyEqual(Ring.Age, 0.175, 1e-6); });
	TestTrue(TEXT("A slot with a heard noise draws that noise, in the hearing color"), Heard != nullptr && Heard->Color.R == Hearing.R && Heard->Color.B == Hearing.B);
	const FNoiseRingDrawData* Newest = Frame.NoiseRings.FindByPredicate([](const FNoiseRingDrawData& Ring) { return FMath::IsNearlyEqual(Ring.Age, 0.025, 1e-6); });
	TestTrue(TEXT("A new slot starts a new ripple, drawn white when nobody heard it"), Newest != nullptr && Newest->Color.R == Newest->Color.G && Newest->Color.G == Newest->Color.B);

	const FOverlayFrame Later = BuildFrame(Provider, 1.4);
	const FNoiseRingDrawData* Grown = Later.NoiseRings.FindByPredicate([](const FNoiseRingDrawData& Ring) { return FMath::IsNearlyEqual(Ring.Age, 0.125, 1e-6); });
	TestTrue(TEXT("The same ripple keeps growing as the scrub time moves"), Newest != nullptr && Grown != nullptr && Grown->Radius > Newest->Radius);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionEngineNoiseDetailsTest, "UE.VersePerception.EngineNoise.Details",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionEngineNoiseDetailsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::EngineNoiseTests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendParticipantLabel(Instigator, TEXT("Player"));
		Provider.AppendParticipantLabel(StandIn, TEXT("Footsteps"));
		FDetectionPayload Payload;
		Payload.Value = 60.f;
		Provider.AppendTransition(1.0, Detector, StandIn, Instigator, ESense::Hearing, EState::Instant, false, Payload);
		Provider.AppendDelivery(1.0, Detector, StandIn, Receiver, /*SubscriptionId*/ 1, EState::Instant, true, false);
		Provider.AppendEngineNoise(MakeNoise(1.0, 800.f));
		Provider.AppendEngineNoise(MakeNoise(2.0, 900.f, 1, true));
		Provider.AppendTransition(2.0, Detector, StandIn, Instigator, ESense::Hearing, EState::Instant, false, Payload);
		Provider.AppendTransition(3.0, Detector, StandIn, Instigator, ESense::Hearing, EState::Instant, false, Payload);
	}

	TraceServices::FProviderReadScopeLock ReadScope(Provider);
	auto ResolveName = [](uint64 ObjectId) { return NameById(ObjectId); };

	FDetectorDetails Details;
	BuildDetectorDetails(Provider, Detector, {}, 5.0, ResolveName, Details);
	auto HasEvent = [&Details](const TCHAR* Text) { return Details.RecentEvents.ContainsByPredicate([Text](const FDetailsEvent& Event) { return Event.Text.ToString().Contains(Text); }); };
	TestTrue(TEXT("A noise whose transition came first names its reach"), HasEvent(TEXT("engine noise from Player, reach 800 cm")));
	TestTrue(TEXT("A default reach is marked"), HasEvent(TEXT("engine noise from Player, reach 900 cm (default reach)")));
	TestTrue(TEXT("An Instant without a noise was emitted by Verse"), HasEvent(TEXT("emitted by Verse")));

	FTimelineRow Row;
	BuildEmitterTimeline(Provider, Detector, StandIn, 0.0, 10.0, 10.0, ResolveName, Row);
	TestTrue(TEXT("The emitter row's Instant point names the reach"), Row.Points.ContainsByPredicate([](const FTimelinePoint& Point)
		{ return Point.Time == 1.0 && Point.Type.ToString().Contains(TEXT("reach 800 cm")); }));

	FReceiverDetails ReceiverDetails;
	BuildReceiverDetails(Provider, Receiver, FReceiverDetailsFilter(), 5.0, ResolveName, ReceiverDetails);
	TestTrue(TEXT("The receiver's delivery names the reach"), ReceiverDetails.RecentDeliveries.Num() == 1
		&& ReceiverDetails.RecentDeliveries[0].Text.ToString().Contains(TEXT("engine noise from Player, reach 800 cm")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
