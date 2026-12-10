// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderProjectionTestUtils.h"
#include "Misc/AutomationTest.h"

// CPU reference: the 19 test_surface_stamp.py behaviours on the native projector. Pure math, any context.

namespace UE::CharacterEditTools::Tattoo::Tests::ProjectionTests
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;

	const FName Body = TEXT("Body");

	/** stamp_for(surface): the anchor at triangle 0, barycentric (.5, 0, .5) (the origin), prototype frame. */
	FCharacterTattooBuilderLayer StampFor(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, const FVector2D& InSizeCm = FVector2D(12.0, 12.0), float InRotation = 0.f,
		float InMinFacing = 0.25f)
	{
		return MakeStamp(AnchorAt(InSnapshot, Body, 0, FVector(0.5, 0.0, 0.5)), InSizeCm, InRotation, 4.f, InMinFacing);
	}

	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderProjectionRoundTripTest, "CharacterCreationTools.TattooBuilder.Projection.RoundTripAndValidation",
	UE::CharacterEditTools::Tattoo::Tests::ProjectionTests::Flags)

bool FCharacterTattooBuilderProjectionRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ProjectionTests;

	FSnapshotFixture Fixture({ { Body, MakePlane() } });
	if (!TestTrue(FString::Printf(TEXT("Snapshot (%s)"), *Fixture.Error.ToString()), Fixture.Snapshot.IsValid()))
	{
		return false;
	}
	const FCharacterTattooBuilderSkinSnapshot& Snapshot = *Fixture.Snapshot;

	// test_invalid_anchor_and_projection_values.
	auto ExpectInvalidAnchor = [this, &Snapshot](const TCHAR* InWhat, TFunctionRef<void(FCharacterTattooBuilderSurfaceAnchor&)> InChange)
	{
		FCharacterTattooBuilderSurfaceAnchor Anchor = AnchorAt(Snapshot, Body, 0, FVector(0.5, 0.0, 0.5));
		InChange(Anchor);
		FText AnchorError;
		TestFalse(FString::Printf(TEXT("Invalid anchor: %s"), InWhat), UE::CharacterEditTools::Tattoo::Anchors::Resolve(Snapshot, Anchor, AnchorError));
		TestFalse(FString::Printf(TEXT("Invalid anchor %s has a reason"), InWhat), AnchorError.IsEmpty());
	};
	ExpectInvalidAnchor(TEXT("triangle"), [](FCharacterTattooBuilderSurfaceAnchor& InOutAnchor) { InOutAnchor.Triangle = 7; });
	ExpectInvalidAnchor(TEXT("barycentric"), [](FCharacterTattooBuilderSurfaceAnchor& InOutAnchor) { InOutAnchor.Barycentric = FVector(-1.0, 1.0, 1.0); });
	ExpectInvalidAnchor(TEXT("right"), [](FCharacterTattooBuilderSurfaceAnchor& InOutAnchor) { InOutAnchor.Right = FVector::ZeroVector; });
	// The prototype's (0, 0, -1) normal flips its stored handedness; native anchors accept either handedness, so a non-orthogonal normal.
	ExpectInvalidAnchor(TEXT("normal"), [](FCharacterTattooBuilderSurfaceAnchor& InOutAnchor) { InOutAnchor.Normal = FVector(0.0, 0.6, 0.8); });
	ExpectInvalidAnchor(TEXT("surface"), [](FCharacterTattooBuilderSurfaceAnchor& InOutAnchor) { InOutAnchor.Surface = TEXT("Chest"); });
	{
		const FCharacterTattooBuilderLayer Zero = StampFor(Snapshot, FVector2D(0.0, 12.0));
		const FProjectionResult Result = Project(Snapshot, Zero);
		TestFalse(TEXT("Zero width is refused"), Result.bSucceeded);
		FCharacterTattooBuilderLayer NaNOpacity = StampFor(Snapshot);
		NaNOpacity.Stamp.RotationDegrees = std::numeric_limits<float>::quiet_NaN();
		TestFalse(TEXT("Non-finite rotation is refused"), Project(Snapshot, NaNOpacity).bSucceeded);
	}

	// test_reference_change_rejected_instead_of_reanchoring: another topology is rejected; moved positions keep the anchor.
	{
		FSnapshotFixture Other({ { Body, MakePlane(/*bInSeam*/ true) } });
		const FProjectionResult Result = Project(*Other.Snapshot, StampFor(Snapshot));
		TestFalse(TEXT("Another topology rejects the anchor"), Result.bSucceeded);
		TestTrue(FString::Printf(TEXT("Topology error (%s)"), *Result.Error.ToString()), Result.Error.ToString().Contains(TEXT("different or changed")));

		UCharacterTattooBuilderSurfaceData* Moved = MakePlane();
		Moved->Positions[1] = FVector3f(10.001f, -10.f, 0.f);
		FinalizeTestGeometry(Moved);
		Moved->TopologyRevision = Snapshot.Surfaces[0]->Data->TopologyRevision;
		Moved->GeometryRevision = Moved->TopologyRevision + TEXT("-sculpted");
		FSnapshotFixture Sculpted({ { Body, Moved } });
		const FProjectionResult MovedResult = Project(*Sculpted.Snapshot, StampFor(Snapshot));
		TestTrue(FString::Printf(TEXT("Moved geometry with the same topology keeps the anchor (%s)"), *MovedResult.Error.ToString()), MovedResult.bSucceeded);
		TestTrue(TEXT("The snapshot revision follows the geometry"), Sculpted.Snapshot->Revision != Snapshot.Revision);
		TestTrue(TEXT("The projection key follows the snapshot"), FCharacterTattooBuilderStampProjection::MakeKey(StampFor(Snapshot).Stamp, Sculpted.Snapshot->Revision)
			!= FCharacterTattooBuilderStampProjection::MakeKey(StampFor(Snapshot).Stamp, Snapshot.Revision));
	}

	// test_revision_is_repeatable (snapshot side; the surface-data revisions are covered by the SurfaceData.Geometry test).
	{
		FSnapshotFixture Again({ { Body, MakePlane() } });
		FSnapshotFixture Seam({ { Body, MakePlane(true) } });
		TestEqual(TEXT("Snapshot revision is repeatable"), Again.Snapshot->Revision, Snapshot.Revision);
		TestNotEqual(TEXT("Snapshot revision follows the UVs"), Seam.Snapshot->Revision, Snapshot.Revision);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderProjectionSeamContinuityTest, "CharacterCreationTools.TattooBuilder.Projection.SeamContinuity",
	UE::CharacterEditTools::Tattoo::Tests::ProjectionTests::Flags)

