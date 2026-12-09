// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "PerceptionRewindOverlay.h"
#include "PerceptionTraceProvider.h"
#include "PerceptionTraceTimeline.h"

namespace UE::VersePerception::Editor::OverlayTests
{
	/** Sight detector id. */
	constexpr uint64 Detector = 10;

	/** Emitter the detector sees. */
	constexpr uint64 SeenEmitter = 20;

	/** Emitter nothing detects. */
	constexpr uint64 IdleEmitter = 21;

	/** Entity the seen emitter's detections attribute to. */
	constexpr uint64 SeenEntity = 30;

	/** Location of the seen emitter. */
	const FVector SeenLocation(100.0, 0.0, 0.0);

	/** Location of the idle emitter. */
	const FVector IdleLocation(0.0, 100.0, 0.0);

	/** A detector at the origin with a cone, a labelled emitter it sees from 1 s to 2 s at clarity 0.85, and an unlabelled idle emitter. */
	void Populate(FPerceptionTraceProvider& Provider)
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendParticipantLabel(Detector, TEXT("Guard"));
		Provider.AppendParticipantLabel(SeenEmitter, TEXT("Target"));
		Provider.AppendPose(0.0, Detector, FVector::ZeroVector, FQuat::Identity);
		Provider.AppendPose(0.0, SeenEmitter, SeenLocation, FQuat::Identity);
		Provider.AppendPose(0.0, IdleEmitter, IdleLocation, FQuat::Identity);
		Provider.AppendSightCone(0.0, Detector, 0.5f, 0.6f, 500.f, 600.f, 0.f);

