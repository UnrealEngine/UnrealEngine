// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Skinning/AnimSequenceTransformProvider.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimSequenceTransformProviderBoundsFitTrackerTest,
	"System.Renderer.AnimSequenceTransformProvider.BoundsFitTracker",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAnimSequenceTransformProviderBoundsFitTrackerTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimSequenceTransformProvider;

	FBoundsFitTracker Tracker;
	Tracker.Reset(2, false, 10u);
	Tracker.Reset(2, true, 11u);
	TestEqual(TEXT("Both variants are pending"), Tracker.GetNumPending(), 2u);
	TestTrue(TEXT("Primary is active"), Tracker.IsActive(2, false));
	TestTrue(TEXT("Opposite is active"), Tracker.IsActive(2, true));
	TestNull(TEXT("Variants size independently"), Tracker.Find(3, true));

	Tracker.Reset(2, true, 11u);
	TestEqual(TEXT("Resetting to the same generation is a no-op"), Tracker.GetNumPending(), 2u);

	TestFalse(TEXT("Passes that are not in flight are ignored"), Tracker.CompletePass(2, false, 10u, 1u, true));

	FBoundsFitState* Primary = Tracker.Find(2, false);
	FBoundsFitState* Opposite = Tracker.Find(2, true);
	if (!TestNotNull(TEXT("Primary state exists"), Primary) || !TestNotNull(TEXT("Opposite state exists"), Opposite))
	{
		return false;
	}

	Primary->Stage = EBoundsFitStage::InFlight;
	Opposite->Stage = EBoundsFitStage::InFlight;
	TestFalse(TEXT("Generation mismatch is ignored"), Tracker.CompletePass(2, true, 10u, 1u, true));
	TestFalse(TEXT("Coarse pass refines"), Tracker.CompletePass(2, true, 11u, 4u, true));
	TestTrue(TEXT("Refining opposite stays active"), Tracker.IsActive(2, true) && Opposite->Stage == EBoundsFitStage::Refining);
	TestEqual(TEXT("Refining keeps the fit pending"), Tracker.GetNumPending(), 2u);

	TestTrue(TEXT("Final primary pass completes"), Tracker.CompletePass(2, false, 10u, 1u, true));
	TestFalse(TEXT("Completed primary is inactive"), Tracker.IsActive(2, false));
	TestTrue(TEXT("Opposite is unaffected by primary completion"), Tracker.IsActive(2, true));
	TestEqual(TEXT("Primary completion releases one pending fit"), Tracker.GetNumPending(), 1u);

	Opposite->Stage = EBoundsFitStage::InFlight;
	TestTrue(TEXT("Rejected shapes complete the fit"), Tracker.CompletePass(2, true, 11u, 2u, false));
	TestEqual(TEXT("All fits released"), Tracker.GetNumPending(), 0u);

	Tracker.Reset(2, true, 12u);
	Tracker.Reset(2, true, 0u);
	TestEqual(TEXT("Releasing an unfinished fit releases its pending count"), Tracker.GetNumPending(), 0u);
	TestFalse(TEXT("Released variant is inactive"), Tracker.IsActive(2, true));

	Tracker.Reset(0, false, 20u);
	Tracker.Reset(0, false, 21u);
	TestEqual(TEXT("Replacing a pending generation does not leak"), Tracker.GetNumPending(), 1u);
	Tracker.Reset(-1, true, 30u);
	TestEqual(TEXT("Negative slots are ignored"), Tracker.GetNumPending(), 1u);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimSequenceTransformProviderMirrorBoundsVariantTest,
	"System.Renderer.AnimSequenceTransformProvider.MirrorBoundsVariant",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAnimSequenceTransformProviderMirrorBoundsVariantTest::RunTest(const FString& Parameters)
{
	using UE::AnimSequenceTransformProvider::SelectMirrorBoundsVariant;

	int32 Primary0 = 0;
	int32 Primary1 = 1;
	int32 Opposite0 = 10;
	TArray<int32*> Records = { &Primary0, &Primary1 };
	TArray<int32*> OppositeRecords = { &Opposite0, nullptr };
	TArray<int32*> NoOppositeRecords;

	TestTrue(TEXT("Unmirrored track uses the authored variant"), SelectMirrorBoundsVariant<int32>(Records, OppositeRecords, 0, false) == &Primary0);
	TestTrue(TEXT("Pose mirroring selects the opposite variant"), SelectMirrorBoundsVariant<int32>(Records, OppositeRecords, 0, true) == &Opposite0);
	TestNull(TEXT("Unacquired opposite variant falls back"), SelectMirrorBoundsVariant<int32>(Records, OppositeRecords, 1, true));
	TestNull(TEXT("Opposite variant falls back without pose mirroring storage"), SelectMirrorBoundsVariant<int32>(Records, NoOppositeRecords, 1, true));
	TestTrue(TEXT("Authored variant is unaffected by missing opposite storage"), SelectMirrorBoundsVariant<int32>(Records, NoOppositeRecords, 1, false) == &Primary1);

	return true;
}

#endif