bool FCharacterTattooBuilderProjectionSeamContinuityTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ProjectionTests;

	FSnapshotFixture Fixture({ { Body, MakePlane(/*bInSeam*/ true) } });
	const FCharacterTattooBuilderSkinSnapshot& Snapshot = *Fixture.Snapshot;

	// test_projection_crosses_uv_seam_with_continuous_artwork_coordinates.
	const FProjectionResult Result = Project(Snapshot, StampFor(Snapshot));
	if (!TestTrue(FString::Printf(TEXT("Projection (%s)"), *Result.Error.ToString()), Result.bSucceeded && Result.Patch.PerSurface[0].IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("Both UV islands receive ink"), PatchFaces(Result.Patch, Snapshot), TArray<int32>({ 0, 1 }));
	TestEqual(TEXT("Full coverage across the UV seam"), Coverage(Result.Patch), 1.0, 1e-5);
	const FCharacterTattooBuilderStampPatch& Patch = *Result.Patch.PerSurface[0];
	TestTrue(TEXT("Ink left of the seam"), Patch.TargetUVs.ContainsByPredicate([](const FVector2f& InUV) { return InUV.X < 0.5f; }));
	TestTrue(TEXT("Ink right of the seam"), Patch.TargetUVs.ContainsByPredicate([](const FVector2f& InUV) { return InUV.X >= 0.5f; }));
	// The shared diagonal samples the same projector positions on both islands.
	TSet<FIntPoint> Edges[2];
	for (int32 Index = 0; Index < Patch.TargetUVs.Num(); ++Index)
	{
		const FVector4f& P = Patch.ProjectorCorners[Index];
		if (FMath::Abs(P.X + P.Y - 1.0) < 1e-5)
		{
			Edges[Patch.TargetUVs[Index].X >= 0.475f ? 1 : 0].Add(FIntPoint(FMath::RoundToInt32(P.X * 1e5), FMath::RoundToInt32(P.Y * 1e5)));
		}
	}
	TestTrue(TEXT("The diagonal is sampled"), !Edges[0].IsEmpty());
	TestTrue(TEXT("Both islands sample the same diagonal points"), Edges[0].Num() == Edges[1].Num() && Edges[0].Includes(Edges[1]));

	// test_rotation_and_non_square_size_preserve_full_coverage.
	const FProjectionResult Rotated = Project(Snapshot, StampFor(Snapshot, FVector2D(8.0, 12.0), 35.f));
	if (!TestTrue(TEXT("Rotated projection"), Rotated.bSucceeded))
	{
		return false;
	}
	TestEqual(TEXT("Rotated non-square stamp keeps full coverage"), Coverage(Rotated.Patch), 1.0, 1e-5);
	bool bInside = true;
	for (const FVector4f& P : Rotated.Patch.PerSurface[0]->ProjectorCorners)
	{
		bInside &= P.X >= -1e-6f && P.X <= 1.000001f && P.Y >= -1e-6f && P.Y <= 1.000001f;
	}
	TestTrue(TEXT("Projector coordinates stay in [0, 1]"), bInside);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderProjectionOcclusionTest, "CharacterCreationTools.TattooBuilder.Projection.Occlusion",
	UE::CharacterEditTools::Tattoo::Tests::ProjectionTests::Flags)

