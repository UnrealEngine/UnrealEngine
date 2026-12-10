// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Chaos/ChaosCache.h"
#include "Chaos/Real.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableCacheSchema.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "ChaosDeformable/DeformableSimulationProxy.h"
#include "ChaosDeformableBase/DeformableCacheFrame.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "Tests/DeformableEngineTestUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

// The record/playback below drives the UChaosCache through FDeformableCacheSchema with the exact calls the cache adapter makes without USD
// (Record_PostSolve, InitializeForPlayback, SetRestState): the editor adapter records particles to USD files instead, and the cache manager
// only steps through solver events that a manually ticked test world doesn't drive.
namespace UE::Chaos::Deformable::Private::CacheTests
{
	constexpr int32 NumRecordedFrames = 20;
	// Cached and simulated positions are the same solver floats written back through the same identity reference transform, this only absorbs float noise
	constexpr float PlaybackTolerance = 1.e-2f;

	float GetRecordTime(int32 Frame)
	{
		return (float)Frame * EngineTestUtils::DeltaTime;
	}

	/** Open the cache for record like AChaosCacheManager does. */
	FCacheUserToken BeginCacheRecord(UChaosCache& Cache, UDeformableAsset* Asset)
	{
		// The cache duplicates the component as its spawnable template, an unregistered one keeps the test world out of the duplicate
		UDeformableComponent* const Template = NewObject<UDeformableComponent>(GetTransientPackage());
		Template->SetAsset(Asset);
		return Cache.BeginRecord(Template, FGuid(), FTransform::Identity);
	}

	/** Record the component's current solver state, returns false when it isn't finite or there's no solver. */
	bool RecordCacheFrame(UChaosCache& Cache, const UDeformableComponent& Component, float Time)
	{
		const FDeformableSimulationProxy* const Proxy = Component.GetDeformableSimulationProxy();
		if (!Proxy || !Proxy->GetSolver())
		{
			return false;
		}
		FPendingFrameWrite PendingFrame;
		PendingFrame.Time = Time;
		// Same call as the adapter's non-USD Record_PostSolve, made once the step completed so that the game thread owns the solver
		const bool bAllFinite = ::Chaos::FDeformableCacheSchema::RecordPostSolve(*Proxy->GetSolver(), *Proxy, PendingFrame, Time);
		Cache.AddFrame_Concurrent(MoveTemp(PendingFrame));
		return bAllFinite;
	}

	bool RecordSingleFrameCache(UChaosCache& Cache, const UDeformableComponent& Component)
	{
		FCacheUserToken RecordToken = BeginCacheRecord(Cache, Component.GetAsset());
		if (!RecordToken.IsOpen())
		{
			return false;
		}
		const bool bAllFinite = RecordCacheFrame(Cache, Component, 0.f);
		Cache.EndRecord(RecordToken);
		return bAllFinite && ::Chaos::FDeformableCacheSchema::CacheIsValidForPlayback(&Cache);
	}

	FDeformableCacheFrame LoadSingleCacheFrame(UChaosCache& Cache, float Time)
	{
		FDeformableCacheFrame CacheFrame;
		FCacheUserToken PlaybackToken = Cache.BeginPlayback();
		if (PlaybackToken.IsOpen())
		{
			::Chaos::FDeformableCacheSchema::LoadCacheFrame(Cache, (::Chaos::FReal)Time, CacheFrame);
			Cache.EndPlayback(PlaybackToken);
		}
		return CacheFrame;
	}

	/** Apply a frame the way the adapter's scrub path (SetRestState) does, and return the written back positions. */
	TArray<FVector3f> ApplyCacheFrame(UDeformableComponent& Component, FDeformableCacheFrame&& CacheFrame)
	{
		FDeformableSimulationProxy* const Proxy = EngineTestUtils::GetMutableDeformableProxy(Component);
		if (!Proxy)
		{
			return TArray<FVector3f>();
		}
		Proxy->SetCacheFrame_GameThread(MoveTemp(CacheFrame));
		Proxy->PostSimulate_GameThread();
		return EngineTestUtils::GetDeformablePositions(Component);
	}

