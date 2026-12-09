// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PerceptionTraceProvider.h"
#include "TraceServices/AnalysisService.h"
#include "TraceServices/ITraceServicesModule.h"
#include "TraceServices/Model/AnalysisSession.h"

DEFINE_LOG_CATEGORY_STATIC(LogPerceptionTraceFileTest, Log, All);

/** Ignores log errors and warnings, which other trace analyzers raise for recordings unrelated to perception. */
class FPerceptionTraceFileTestBase : public FAutomationTestBase
{
public:
	using FAutomationTestBase::FAutomationTestBase;

	//~ Begin FAutomationTestBase Interface
	virtual bool SuppressLogErrors() override { return true; }
	virtual bool SuppressLogWarnings() override { return true; }
	//~ End FAutomationTestBase Interface
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPerceptionTraceAnalyzeFileTest, FPerceptionTraceFileTestBase, "UE.VersePerception.Trace.AnalyzeFile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPerceptionTraceAnalyzeFileTest::RunTest(const FString& Parameters)
{
	using namespace UE::VersePerception::Editor;

	// The recording to read comes from the command line, so a scripted run can check what a session recorded.
	FString TracePath;
	if (!FParse::Value(FCommandLine::Get(), TEXT("VersePerceptionTraceFile="), TracePath))
	{
		AddInfo(TEXT("No -VersePerceptionTraceFile= given; nothing to analyze."));
		return true;
	}
	if (!TestTrue(FString::Printf(TEXT("Trace file %s exists"), *TracePath), FPaths::FileExists(TracePath)))
	{
		return false;
	}

	ITraceServicesModule& TraceServicesModule = FModuleManager::LoadModuleChecked<ITraceServicesModule>("TraceServices");
	const TSharedPtr<TraceServices::IAnalysisService> AnalysisService = TraceServicesModule.GetAnalysisService();
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = AnalysisService.IsValid() ? AnalysisService->Analyze(*TracePath) : nullptr;
	if (!TestTrue(TEXT("Analysis session created"), Session.IsValid()))
	{
		return false;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
	const FPerceptionTraceProvider* Provider = Session->ReadProvider<FPerceptionTraceProvider>(FPerceptionTraceProvider::ProviderName);
	if (!TestNotNull(TEXT("Perception provider registered"), Provider))
	{
		return false;
	}

	TraceServices::FProviderReadScopeLock ProviderReadScope(*Provider);
	int32 DetectorsBySense[4] = {};
	int32 Detectors = 0;
	int32 Spans = 0;
	int32 OpenSpans = 0;
	int32 Instants = 0;
	int32 DeliverySpans = 0;
	int32 Delivered = 0;
	int32 Filtered = 0;
	int32 OffersWithPayload = 0;
	int32 OffersWithoutPayload = 0;
	Provider->EnumerateDetectors([&](uint64 DetectorId, const FDetectorRecord& Detector)
	{
		++Detectors;
		if (Detector.Sense.IsSet())
		{
			++DetectorsBySense[static_cast<int32>(Detector.Sense.GetValue()) % UE_ARRAY_COUNT(DetectorsBySense)];
		}
		Spans += Detector.Spans.Num();
		OpenSpans += Detector.OpenSpans.Num();
		Instants += Detector.Instants.Num();
		DeliverySpans += Detector.DeliverySpans.Num();
		for (const FDeliveryDecision& Decision : Detector.Decisions)
		{
			++(Decision.bDelivered ? Delivered : Filtered);
			if (Decision.State != EState::Inactive)
			{
				++(Decision.Payload.IsSet() ? OffersWithPayload : OffersWithoutPayload);
			}
		}
	});

	int32 Participants = 0;
	int32 Poses = 0;
	int32 Cones = 0;
	int32 Volumes = 0;
	Provider->EnumerateParticipants([&](uint64 ObjectId, const FParticipantRecord& Participant)
	{
		++Participants;
		Poses += Participant.Poses.Num();
		Cones += Participant.Cones.Num();
		Volumes += Participant.Volumes.Num();
	});

	int32 AwarenessReceivers = 0;
	int32 AwarenessRecords = 0;
	int32 CustomSenseRecords = 0;
	int32 KnownAtEnd = 0;
	int32 DetectedSpans = 0;
	int32 ReceivedPoints = 0;
	int32 EntityForgets = 0;
	int32 Resets = 0;
	Provider->EnumerateAwarenessReceivers([&](uint64 ReceiverId, const FAwarenessReceiverRecord& Receiver)
	{
		++AwarenessReceivers;
		AwarenessRecords += Receiver.Records.Num();
		KnownAtEnd += Receiver.OpenRecords.Num();
		EntityForgets += Receiver.EntityForgets.Num();
		Resets += Receiver.Resets.Num();
		for (const FAwarenessRecord& Record : Receiver.Records)
		{
			CustomSenseRecords += Record.Sense.IsSet() ? 0 : 1;
			DetectedSpans += Record.DetectedSpans.Num();
			ReceivedPoints += Record.Received.Num();
		}
	});

	int32 EngineNoises = 0;
	int32 EngineNoisesReached = 0;
	Provider->EnumerateEngineNoises(TNumericLimits<double>::Lowest(), TNumericLimits<double>::Max(), [&](const FEngineNoise& Noise)
	{
		++EngineNoises;
		EngineNoisesReached += Noise.DetectorsReached > 0 ? 1 : 0;
	});

	UE_LOGF(LogPerceptionTraceFileTest, Display,
		"%ls: detectors %d (sight %d, hearing %d, touch %d, spatial %d), spans %d (open at end %d), instants %d, "
		"delivery spans %d, decisions delivered %d filtered %d, Active or Instant offers with payload %d without %d, participants %d, poses %d, cones %d, volumes %d, "
		"awareness receivers %d, records %d (custom sense %d, known at end %d), detected spans %d, received %d, entity forgets %d, resets %d, engine noises %d (reached a detector %d)",
		*TracePath, Detectors, DetectorsBySense[0], DetectorsBySense[1], DetectorsBySense[2], DetectorsBySense[3],
		Spans, OpenSpans, Instants, DeliverySpans, Delivered, Filtered, OffersWithPayload, OffersWithoutPayload, Participants, Poses, Cones, Volumes,
		AwarenessReceivers, AwarenessRecords, CustomSenseRecords, KnownAtEnd, DetectedSpans, ReceivedPoints, EntityForgets, Resets, EngineNoises, EngineNoisesReached);

	TestTrue(TEXT("The recording holds at least one detector"), Detectors > 0);
	TestTrue(TEXT("The recording holds at least one detection"), Spans + Instants > 0);
	TestTrue(TEXT("Every Active or Instant offer carries the detection it delivered"), OffersWithoutPayload == 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