bool FCharacterTattooBuilderProjectionOcclusionTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ProjectionTests;

	const TArray<FVector2f> ExtraUV = { { .6f, .6f }, { 1.f, .6f }, { 1.f, 1.f } };
	const TArray<FVector3f> Up3 = { { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 } };

	// test_partial_disconnected_occluder_removes_only_covered_half.
	{
		FSnapshotFixture Fixture({ { Body, MakePlane(false, { { -10, -10, 1 }, { 10, -10, 1 }, { 10, 10, 1 } }, ExtraUV, Up3) } });
		const FProjectionResult Result = Project(*Fixture.Snapshot, StampFor(*Fixture.Snapshot));
		TestTrue(FString::Printf(TEXT("Partial occluder projection (%s)"), *Result.Error.ToString()), Result.bSucceeded);
		TestEqual(TEXT("A nearer disconnected occluder removes the covered half"), Coverage(Result.Patch), 0.5, 1e-5);
		TestEqual(TEXT("Only the uncovered triangle keeps ink"), PatchFaces(Result.Patch, *Fixture.Snapshot), TArray<int32>({ 1 }));
	}
	// test_disconnected_surface_does_not_receive_ink.
	{
		FSnapshotFixture Fixture({ { Body, MakePlane(false, { { -10, -10, -1 }, { 10, -10, -1 }, { 10, 10, -1 } }, ExtraUV, Up3) } });
		const FProjectionResult Result = Project(*Fixture.Snapshot, StampFor(*Fixture.Snapshot));
		TestTrue(TEXT("Disconnected surface projection"), Result.bSucceeded);
		TestEqual(TEXT("A farther disconnected surface takes nothing"), Coverage(Result.Patch), 1.0, 1e-5);
		TestEqual(TEXT("Only the connected skin receives ink"), PatchFaces(Result.Patch, *Fixture.Snapshot), TArray<int32>({ 0, 1 }));
	}
	// test_sloping_occluder_removes_only_nearer_region.
	{
		TArray<FVector3f> Extra;
		TArray<FVector2f> ExtraUVs;
		const TArray<FVector3f> Base = { { -10, -10, 0 }, { 10, -10, 0 }, { 10, 10, 0 }, { -10, -10, 0 }, { 10, 10, 0 }, { -10, 10, 0 } };
		const TArray<FVector2f> BaseUV = { { 0, 0 }, { .45f, 0 }, { .45f, .45f }, { 0, 0 }, { .45f, .45f }, { 0, .45f } };
		for (int32 Index = 0; Index < 6; ++Index)
		{
			Extra.Add(FVector3f(Base[Index].X, Base[Index].Y, Base[Index].X * 0.1f));
			ExtraUVs.Add(BaseUV[Index] + FVector2f(0.5f, 0.5f));
		}
		TArray<FVector3f> Normals;
		Normals.Init(FVector3f(0, 0, 1), 6);
		FSnapshotFixture Fixture({ { Body, MakePlane(false, Extra, ExtraUVs, Normals) } });
		const FProjectionResult Result = Project(*Fixture.Snapshot, StampFor(*Fixture.Snapshot));
		if (!TestTrue(TEXT("Sloping occluder projection"), Result.bSucceeded))
		{
			return false;
		}
		TestEqual(TEXT("A sloping occluder removes only its nearer half"), Coverage(Result.Patch), 0.5, 1e-4);
		bool bLeft = true;
		for (const FVector4f& P : Result.Patch.PerSurface[0]->ProjectorCorners)
		{
			bLeft &= P.X <= 0.500001f;
		}
		TestTrue(TEXT("The kept ink is where the occluder is farther"), bLeft);
	}
	// test_connection_outside_projector_does_not_join_separate_patches.
	{
		UCharacterTattooBuilderSurfaceData* Fold = MakeCornerData({ { 20, -20, 0 }, { 20, 20, 0 }, { -20, -20, 0 }, { 20, -20, 0 }, { 20, 20, 0 }, { -20, 20, 0 } },
			{ { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 } }, { { 0, 0 }, { .4f, 0 }, { 0, .4f }, { .5f, .5f }, { .9f, .5f }, { .5f, .9f } });
		FSnapshotFixture Fixture({ { Body, Fold } });
		const FProjectionResult Result = Project(*Fixture.Snapshot, MakeStamp(AnchorAt(*Fixture.Snapshot, Body, 0, FVector(0.05, 0.4, 0.55))));
		TestTrue(TEXT("Fold projection"), Result.bSucceeded);
		TestEqual(TEXT("A connection outside the projector does not join patches"), PatchFaces(Result.Patch, *Fixture.Snapshot), TArray<int32>({ 0 }));
	}
	// test_depth_limit_excludes_far_occluder.
	{
		FSnapshotFixture Fixture({ { Body, MakePlane(false, { { -10, -10, 5 }, { 10, -10, 5 }, { 10, 10, 5 } }, ExtraUV, Up3) } });
		const FProjectionResult Result = Project(*Fixture.Snapshot, StampFor(*Fixture.Snapshot));
		TestEqual(TEXT("An occluder beyond the projection depth does not occlude"), Coverage(Result.Patch), 1.0, 1e-5);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderProjectionFacingTest, "CharacterCreationTools.TattooBuilder.Projection.FacingAndLimits",
	UE::CharacterEditTools::Tattoo::Tests::ProjectionTests::Flags)