	/** Frame writing each cached index's grid start position plus Offset; NumPositions below the index count makes a corrupt frame. */
	FDeformableCacheFrame MakeOffsetCacheFrame(TConstArrayView<int32> CacheIndices, int32 NumPositions, const FVector& Offset)
	{
		FDeformableCacheFrame CacheFrame;
		CacheFrame.CacheIndices.Append(CacheIndices.GetData(), CacheIndices.Num());
		for (int32 CacheIndex = 0; CacheIndex < NumPositions; ++CacheIndex)
		{
			const int32 GridIndex = FMath::Abs(CacheIndices[CacheIndex]) % EngineTestUtils::NumParticles;
			CacheFrame.CachedPositions.Add(FVector(EngineTestUtils::GetGridStartPosition(GridIndex)) + Offset);
		}
		return CacheFrame;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableCacheRecordAndPlaybackTest, "ChaosDeformable.Cache.RecordAndPlayback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableCacheRecordAndPlaybackTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::CacheTests;
	using UE::Chaos::Deformable::FDeformableCacheFrame;
	using UE::Chaos::Deformable::FDeformableSimulationProxy;

	FDeformableTestScene Scene;
	if (!Scene.Initialize(*this))
	{
		return false;
	}
	UDeformableComponent& Recorder = Scene.GetComponent();

	const TStrongObjectPtr<UChaosCache> Cache(NewObject<UChaosCache>(GetTransientPackage()));
	FCacheUserToken RecordToken = BeginCacheRecord(*Cache, Recorder.GetAsset());
	UTEST_TRUE(TEXT("Cache opened for record"), RecordToken.IsOpen());

	TArray<TArray<FVector3f>> RecordedPositions;
	for (int32 Frame = 0; Frame < NumRecordedFrames; ++Frame)
	{
		Scene.Tick(1);
		UTEST_TRUE(FString::Printf(TEXT("Recorded frame %d is finite"), Frame), RecordCacheFrame(*Cache, Recorder, GetRecordTime(Frame)));
		RecordedPositions.Add(Scene.GetPositions());
		UTEST_EQUAL(FString::Printf(TEXT("Recorded frame %d particle count"), Frame), RecordedPositions.Last().Num(), NumParticles);
	}
	Cache->EndRecord(RecordToken);

	const float RecordedFall = GetPositionsCentroid(RecordedPositions[0]).Z - GetPositionsCentroid(RecordedPositions.Last()).Z;
	UTEST_TRUE(FString::Printf(TEXT("Recording captured the fall (%.1f cm, expected > 50 cm)"), RecordedFall), RecordedFall > 50.f);
	UTEST_TRUE(TEXT("Cache is valid for playback"), ::Chaos::FDeformableCacheSchema::CacheIsValidForPlayback(Cache.Get()));
	AddInfo(FString::Printf(TEXT("Recorded %d frames over %.3f s"), NumRecordedFrames, Cache->GetDuration()));

	UDeformableComponent* const Player = Scene.AddComponent(*this, Recorder.GetAsset());
	if (!Player)
	{
		return false;
	}
	Scene.Tick(1);  // Completes the initialization and leaves the first-frame reset behind
	FDeformableSimulationProxy* const PlayerProxy = GetMutableDeformableProxy(*Player);
	UTEST_NOT_NULL(TEXT("Player proxy"), PlayerProxy);
	// Same solver bypass as FDeformableComponentCacheAdapter::InitializeForPlayback
	PlayerProxy->GameThreadAccess().SetEnableSolver(false);

	FCacheUserToken PlaybackToken = Cache->BeginPlayback();
	UTEST_TRUE(TEXT("Cache opened for playback"), PlaybackToken.IsOpen());

	float MaxPlaybackError = 0.f;
	int32 MaxPlaybackErrorFrame = 0;
	for (int32 Frame = 0; Frame < NumRecordedFrames; ++Frame)
	{
		FDeformableCacheFrame CacheFrame;
		::Chaos::FDeformableCacheSchema::LoadCacheFrame(*Cache, (::Chaos::FReal)GetRecordTime(Frame), CacheFrame);
		UTEST_EQUAL(FString::Printf(TEXT("Cached frame %d particle count"), Frame), CacheFrame.CacheIndices.Num(), NumParticles);

		const float PlaybackError = GetMaxPositionDistance(ApplyCacheFrame(*Player, MoveTemp(CacheFrame)), RecordedPositions[Frame]);
		if (PlaybackError > MaxPlaybackError)
		{
			MaxPlaybackError = PlaybackError;
			MaxPlaybackErrorFrame = Frame;
		}
	}
	TestTrue(FString::Printf(TEXT("Played back positions match the recording (max error %g cm at frame %d, tolerance %g cm)"), MaxPlaybackError, MaxPlaybackErrorFrame, PlaybackTolerance),
		MaxPlaybackError <= PlaybackTolerance);

	// The free falling recorder moves well over 50 cm in 10 frames, so any step of the played back soft bodies shows
	const TArray<FVector3f> HeldPositions = GetDeformablePositions(*Player);
	Scene.Tick(10);
	const float PlaybackDrift = GetMaxPositionDistance(GetDeformablePositions(*Player), HeldPositions);
	TestTrue(FString::Printf(TEXT("Playback doesn't advance on its own over 10 ticks (drift %g cm, tolerance %g cm)"), PlaybackDrift, PlaybackTolerance),
		PlaybackDrift <= PlaybackTolerance);
	TestFalse(TEXT("Solver stays disabled during playback"), PlayerProxy->GameThreadAccess().GetEnableSolver());

	Cache->EndPlayback(PlaybackToken);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableCacheRecordAndPlaybackMultiPieceTest, "ChaosDeformable.Cache.RecordAndPlaybackMultiPiece",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableCacheRecordAndPlaybackMultiPieceTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::CacheTests;
	using UE::Chaos::Deformable::FDeformableCacheFrame;
	using UE::Chaos::Deformable::FDeformableSimulationProxy;

	FDeformableTestScene Scene;
	if (!Scene.CreateWorld(*this))
	{
		return false;
	}
	// Different sizes and start heights, so that a piece played back into the other's slot fails both the count and the position checks
	FClothGridParams SmallGrid;
	SmallGrid.NumPerSide = 3;
	SmallGrid.Origin = FVector3f(0.f, 0.f, 300.f);
	const TArray<int32> NumPieceParticles = { NumParticles, SmallGrid.NumPerSide * SmallGrid.NumPerSide };
	UDeformableAsset* const Asset = Scene.AddAsset(*this, { FClothGridParams(), SmallGrid });
	UDeformableComponent* const Recorder = Asset ? Scene.AddComponent(*this, Asset) : nullptr;
	if (!Recorder)
	{
		return false;
	}

	const TStrongObjectPtr<UChaosCache> Cache(NewObject<UChaosCache>(GetTransientPackage()));
	FCacheUserToken RecordToken = BeginCacheRecord(*Cache, Asset);
	UTEST_TRUE(TEXT("Cache opened for record"), RecordToken.IsOpen());

	// [Piece][Frame], each piece read from its own simulation data slot (keyed by solver group id)
	TArray<TArray<TArray<FVector3f>>> RecordedPositions;
	RecordedPositions.SetNum(NumPieceParticles.Num());
	for (int32 Frame = 0; Frame < NumRecordedFrames; ++Frame)
	{
		Scene.Tick(1);
		UTEST_TRUE(FString::Printf(TEXT("Recorded frame %d is finite"), Frame), RecordCacheFrame(*Cache, *Recorder, GetRecordTime(Frame)));
		for (int32 Piece = 0; Piece < NumPieceParticles.Num(); ++Piece)
		{
			RecordedPositions[Piece].Add(GetDeformablePositions(*Recorder, Piece));
			UTEST_EQUAL(FString::Printf(TEXT("Recorded frame %d piece %d particle count"), Frame, Piece), RecordedPositions[Piece].Last().Num(), NumPieceParticles[Piece]);
		}
	}
	Cache->EndRecord(RecordToken);
	UTEST_TRUE(TEXT("Cache is valid for playback"), ::Chaos::FDeformableCacheSchema::CacheIsValidForPlayback(Cache.Get()));
	const float HeightGap = GetPositionsCentroid(RecordedPositions[1].Last()).Z - GetPositionsCentroid(RecordedPositions[0].Last()).Z;
	UTEST_TRUE(FString::Printf(TEXT("The pieces are told apart by height (gap %.1f cm, expected > 100 cm)"), HeightGap), HeightGap > 100.f);

	UDeformableComponent* const Player = Scene.AddComponent(*this, Asset);
	if (!Player)
	{
		return false;
	}
	Scene.Tick(1);  // Completes the initialization and leaves the first-frame reset behind
	FDeformableSimulationProxy* const PlayerProxy = GetMutableDeformableProxy(*Player);
	UTEST_NOT_NULL(TEXT("Player proxy"), PlayerProxy);
	PlayerProxy->GameThreadAccess().SetEnableSolver(false);

	FCacheUserToken PlaybackToken = Cache->BeginPlayback();
	UTEST_TRUE(TEXT("Cache opened for playback"), PlaybackToken.IsOpen());

	TArray<float> MaxPlaybackErrors;
	MaxPlaybackErrors.Init(0.f, NumPieceParticles.Num());
	for (int32 Frame = 0; Frame < NumRecordedFrames; ++Frame)
	{
		FDeformableCacheFrame CacheFrame;
		::Chaos::FDeformableCacheSchema::LoadCacheFrame(*Cache, (::Chaos::FReal)GetRecordTime(Frame), CacheFrame);
		UTEST_EQUAL(FString::Printf(TEXT("Cached frame %d particle count"), Frame), CacheFrame.CacheIndices.Num(), NumPieceParticles[0] + NumPieceParticles[1]);
		ApplyCacheFrame(*Player, MoveTemp(CacheFrame));

		for (int32 Piece = 0; Piece < NumPieceParticles.Num(); ++Piece)
		{
			const TArray<FVector3f> PlayedBack = GetDeformablePositions(*Player, Piece);
			UTEST_EQUAL(FString::Printf(TEXT("Played back frame %d piece %d particle count"), Frame, Piece), PlayedBack.Num(), NumPieceParticles[Piece]);
			MaxPlaybackErrors[Piece] = FMath::Max(MaxPlaybackErrors[Piece], GetMaxPositionDistance(PlayedBack, RecordedPositions[Piece][Frame]));
		}
	}
	Cache->EndPlayback(PlaybackToken);

	for (int32 Piece = 0; Piece < NumPieceParticles.Num(); ++Piece)
	{
		TestTrue(FString::Printf(TEXT("Piece %d plays back its own recording in its own slot (max error %g cm, tolerance %g cm)"), Piece, MaxPlaybackErrors[Piece], PlaybackTolerance),
			MaxPlaybackErrors[Piece] <= PlaybackTolerance);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableCacheApplyEmptyOrMismatchedFrameTest, "ChaosDeformable.Cache.ApplyEmptyOrMismatchedFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableCacheApplyEmptyOrMismatchedFrameTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::CacheTests;
	using UE::Chaos::Deformable::FDeformableCacheFrame;

	FDeformableTestScene Scene;
	if (!Scene.Initialize(*this))
	{
		return false;
	}
	UDeformableComponent& Component = Scene.GetComponent();
	Scene.Tick(10);

	// An empty frame must not touch the solver, nor deactivate the soft bodies
	const TArray<FVector3f> BeforeEmpty = Scene.GetPositions();
	UTEST_EQUAL(TEXT("Particle count before the empty frame"), BeforeEmpty.Num(), NumParticles);
	const float EmptyDelta = GetMaxPositionDistance(ApplyCacheFrame(Component, FDeformableCacheFrame()), BeforeEmpty);
	TestTrue(FString::Printf(TEXT("Empty frame leaves the positions unchanged (max delta %g cm, tolerance %g cm)"), EmptyDelta, PlaybackTolerance), EmptyDelta <= PlaybackTolerance);
	Scene.Tick(5);
	// A body falling for 10 frames moves about 50 cm in the next 5
	const float FallAfterEmpty = GetPositionsCentroid(BeforeEmpty).Z - Scene.GetCentroid().Z;
	TestTrue(FString::Printf(TEXT("Empty frame keeps the soft bodies simulating (fell %.1f cm in 5 frames, expected > 10 cm)"), FallAfterEmpty), FallAfterEmpty > 10.f);

	// Oversized: the indices past the component's particles are dropped
	TArray<int32> OversizedIndices;
	for (int32 Index = 0; Index < NumParticles + 8; ++Index)
	{
		OversizedIndices.Add(Index);
	}
	const FVector OversizedOffset(0., 0., 500.);
	const TArray<FVector3f> AfterOversized = ApplyCacheFrame(Component, MakeOffsetCacheFrame(OversizedIndices, OversizedIndices.Num(), OversizedOffset));
	UTEST_EQUAL(TEXT("Oversized frame keeps the particle count"), AfterOversized.Num(), NumParticles);
	TArray<FVector3f> Expected;
	for (int32 Index = 0; Index < NumParticles; ++Index)
	{
		Expected.Add(GetGridStartPosition(Index) + FVector3f(OversizedOffset));
	}
	const float OversizedError = GetMaxPositionDistance(AfterOversized, Expected);
	TestTrue(FString::Printf(TEXT("Oversized frame (%d cached for %d particles) writes the matching particles (max error %g cm, tolerance %g cm)"), OversizedIndices.Num(), NumParticles, OversizedError, PlaybackTolerance),
		OversizedError <= PlaybackTolerance);

	// Undersized: only the cached particles move
	const TArray<int32> UndersizedIndices = { 0, 1, 2, 3 };
	const FVector UndersizedOffset(0., 0., 1000.);
	const TArray<FVector3f> AfterUndersized = ApplyCacheFrame(Component, MakeOffsetCacheFrame(UndersizedIndices, UndersizedIndices.Num(), UndersizedOffset));
	for (const int32 Index : UndersizedIndices)
	{
		Expected[Index] = GetGridStartPosition(Index) + FVector3f(UndersizedOffset);
	}
	const float UndersizedError = GetMaxPositionDistance(AfterUndersized, Expected);
	TestTrue(FString::Printf(TEXT("Undersized frame (%d cached for %d particles) only writes its particles (max error %g cm, tolerance %g cm)"), UndersizedIndices.Num(), NumParticles, UndersizedError, PlaybackTolerance),
		UndersizedError <= PlaybackTolerance);

	// Out of range only, including a negative index
	const TArray<int32> OutOfRangeIndices = { -1, NumParticles, NumParticles + 100 };
	const TArray<FVector3f> AfterOutOfRange = ApplyCacheFrame(Component, MakeOffsetCacheFrame(OutOfRangeIndices, OutOfRangeIndices.Num(), FVector(0., 0., 9999.)));
	const float OutOfRangeDelta = GetMaxPositionDistance(AfterOutOfRange, Expected);
	TestTrue(FString::Printf(TEXT("Out of range indices write nothing (max delta %g cm, tolerance %g cm)"), OutOfRangeDelta, PlaybackTolerance), OutOfRangeDelta <= PlaybackTolerance);

	// Corrupt: fewer positions than indices, the extra indices are ignored
	TArray<int32> CorruptIndices;
	for (int32 Index = 0; Index < NumParticles; ++Index)
	{
		CorruptIndices.Add(Index);
	}
	constexpr int32 NumCorruptPositions = 2;
	const FVector CorruptOffset(0., 0., 2000.);
	const TArray<FVector3f> AfterCorrupt = ApplyCacheFrame(Component, MakeOffsetCacheFrame(CorruptIndices, NumCorruptPositions, CorruptOffset));
	for (int32 Index = 0; Index < NumCorruptPositions; ++Index)
	{
		Expected[Index] = GetGridStartPosition(Index) + FVector3f(CorruptOffset);
	}
	const float CorruptError = GetMaxPositionDistance(AfterCorrupt, Expected);
	TestTrue(FString::Printf(TEXT("Frame with %d positions for %d indices only writes the positions it has (max error %g cm, tolerance %g cm)"), NumCorruptPositions, CorruptIndices.Num(), CorruptError, PlaybackTolerance),
		CorruptError <= PlaybackTolerance);

	// Any non-empty frame deactivates every soft body, even one that wrote no particle (the out of range frame above)
	Scene.Tick(3);
	const TArray<FVector3f> AfterTicks = Scene.GetPositions();
	UTEST_TRUE(TEXT("Positions stay finite after the mismatched frames"), ArePositionsFinite(AfterTicks));
	AddInfo(FString::Printf(TEXT("Drift over 3 ticks after the applied frames: %g cm (0 when the soft bodies stay deactivated)"), GetMaxPositionDistance(AfterTicks, Expected)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableCachePlaybackClampsParticleCountTest, "ChaosDeformable.Cache.PlaybackClampsMismatchedParticleCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableCachePlaybackClampsParticleCountTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::CacheTests;

	FDeformableTestScene Scene;
	if (!Scene.CreateWorld(*this))
	{
		return false;
	}
	FClothGridParams SmallGrid;
	SmallGrid.NumPerSide = 3;
	constexpr int32 NumSmallParticles = 9;
	UDeformableAsset* const LargeAsset = Scene.AddAsset(*this, { FClothGridParams() });
	UDeformableAsset* const SmallAsset = Scene.AddAsset(*this, { SmallGrid });
	UDeformableComponent* const Large = LargeAsset ? Scene.AddComponent(*this, LargeAsset) : nullptr;
	UDeformableComponent* const Small = SmallAsset ? Scene.AddComponent(*this, SmallAsset) : nullptr;
	if (!Large || !Small)
	{
		return false;
	}
	Scene.Tick(10);

	const TStrongObjectPtr<UChaosCache> LargeCache(NewObject<UChaosCache>(GetTransientPackage()));
	const TStrongObjectPtr<UChaosCache> SmallCache(NewObject<UChaosCache>(GetTransientPackage()));
	UTEST_TRUE(TEXT("Recorded the large cache"), RecordSingleFrameCache(*LargeCache, *Large));
	UTEST_TRUE(TEXT("Recorded the small cache"), RecordSingleFrameCache(*SmallCache, *Small));
	const TArray<FVector3f> LargeRecorded = GetDeformablePositions(*Large);
	const TArray<FVector3f> SmallRecorded = GetDeformablePositions(*Small);
	UTEST_EQUAL(TEXT("Large particle count"), LargeRecorded.Num(), NumParticles);
	UTEST_EQUAL(TEXT("Small particle count"), SmallRecorded.Num(), NumSmallParticles);

	// Larger cache: the global index of each cached particle maps to the same local index, the rest is dropped
	const TArray<FVector3f> SmallAfter = ApplyCacheFrame(*Small, LoadSingleCacheFrame(*LargeCache, 0.f));
	UTEST_EQUAL(TEXT("Larger cache keeps the small particle count"), SmallAfter.Num(), NumSmallParticles);
	const float LargeOntoSmallError = GetMaxPositionDistance(SmallAfter, TConstArrayView<FVector3f>(LargeRecorded).Left(NumSmallParticles));
	TestTrue(FString::Printf(TEXT("%d particle cache onto %d particles writes the leading particles (max error %g cm, tolerance %g cm)"), NumParticles, NumSmallParticles, LargeOntoSmallError, PlaybackTolerance),
		LargeOntoSmallError <= PlaybackTolerance);

	// Smaller cache: the uncached particles keep their positions
	const TArray<FVector3f> LargeBefore = GetDeformablePositions(*Large);
	const TArray<FVector3f> LargeAfter = ApplyCacheFrame(*Large, LoadSingleCacheFrame(*SmallCache, 0.f));
	UTEST_EQUAL(TEXT("Smaller cache keeps the large particle count"), LargeAfter.Num(), NumParticles);
	TArray<FVector3f> Expected = LargeBefore;
	for (int32 Index = 0; Index < NumSmallParticles; ++Index)
	{
		Expected[Index] = SmallRecorded[Index];
	}
	const float SmallOntoLargeError = GetMaxPositionDistance(LargeAfter, Expected);
	TestTrue(FString::Printf(TEXT("%d particle cache onto %d particles only writes the cached particles (max error %g cm, tolerance %g cm)"), NumSmallParticles, NumParticles, SmallOntoLargeError, PlaybackTolerance),
		SmallOntoLargeError <= PlaybackTolerance);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