		FDetectionPayload Payload;
		Payload.Position = SeenLocation;
		Payload.Value = 0.85f;
		Provider.AppendTransition(1.0, Detector, SeenEmitter, SeenEntity, ESense::Sight, EState::Active, false, Payload);
		Provider.AppendTransition(2.0, Detector, SeenEmitter, SeenEntity, ESense::Sight, EState::Inactive, false, Payload);
	}

	/** The overlay at ScrubTime, with every object alive and unlabelled objects named by id. */
	FOverlayFrame Build(const FPerceptionTraceProvider& Provider, double ScrubTime)
	{
		FOverlayFrame Frame;
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		BuildOverlayFrame(Provider, ScrubTime, [](uint64) { return true; }, [](uint64 ObjectId) { return FString::Printf(TEXT("Object %llu"), ObjectId); }, Frame);
		return Frame;
	}

	/** The marker at Location, or null. */
	const FMarkerDrawData* FindMarker(const FOverlayFrame& Frame, const FVector& Location)
	{
		return Frame.Markers.FindByPredicate([&Location](const FMarkerDrawData& Marker) { return Marker.Location == Location; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionRewindOverlayActiveTest, "UE.VersePerception.Overlay.ActiveDetection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionRewindOverlayActiveTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::OverlayTests;

	FPerceptionTraceProvider Provider;
	Populate(Provider);
	const FOverlayFrame Frame = Build(Provider, 1.5);

	TestTrue(TEXT("A cone whose detector detects something is alert"), Frame.Cones.Num() == 1 && Frame.Cones[0].bAlert);

	const FColor SightColor = GetSenseColor(ESense::Sight).ToFColor(true);
	const FMarkerDrawData* Seen = FindMarker(Frame, SeenLocation);
	const FMarkerDrawData* Idle = FindMarker(Frame, IdleLocation);
	TestTrue(TEXT("A detected emitter is ringed in the sense color"), Seen != nullptr && Seen->RingRadius > 0.f && Seen->Color == SightColor);
	TestTrue(TEXT("An idle emitter keeps a small unringed marker"), Idle != nullptr && Idle->RingRadius == 0.f && Seen != nullptr && Idle->Size < Seen->Size);

	const FLineDrawData* Line = Frame.Lines.FindByPredicate([](const FLineDrawData& Candidate) { return Candidate.End == SeenLocation; });
	TestTrue(TEXT("An active detection draws a thick solid line from the detector"), Line != nullptr && Line->Start == FVector::ZeroVector && Line->Thickness > 0.f && !Line->bDashed && Line->Color == SightColor);

	const FOverlayLabel* DetectorLabel = Frame.Labels.FindByPredicate([](const FOverlayLabel& Label) { return Label.bAbove; });
	TestTrue(TEXT("An alert detector is labelled above with its label and sense"), DetectorLabel != nullptr && DetectorLabel->Location == FVector::ZeroVector
		&& DetectorLabel->Lines.Num() == 1 && DetectorLabel->Lines[0].Contains(TEXT("Guard")) && DetectorLabel->Lines[0].Contains(TEXT("Sight")));

	const FOverlayLabel* EmitterLabel = Frame.Labels.FindByPredicate([](const FOverlayLabel& Label) { return !Label.bAbove; });
	TestTrue(TEXT("A detected emitter shows its state then its label"), EmitterLabel != nullptr && EmitterLabel->Location == SeenLocation
		&& EmitterLabel->Lines.Num() == 2 && EmitterLabel->Lines[0] == DescribeActiveDetection(ESense::Sight, 0.85f).ToString() && EmitterLabel->Lines[1] == TEXT("Target"));
	TestEqual(TEXT("Only the alert detector and the detected emitter are labelled"), Frame.Labels.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionRewindOverlayIdleTest, "UE.VersePerception.Overlay.Idle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionRewindOverlayIdleTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::OverlayTests;

	FPerceptionTraceProvider Provider;
	Populate(Provider);

	const FOverlayFrame Before = Build(Provider, 0.5);
	TestTrue(TEXT("A cone is not alert before its detector detects anything"), Before.Cones.Num() == 1 && !Before.Cones[0].bAlert);
	TestTrue(TEXT("Nothing is ringed before a detection"), !Before.Markers.ContainsByPredicate([](const FMarkerDrawData& Marker) { return Marker.RingRadius > 0.f; }));
	TestTrue(TEXT("Nothing is labelled before a detection"), Before.Labels.IsEmpty());
	TestTrue(TEXT("No line is drawn before a detection"), Before.Lines.IsEmpty());

	const FOverlayFrame JustEnded = Build(Provider, 2.5);
	TestTrue(TEXT("A cone stops being alert after the Inactive"), JustEnded.Cones.Num() == 1 && !JustEnded.Cones[0].bAlert);
	TestTrue(TEXT("A recently ended detection draws a thin dashed line"), JustEnded.Lines.Num() == 1 && JustEnded.Lines[0].bDashed && JustEnded.Lines[0].Thickness == 0.f);
	TestTrue(TEXT("A recently ended detection is not labelled"), JustEnded.Labels.IsEmpty());

	const FOverlayFrame Later = Build(Provider, 3.5);
	TestTrue(TEXT("An ended detection's line fades after a second"), Later.Lines.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionRewindOverlayFallbackTest, "UE.VersePerception.Overlay.LabelFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionRewindOverlayFallbackTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::OverlayTests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		FDetectionPayload Payload;
		Payload.Position = SeenLocation;
		Payload.Value = 62.f;
		Provider.AppendTransition(1.0, Detector, SeenEmitter, SeenEntity, ESense::Hearing, EState::Active, false, Payload);
	}

	const FOverlayFrame Frame = Build(Provider, 1.5);
	const FOverlayLabel* EmitterLabel = Frame.Labels.FindByPredicate([](const FOverlayLabel& Label) { return !Label.bAbove; });
	TestTrue(TEXT("An emitter without a pose is labelled at the recorded position"), EmitterLabel != nullptr && EmitterLabel->Location == SeenLocation);
	TestTrue(TEXT("An unlabelled emitter falls back to the resolver's name"), EmitterLabel != nullptr && EmitterLabel->Lines.Num() == 2
		&& EmitterLabel->Lines[0] == DescribeActiveDetection(ESense::Hearing, 62.f).ToString()
		&& EmitterLabel->Lines[1] == FString::Printf(TEXT("Object %llu"), SeenEmitter));
	TestTrue(TEXT("A hearing state reads in decibels"), DescribeActiveDetection(ESense::Hearing, 62.f).ToString().EndsWith(TEXT(" dB")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionRewindOverlaySelectionTest, "UE.VersePerception.Overlay.Selection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionRewindOverlaySelectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::OverlayTests;

	// A second detector with its own cone and no detections.
	constexpr uint64 OtherDetector = 11;
	const FVector OtherLocation(0.0, -300.0, 0.0);
	FPerceptionTraceProvider Provider;
	Populate(Provider);
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendPose(0.0, OtherDetector, OtherLocation, FQuat::Identity);
		Provider.AppendSightCone(0.0, OtherDetector, 0.5f, 0.6f, 500.f, 600.f, 0.f);
	}

	auto BuildSelected = [&Provider](double ScrubTime, uint64 SelectedId)
	{
		FOverlayFrame Frame;
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		BuildOverlayFrame(Provider, ScrubTime, [](uint64) { return true; }, [](uint64 ObjectId) { return FString::Printf(TEXT("Object %llu"), ObjectId); }, Frame, true,
			[SelectedId](uint64 ObjectId) { return ObjectId == SelectedId; });
		return Frame;
	};

	const FOverlayFrame All = Build(Provider, 1.5);
	TestEqual(TEXT("Without a selection every cone draws"), All.Cones.Num(), 2);

	const FOverlayFrame OtherSelected = BuildSelected(1.5, OtherDetector);
	TestEqual(TEXT("Only the selected detector's cone draws"), OtherSelected.Cones.Num(), 1);
	TestTrue(TEXT("Only the selected entity's marker draws"), OtherSelected.Markers.Num() == 1 && OtherSelected.Markers[0].Location == OtherLocation);
	if (TestEqual(TEXT("An active line the selection is not part of still draws"), OtherSelected.Lines.Num(), 1))
	{
		TestTrue(TEXT("That line is dimmed"), OtherSelected.Lines[0].Color != GetSenseColor(ESense::Sight).ToFColor(true));
	}
	TestTrue(TEXT("Detections the selection is not part of are not labelled"), OtherSelected.Labels.IsEmpty());

	const FOverlayFrame TargetSelected = BuildSelected(1.5, SeenEmitter);
	TestTrue(TEXT("Another detector's cone does not draw for a selected target"), TargetSelected.Cones.IsEmpty());
	TestTrue(TEXT("A line to the selected target draws at full strength"), TargetSelected.Lines.Num() == 1
		&& TargetSelected.Lines[0].Color == GetSenseColor(ESense::Sight).ToFColor(true));
	TestEqual(TEXT("The detector and the selected target are labelled"), TargetSelected.Labels.Num(), 2);
	TestTrue(TEXT("A recently ended line the selection is not part of does not draw"), BuildSelected(2.5, OtherDetector).Lines.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionRewindOverlayLabelStackTest, "UE.VersePerception.Overlay.LabelStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionRewindOverlayLabelStackTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::OverlayTests;

	// A hearing detector at the sight detector's location hears something while the sight detector sees its target.
	constexpr uint64 HearingDetector = 12;
	FPerceptionTraceProvider Provider;
	Populate(Provider);
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendPose(0.0, HearingDetector, FVector::ZeroVector, FQuat::Identity);
		FDetectionPayload Payload;
		Payload.Position = SeenLocation;
		Payload.Value = 62.f;
		Provider.AppendTransition(1.4, HearingDetector, SeenEmitter, SeenEntity, ESense::Hearing, EState::Instant, false, Payload);
	}

	const FOverlayFrame Frame = Build(Provider, 1.5);
	TArray<const FOverlayLabel*> Above;
	for (const FOverlayLabel& Label : Frame.Labels)
	{
		if (Label.bAbove)
		{
			Above.Add(&Label);
		}
	}
	if (TestEqual(TEXT("Both detectors are labelled"), Above.Num(), 2))
	{
		TestEqual(TEXT("The first label sits at the location"), Above[0]->StackedLines, 0);
		TestEqual(TEXT("The second label is stacked above the first"), Above[1]->StackedLines, Above[0]->Lines.Num());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerceptionRewindOverlayHeardTest, "UE.VersePerception.Overlay.Heard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPerceptionRewindOverlayHeardTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::OverlayTests;

	FPerceptionTraceProvider Provider;
	{
		TraceServices::FProviderEditScopeLock EditScope(Provider);
		Provider.AppendParticipantLabel(Detector, TEXT("Guard"));
		Provider.AppendParticipantLabel(SeenEntity, TEXT("Runner"));
		Provider.AppendPose(0.0, Detector, FVector::ZeroVector, FQuat::Identity);
		FDetectionPayload Payload;
		Payload.Position = SeenLocation;
		Payload.Value = 62.f;
		Provider.AppendTransition(1.0, Detector, SeenEmitter, SeenEntity, ESense::Hearing, EState::Instant, false, Payload);
	}

	const FOverlayFrame Frame = Build(Provider, 1.2);
	TestEqual(TEXT("A detector that heard something draws one pulse"), Frame.HeardPulses.Num(), 1);
	TestTrue(TEXT("The pulse is at the detector, in the hearing color"), Frame.HeardPulses.Num() == 1 && Frame.HeardPulses[0].Location == FVector::ZeroVector
		&& Frame.HeardPulses[0].Color.B == GetSenseColor(ESense::Hearing).ToFColor(true).B && Frame.HeardPulses[0].Color.A < 255);
	TestTrue(TEXT("No line is drawn to what was heard"), Frame.Lines.IsEmpty());
	const FOverlayLabel* DetectorLabel = Frame.Labels.FindByPredicate([](const FOverlayLabel& Label) { return Label.bAbove; });
	TestTrue(TEXT("The detector's label names what it heard"), DetectorLabel != nullptr && DetectorLabel->Lines.Num() == 2
		&& DetectorLabel->Lines[1].Contains(TEXT("Runner")) && DetectorLabel->Lines[1].Contains(TEXT(" dB")));
	TestTrue(TEXT("The pulse and label are gone after their window"), Build(Provider, 1.0 + HeardSeconds + 0.01).HeardPulses.IsEmpty()
		&& Build(Provider, 1.0 + HeardSeconds + 0.01).Labels.IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