bool FCharacterTattooBuilderProjectionFacingTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ProjectionTests;

	// test_facing_clip_interpolates_boundary_across_triangle: facing goes from 0 at x = -10 to 1 at x = 10.
	{
		const TArray<FVector3f> Positions = { { -10, -10, 0 }, { 10, -10, 0 }, { 10, 10, 0 }, { -10, -10, 0 }, { 10, 10, 0 }, { -10, 10, 0 } };
		TArray<FVector3f> Normals;
		for (const FVector3f& P : Positions)
		{
			Normals.Add(P.X < 0 ? FVector3f(1, 0, 0) : FVector3f(0, 0, 1));
		}
		FSnapshotFixture Fixture({ { Body, MakeCornerData(Positions, Normals, { { 0, 0 }, { .45f, 0 }, { .45f, .45f }, { 0, 0 }, { .45f, .45f }, { 0, .45f } }) } });
		FCharacterTattooBuilderSurfaceAnchor Anchor = AnchorAt(*Fixture.Snapshot, Body, 0, FVector(0.5, 0.0, 0.5));
		Anchor.Right = FVector(1, 0, 0);
		Anchor.Up = FVector(0, 1, 0);
		Anchor.Normal = FVector(0, 0, 1);
		const FProjectionResult Result = Project(*Fixture.Snapshot, MakeStamp(Anchor, FVector2D(12.0, 12.0), 0.f, 4.f, 0.5f));
		TestTrue(FString::Printf(TEXT("Facing projection (%s)"), *Result.Error.ToString()), Result.bSucceeded);
		TestEqual(TEXT("The facing limit clips half the stamp"), Coverage(Result.Patch), 0.5, 1e-5);
		bool bFacing = Result.Patch.PerSurface[0].IsValid();
		for (const FVector4f& P : bFacing ? Result.Patch.PerSurface[0]->ProjectorCorners : TArray<FVector4f>())
		{
			bFacing &= P.X >= 0.5f - 1e-6f && P.W >= 0.5f - 1e-6f;
		}
		TestTrue(TEXT("The clip interpolates the facing across the triangle"), bFacing);
	}

	FSnapshotFixture Plane({ { Body, MakePlane() } });
	const FCharacterTattooBuilderSkinSnapshot& Snapshot = *Plane.Snapshot;
	// test_facing_limit_removes_back_facing_patch.
	{
		FCharacterTattooBuilderSurfaceAnchor Tilted = AnchorAt(Snapshot, Body, 0, FVector(0.5, 0.0, 0.5));
		Tilted.Right = FVector(-1, 0, 0);
		Tilted.Normal = FVector(0, 0, -1);
		const FProjectionResult Result = Project(Snapshot, MakeStamp(Tilted));
		TestTrue(FString::Printf(TEXT("Back-facing projection runs (%s)"), *Result.Error.ToString()), Result.bSucceeded);
		TestTrue(TEXT("A back-facing projector gives no patch"), AffectedSurfaces(Result.Patch).IsEmpty());
	}
	// test_ambiguous_uv_overlap_rejected.
	{
		FSnapshotFixture Fixture({ { Body, MakePlane(false, { { -10, -10, -5 }, { 10, -10, -5 }, { 10, 10, -5 } }, { { 0, 0 }, { .45f, 0 }, { .45f, .45f } },
			{ { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 } }) } });
		const FProjectionResult Result = Project(*Fixture.Snapshot, StampFor(*Fixture.Snapshot));
		TestFalse(TEXT("A UV0 overlap of two skin places is rejected"), Result.bSucceeded);
		TestTrue(FString::Printf(TEXT("UV0 overlap error (%s)"), *Result.Error.ToString()), Result.Error.ToString().Contains(TEXT("UV0 overlap")));
	}
	// test_valid_uv_triangle_with_clipped_sliver_does_not_reject_stamp.
	{
		FSnapshotFixture Fixture({ { Body, MakeCornerData({ { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 } },
			{ { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 } },
			{ { 0, 0 }, { .01f, 0 }, { 0, .01f }, { .01f, 0 }, { .01f, .01f }, { 0, .01f } }) } });
		const FProjectionResult Result = Project(*Fixture.Snapshot, MakeStamp(AnchorAt(*Fixture.Snapshot, Body, 1, FVector(0.25, 0.5, 0.25)), FVector2D(0.500001, 0.500001)));
		TestTrue(FString::Printf(TEXT("A UV sliver does not reject the stamp (%s)"), *Result.Error.ToString()), Result.bSucceeded);
		TestEqual(TEXT("Only the anchor triangle keeps ink"), PatchFaces(Result.Patch, *Fixture.Snapshot), TArray<int32>({ 1 }));
		TestEqual(TEXT("Sliver case coverage"), Coverage(Result.Patch), 1.0, 1e-4);
	}
	// test_genuinely_degenerate_source_uv_is_still_rejected.
	{
		FSnapshotFixture Fixture({ { Body, MakeCornerData({ { -10, -10, 0 }, { 10, -10, 0 }, { 10, 10, 0 }, { -10, -10, 0 }, { 10, 10, 0 }, { -10, 10, 0 } },
			{ { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 0, 1 } }, { { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 } }) } });
		const FProjectionResult Result = Project(*Fixture.Snapshot, StampFor(*Fixture.Snapshot));
		TestFalse(TEXT("Degenerate source UV0 is rejected"), Result.bSucceeded);
		TestTrue(FString::Printf(TEXT("Degenerate UV error (%s)"), *Result.Error.ToString()), Result.Error.ToString().Contains(TEXT("degenerate rendered skin UV0")));
	}
	// test_hidden_empty_budget_and_cancellation.
	{
		FCharacterTattooBuilderLayer Hidden = StampFor(Snapshot);
		Hidden.bVisible = false;
		const FProjectionResult HiddenResult = Project(Snapshot, Hidden);
		TestTrue(TEXT("A hidden stamp projects to nothing"), HiddenResult.bSucceeded && AffectedSurfaces(HiddenResult.Patch).IsEmpty());
		const FProjectionResult Budget = Project(Snapshot, StampFor(Snapshot), 1);
		TestFalse(TEXT("The geometry budget is enforced"), Budget.bSucceeded);
		TestTrue(FString::Printf(TEXT("Budget error (%s)"), *Budget.Error.ToString()), Budget.Error.ToString().Contains(TEXT("budget")));
		const FProjectionResult Cancelled = Project(Snapshot, StampFor(Snapshot), 20000, []() { return true; });
		TestFalse(TEXT("A cancelled projection fails"), Cancelled.bSucceeded);
		TestTrue(FString::Printf(TEXT("Cancel error (%s)"), *Cancelled.Error.ToString()), Cancelled.Error.ToString().Contains(TEXT("cancelled")));
	}
	// GPU-mode inputs: no exact occlusion, the connected triangles and every clipped candidate as an occluder.
	{
		const FProjectionResult Gpu = Project(Snapshot, StampFor(Snapshot), 20000, []() { return false; }, /*bInExact*/ false);
		TestTrue(TEXT("GPU-mode inputs"), Gpu.bSucceeded && Gpu.Patch.Occluders.IsValid());
		TestEqual(TEXT("Connected triangles (GPU mode)"), Gpu.Patch.ConnectedTriangles[0], TArray<int32>({ 0, 1 }));
		TestEqual(TEXT("Occluder corners (GPU mode)"), Gpu.Patch.Occluders ? Gpu.Patch.Occluders->Positions.Num() : 0, 6);
		TestTrue(TEXT("No patches in GPU mode"), AffectedSurfaces(Gpu.Patch).IsEmpty());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
