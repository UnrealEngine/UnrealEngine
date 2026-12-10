// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityFrameCache.h"
#include "Containers/Map.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AnimParity::FrameCacheTests
{
	constexpr float Tolerance = 1.e-3f;
	constexpr uint64 BaselineComponentId = 1;
	constexpr uint64 CandidateComponentId = 2;
	constexpr uint64 MeshId = 10;
	constexpr double FrameSeconds = 0.1;
	constexpr int32 FrameCount = 4;
	constexpr double NothingSettled = -1.0;
	constexpr double EverythingSettled = 100.0;

	/** Traced poses by component and frame counter, standing in for the animation provider. */
	struct FFakeTrace
	{
		TArray<FAnimParityFrameMarker> Markers;
		TMap<TPair<uint64, uint16>, TArray<FTransform>> Poses;
		TArray<int32> Parents;

		FFakeTrace()
		{
			for (int32 Frame = 0; Frame < FrameCount; ++Frame)
			{
				FAnimParityFrameMarker& Marker = Markers.AddDefaulted_GetRef();
				Marker.ProfileTime = Frame * FrameSeconds;
				Marker.BaselineComponentId = BaselineComponentId;
				Marker.CandidateComponentId = CandidateComponentId;
				Marker.FrameCounter = static_cast<uint16>(Frame);
			}
		}

		/** Both sides trace a two-bone chain whose root sits at the given offsets on the frame. */
		void AddFrame(uint16 InFrame, const FVector& InBaselineRoot, const FVector& InCandidateRoot)
		{
			const FVector ChildOffset(10.0, 0.0, 0.0);
			Poses.Add({ BaselineComponentId, InFrame }, { FTransform(InBaselineRoot), FTransform(InBaselineRoot + ChildOffset) });
			Poses.Add({ CandidateComponentId, InFrame }, { FTransform(InCandidateRoot), FTransform(InCandidateRoot + ChildOffset) });
		}

		TArray<FAnimParityFrameResult> Read(Editor::FAnimParityFrameCache& InCache, double InStart, double InEnd, double InSettledTime) const
		{
			TArray<FAnimParityFrameResult> Results;
			auto ReadPose = [this](uint64 InComponentId, const FAnimParityFrameMarker& InMarker, uint64& OutMeshId, TArray<FTransform>& OutPose)
			{
				const TArray<FTransform>* const Pose = Poses.Find({ InComponentId, InMarker.FrameCounter });
				if (Pose == nullptr)
				{
					return false;
				}
				OutMeshId = MeshId;
				OutPose = *Pose;
				return true;
			};
			auto FindParents = [this](uint64 InMeshId) { return TConstArrayView<int32>(Parents); };
			InCache.Enumerate(Markers, InStart, InEnd, InSettledTime, ReadPose, FindParents, [&Results](const FAnimParityFrameResult& InResult) { Results.Add(InResult); });
			return Results;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityFrameCacheSettlingTest, "System.Animation.AnimParity.FrameCache.SettlingFramesHealWhenPosesArrive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityFrameCacheSettlingTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::FrameCacheTests;

	FFakeTrace Trace;
	Editor::FAnimParityFrameCache Cache;
	Trace.AddFrame(0, FVector::ZeroVector, FVector::ZeroVector);

	// Only frame 0 has its poses yet, and nothing is settled, so nothing is kept.
	TArray<FAnimParityFrameResult> Early = Trace.Read(Cache, 0.0, EverythingSettled, NothingSettled);
	TestEqual(TEXT("Frames returned early"), Early.Num(), FrameCount);
	TestFalse(TEXT("Frame 1 unpaired early"), Early.Num() > 1 && Early[1].bPaired);
	TestEqual(TEXT("Frames cached early"), Cache.GetNumCached(), 0);

	for (uint16 Frame = 1; Frame < FrameCount; ++Frame)
	{
		Trace.AddFrame(Frame, FVector::ZeroVector, FVector::ZeroVector);
	}

	TArray<FAnimParityFrameResult> Late = Trace.Read(Cache, 0.0, EverythingSettled, EverythingSettled);
	TestEqual(TEXT("Frames returned late"), Late.Num(), FrameCount);
	TestTrue(TEXT("Frame 1 paired once its poses arrived"), Late.Num() > 1 && Late[1].bPaired);
	TestEqual(TEXT("Frames cached once settled"), Cache.GetNumCached(), FrameCount);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityFrameCacheRangeTest, "System.Animation.AnimParity.FrameCache.RangePicksTheFrameInside",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityFrameCacheRangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::FrameCacheTests;

	FFakeTrace Trace;
	for (uint16 Frame = 0; Frame < FrameCount; ++Frame)
	{
		Trace.AddFrame(Frame, FVector::ZeroVector, FVector::ZeroVector);
	}

	// A game frame's range holds exactly the marker of that frame, both from the cache and while settling.
	const double FrameStart = 2.0 * FrameSeconds - 0.01;
	const double FrameEnd = 2.0 * FrameSeconds + 0.01;
	for (const double SettledTime : { EverythingSettled, NothingSettled })
	{
		Editor::FAnimParityFrameCache Cache;
		TArray<FAnimParityFrameResult> Results = Trace.Read(Cache, FrameStart, FrameEnd, SettledTime);
		TestEqual(TEXT("Frames in range"), Results.Num(), 1);
		TestTrue(TEXT("The frame inside the range"), Results.Num() == 1 && Results[0].Marker.FrameCounter == 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityFrameCacheRootDeltaTest, "System.Animation.AnimParity.FrameCache.RootDeltaCarriesIntoSettlingFrames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityFrameCacheRootDeltaTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::FrameCacheTests;

	// The Baseline root moves 2 cm a frame and the Candidate root 3 cm, so each frame's root deltas differ by 1 cm.
	FFakeTrace Trace;
	for (uint16 Frame = 0; Frame < FrameCount; ++Frame)
	{
		Trace.AddFrame(Frame, FVector(2.0 * Frame, 0.0, 0.0), FVector(3.0 * Frame, 0.0, 0.0));
	}

	// Frames 0 and 1 settle; frame 2 is measured from frame 1's cached roots.
	const double SettledTime = 1.5 * FrameSeconds;
	Editor::FAnimParityFrameCache Cache;
	TArray<FAnimParityFrameResult> Results = Trace.Read(Cache, 0.0, EverythingSettled, SettledTime);
	TestEqual(TEXT("Frames cached"), Cache.GetNumCached(), 2);
	TestEqual(TEXT("First frame has no root delta"), Results[0].Pose.RootDeltaTranslationErrorCm, 0.0f, Tolerance);
	TestEqual(TEXT("Cached frame root delta"), Results[1].Pose.RootDeltaTranslationErrorCm, 1.0f, Tolerance);
	TestEqual(TEXT("Settling frame root delta"), Results[2].Pose.RootDeltaTranslationErrorCm, 1.0f, Tolerance);
	TestEqual(TEXT("Settling frame after it"), Results[3].Pose.RootDeltaTranslationErrorCm, 1.0f, Tolerance);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityFrameCacheParentsTest, "System.Animation.AnimParity.FrameCache.LocalSpaceFollowsTracedParents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityFrameCacheParentsTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::FrameCacheTests;

	FFakeTrace Trace;
	for (uint16 Frame = 0; Frame < FrameCount; ++Frame)
	{
		Trace.AddFrame(Frame, FVector::ZeroVector, FVector::ZeroVector);
	}

	Editor::FAnimParityFrameCache Cache;
	TArray<FAnimParityFrameResult> Before = Trace.Read(Cache, 0.0, EverythingSettled, NothingSettled);
	TestFalse(TEXT("No local space before the hierarchy is traced"), Before[0].Pose.bHasLocalSpace);

	Trace.Parents = { INDEX_NONE, 0 };
	TArray<FAnimParityFrameResult> After = Trace.Read(Cache, 0.0, EverythingSettled, EverythingSettled);
	TestTrue(TEXT("Local space once the hierarchy is traced"), After[0].Pose.bHasLocalSpace);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
