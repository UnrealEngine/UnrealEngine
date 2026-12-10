// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderProjectionTestUtils.h"
#include "Misc/AutomationTest.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderCompositionPlan.h"

// Neck seams: the applicable test_multi_surface.py behaviours on the native snapshot (one projector for Face + Body).

namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;

	const FName Body = TEXT("Body");
	const FName Face = TEXT("Face");

	/** test_multi_surface.pair: body x -10..0 and face x 0..10 meeting at x = 0, optionally joined (matching boundaries) or kept apart (no seams). */
	TUniquePtr<FSnapshotFixture> MakePair(bool bInJoin = true, const FVector3f& InFaceNormal = FVector3f(0, 0, 1), float InFaceX0 = 0.f)
	{
		return MakeUnique<FSnapshotFixture>(TArray<TPair<FName, UCharacterTattooBuilderSurfaceData*>>({ { Face, MakeHalf(InFaceX0, 10.f, 0.f, InFaceNormal) },
			{ Body, MakeHalf(-10.f, 0.f) } }), bInJoin ? FCharacterTattooBuilderLimits().SeamEndpointToleranceCm : NoSeams);
	}

	/** test_multi_surface.stamp: the projector centre on the shared edge, from the body (triangle 0, (0, .5, .5)) or the face (triangle 1, (.5, 0, .5)). */
	FCharacterTattooBuilderLayer StampOn(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, FName InSurface = Body, const FVector2D& InSizeCm = FVector2D(12.0, 12.0),
		float InRotation = 0.f, float InMinFacing = 0.25f)
	{
		const bool bBody = InSurface == Body;
		return MakeStamp(AnchorAt(InSnapshot, InSurface, bBody ? 0 : 1, bBody ? FVector(0.0, 0.5, 0.5) : FVector(0.5, 0.0, 0.5)), InSizeCm, InRotation, 4.f, InMinFacing);
	}

	/** Projector (u, v) or facing values of the patch corners on a surface's seam edge (UV u == InEdgeU). */
	TSet<FIntPoint> SeamSamples(const FCharacterTattooBuilderProjectedPatch& InPatch, int32 InSurface, float InEdgeU, bool bInFacing = false)
	{
		TSet<FIntPoint> Samples;
		if (!InPatch.PerSurface.IsValidIndex(InSurface) || !InPatch.PerSurface[InSurface])
		{
			return Samples;
		}
		const FCharacterTattooBuilderStampPatch& Patch = *InPatch.PerSurface[InSurface];
		for (int32 Index = 0; Index < Patch.TargetUVs.Num(); ++Index)
		{
			if (FMath::Abs(Patch.TargetUVs[Index].X - InEdgeU) < 1e-5f)
			{
				const FVector4f& P = Patch.ProjectorCorners[Index];
				Samples.Add(bInFacing ? FIntPoint(FMath::RoundToInt32(P.W * 1e5), 0) : FIntPoint(FMath::RoundToInt32(P.X * 1e5), FMath::RoundToInt32(P.Y * 1e5)));
			}
		}
		return Samples;
	}

	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
}

#define TATTOO_SEAM_TEST(ClassName, TestName) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(ClassName, "CharacterCreationTools.TattooBuilder.Seams." TestName, UE::CharacterEditTools::Tattoo::Tests::SeamTests::Flags)

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsOneProjectorTest, "OneProjectorBothSurfaces")
bool FCharacterTattooBuilderSeamsOneProjectorTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	const TUniquePtr<FSnapshotFixture> Pair = MakePair();
	const FCharacterTattooBuilderSkinSnapshot& Snapshot = *Pair->Snapshot;
	TestEqual(TEXT("The seam is found from the boundary edges"), Snapshot.Seams.Num(), 1);
	TestEqual(TEXT("No seam warning"), Pair->Warnings.Num(), 0);
	const FProjectionResult Result = Project(Snapshot, StampOn(Snapshot));
	TestTrue(FString::Printf(TEXT("Projection (%s)"), *Result.Error.ToString()), Result.bSucceeded);
	TestEqual(TEXT("One projection reaches both surfaces"), AffectedSurfaces(Result.Patch).Num(), 2);
	TestEqual(TEXT("Full coverage over both surfaces"), Coverage(Result.Patch), 1.0, 1e-5);
	bool bInRange = true;
	for (const TSharedPtr<const FCharacterTattooBuilderStampPatch>& Patch : Result.Patch.PerSurface)
	{
		for (const FVector2f& UV : Patch ? Patch->TargetUVs : TArray<FVector2f>())
		{
			bInRange &= UV.X >= -1e-6f && UV.X <= 1.000001f && UV.Y >= -1e-6f && UV.Y <= 1.000001f;
		}
	}
	TestTrue(TEXT("Each surface's patch is in its own UV0 (no namespace packing)"), bInRange);
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsSamplesTest, "SeamSamplesIdentical")
bool FCharacterTattooBuilderSeamsSamplesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	const TUniquePtr<FSnapshotFixture> Pair = MakePair();
	const FCharacterTattooBuilderSkinSnapshot& Snapshot = *Pair->Snapshot;
	const FProjectionResult Result = Project(Snapshot, StampOn(Snapshot, Body, FVector2D(7.0, 12.0), 23.f));
	const TSet<FIntPoint> BodySide = SeamSamples(Result.Patch, Snapshot.FindSurface(Body), 1.f);
	const TSet<FIntPoint> FaceSide = SeamSamples(Result.Patch, Snapshot.FindSurface(Face), 0.f);
	TestTrue(TEXT("The seam is sampled"), !BodySide.IsEmpty());
	TestTrue(TEXT("Artwork coordinates are identical from both sides of the seam"), BodySide.Num() == FaceSide.Num() && BodySide.Includes(FaceSide));
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsUnapprovedTest, "UnapprovedBoundariesDisconnected")
bool FCharacterTattooBuilderSeamsUnapprovedTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	const TUniquePtr<FSnapshotFixture> Unjoined = MakePair(/*bInJoin*/ false);
	const TUniquePtr<FSnapshotFixture> Joined = MakePair();
	const FProjectionResult Result = Project(*Unjoined->Snapshot, StampOn(*Unjoined->Snapshot));
	TestEqual(TEXT("Touching boundaries stay disconnected when seams are off"), AffectedSurfaces(Result.Patch), TArray<int32>({ Unjoined->Snapshot->FindSurface(Body) }));
	TestNotEqual(TEXT("The seam is part of the snapshot revision"), Unjoined->Snapshot->Revision, Joined->Snapshot->Revision);

	// PrimarySurface scope keeps to the anchor surface even with the seam.
	FCharacterTattooBuilderLayer Primary = StampOn(*Joined->Snapshot);
	Primary.Stamp.Scope = ECharacterTattooBuilderStampScope::PrimarySurface;
	TestEqual(TEXT("PrimarySurface scope does not cross the seam"), AffectedSurfaces(Project(*Joined->Snapshot, Primary).Patch), TArray<int32>({ Joined->Snapshot->FindSurface(Body) }));
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsOcclusionTest, "CrossSurfaceOcclusion")
bool FCharacterTattooBuilderSeamsOcclusionTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	FSnapshotFixture Fixture({ { Body, MakeHalf(-10.f, 10.f) }, { Face, MakeHalf(0.f, 10.f, 0.2f) } });
	const FProjectionResult Result = Project(*Fixture.Snapshot, MakeStamp(AnchorAt(*Fixture.Snapshot, Body, 0, FVector(0.5, 0.0, 0.5))));
	TestTrue(TEXT("Projection"), Result.bSucceeded);
	TestEqual(TEXT("The face does not receive ink (not connected)"), AffectedSurfaces(Result.Patch), TArray<int32>({ Fixture.Snapshot->FindSurface(Body) }));
	TestEqual(TEXT("The face hides the body ink under it"), Coverage(Result.Patch), 0.5, 1e-5);
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsRevisionTest, "RevisionMismatchFails")
bool FCharacterTattooBuilderSeamsRevisionTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	// The seam is matched on the current geometry, so a face that moved off the body neck (changed reference) has no seam. Surfaces
	// that are not adjacent are the normal case, not a warning.
	FSnapshotFixture Moved({ { Body, MakeHalf(-10.f, 0.f) }, { Face, MakeHalf(0.f, 10.f, 0.1f) } });
	TestEqual(TEXT("A changed face reference has no seam"), Moved.Snapshot->Seams.Num(), 0);
	TestTrue(TEXT("It is not reported"), Moved.Warnings.IsEmpty());

	// Within the weld rounding but beyond the endpoint tolerance: refused, not bridged.
	FSnapshotFixture Near({ { Body, MakeHalf(-10.f, 0.f) }, { Face, MakeHalf(0.00003f, 10.f) } }, 1e-6);
	TestEqual(TEXT("Endpoints beyond the tolerance refuse the seam"), Near.Snapshot->Seams.Num(), 0);
	TestTrue(TEXT("Tolerance warning"), Near.Warnings.Num() == 1 && Near.Warnings[0].ToString().Contains(TEXT("apart")));
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsNoFallbackTest, "NoNearestVertexFallback")
bool FCharacterTattooBuilderSeamsNoFallbackTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	const TUniquePtr<FSnapshotFixture> Gap = MakePair(true, FVector3f(0, 0, 1), 0.01f);
	TestEqual(TEXT("A 0.01 cm gap is never bridged"), Gap->Snapshot->Seams.Num(), 0);
	TestTrue(TEXT("A gap is not reported"), Gap->Warnings.IsEmpty());
	const FProjectionResult Result = Project(*Gap->Snapshot, StampOn(*Gap->Snapshot));
	TestEqual(TEXT("Skin stamps stay on their surface"), AffectedSurfaces(Result.Patch), TArray<int32>({ Gap->Snapshot->FindSurface(Body) }));
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsEditInvalidatesTest, "EditInvalidates")
bool FCharacterTattooBuilderSeamsEditInvalidatesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	// test_reference_or_stamp_edit_invalidates_drawing: the projection identity changes with the snapshot (seam) and the stamp geometry.
	const TUniquePtr<FSnapshotFixture> Joined = MakePair();
	const TUniquePtr<FSnapshotFixture> Unjoined = MakePair(false);
	const FCharacterTattooBuilderLayer Stamp = StampOn(*Joined->Snapshot);
	const FString Key = FCharacterTattooBuilderStampProjection::MakeKey(Stamp.Stamp, Joined->Snapshot->Revision);
	TestNotEqual(TEXT("Another seam set changes the key"), FCharacterTattooBuilderStampProjection::MakeKey(Stamp.Stamp, Unjoined->Snapshot->Revision), Key);
	FCharacterTattooBuilderLayer Rotated = Stamp;
	Rotated.Stamp.RotationDegrees = 2.f;
	TestNotEqual(TEXT("A rotation changes the key"), FCharacterTattooBuilderStampProjection::MakeKey(Rotated.Stamp, Joined->Snapshot->Revision), Key);
	FCharacterTattooBuilderLayer Faded = Stamp;
	Faded.Opacity = 0.5f;
	Faded.Name = TEXT("Renamed");
	TestEqual(TEXT("Opacity and name keep the key (geometry only)"), FCharacterTattooBuilderStampProjection::MakeKey(Faded.Stamp, Joined->Snapshot->Revision), Key);

	// test_drawing_uses_same_bound_anchor_on_both_regions: one projector (frame) for both patches, different source triangles.
	const FProjectionResult Result = Project(*Joined->Snapshot, Stamp);
	const int32 BodyIndex = Joined->Snapshot->FindSurface(Body);
	const int32 FaceIndex = Joined->Snapshot->FindSurface(Face);
	TestTrue(TEXT("Both patches carry the projection key"), Result.Patch.PerSurface[BodyIndex] && Result.Patch.PerSurface[FaceIndex]
		&& Result.Patch.PerSurface[BodyIndex]->Key.StartsWith(Key) && Result.Patch.PerSurface[FaceIndex]->Key.StartsWith(Key));
	TestTrue(TEXT("The projector frame is the anchor frame"), Result.Patch.Projector.Right.Equals(FVector3f(Stamp.Stamp.Anchor.Right), 1e-6f)
		&& Result.Patch.Projector.Up.Equals(FVector3f(Stamp.Stamp.Anchor.Up), 1e-6f));
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsLeavingSurfaceTest, "LeavingSurfaceClears")
bool FCharacterTattooBuilderSeamsLeavingSurfaceTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	// test_hiding_deleting_or_leaving_region_clears_old_coverage, on the composition plan's dirty keys (multi_surface.dirty_regions).
	const TUniquePtr<FSnapshotFixture> Pair = MakePair();
	const FCharacterTattooBuilderSkinSnapshot& Snapshot = *Pair->Snapshot;
	UTexture2D* Art = MakeSolidTexture(FColor::Red);
	FCharacterTattooBuilderLayer Stamp = StampOn(Snapshot);
	Stamp.Artwork = Art;

	auto Plan = [&Snapshot](const FCharacterTattooBuilderState& InState)
	{
		TMap<FGuid, FCharacterTattooBuilderProjectedPatch> Patches;
		for (const FCharacterTattooBuilderLayer& Layer : InState.Layers)
		{
			Patches.Add(Layer.Id, Project(Snapshot, Layer).Patch);
		}
		TArray<FCharacterTattooBuilderSurfacePlan> Plans;
		UE::CharacterEditTools::Tattoo::BuildCompositionPlan(InState, &Snapshot, [&Patches](const FGuid& InId, int32 InSurface)
		{
			const FCharacterTattooBuilderProjectedPatch* Patch = Patches.Find(InId);
			return Patch && Patch->PerSurface.IsValidIndex(InSurface) && Patch->PerSurface[InSurface].IsValid();
		}, Plans);
		return Plans;
	};
	auto Dirty = [](const TArray<FCharacterTattooBuilderSurfacePlan>& InOld, const TArray<FCharacterTattooBuilderSurfacePlan>& InNew)
	{
		TArray<FName> Result;
		for (const FCharacterTattooBuilderSurfacePlan& Old : InOld)
		{
			const FCharacterTattooBuilderSurfacePlan* New = InNew.FindByPredicate([&Old](const FCharacterTattooBuilderSurfacePlan& InEntry) { return InEntry.Surface == Old.Surface; });
			if (!New || New->DirtyKey != Old.DirtyKey)
			{
				Result.Add(Old.Surface);
			}
		}
		Result.Sort(FNameLexicalLess());
		return Result;
	};

	FCharacterTattooBuilderState Shown;
	Shown.Layers.Add(Stamp);
	const TArray<FCharacterTattooBuilderSurfacePlan> Old = Plan(Shown);
	const TArray<FName> Both = { Body, Face };
	FCharacterTattooBuilderState Hidden = Shown;
	Hidden.Layers[0].bVisible = false;
	TestEqual(TEXT("Hiding clears both surfaces"), Dirty(Old, Plan(Hidden)), Both);
	TestEqual(TEXT("Deleting clears both surfaces"), Dirty(Old, Plan(FCharacterTattooBuilderState())), Both);
	FCharacterTattooBuilderState Moved = Shown;
	Moved.Layers[0].Stamp.Anchor = AnchorAt(Snapshot, Face, 0, FVector(0.1, 0.45, 0.45));
	Moved.Layers[0].Stamp.SizeCm = FVector2D(2.0, 2.0);
	const TArray<FCharacterTattooBuilderSurfacePlan> MovedPlans = Plan(Moved);
	const FCharacterTattooBuilderSurfacePlan* BodyPlan = MovedPlans.FindByPredicate([](const FCharacterTattooBuilderSurfacePlan& InEntry) { return InEntry.Surface == TEXT("Body"); });
	TestTrue(TEXT("A stamp moved wholly to the face leaves the body"), BodyPlan && BodyPlan->LayerIndices.IsEmpty());
	TestEqual(TEXT("Moving wholly to the face clears the old body pixels"), Dirty(Old, MovedPlans), Both);
	TestEqual(TEXT("An identical state is not dirty"), Dirty(Old, Plan(Shown)), TArray<FName>());
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsBudgetTest, "BudgetShared")
bool FCharacterTattooBuilderSeamsBudgetTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	const TUniquePtr<FSnapshotFixture> Pair = MakePair();
	const FProjectionResult Budget = Project(*Pair->Snapshot, StampOn(*Pair->Snapshot), 1);
	TestTrue(FString::Printf(TEXT("One budget for both surfaces (%s)"), *Budget.Error.ToString()), !Budget.bSucceeded && Budget.Error.ToString().Contains(TEXT("budget")));
	const FProjectionResult Cancelled = Project(*Pair->Snapshot, StampOn(*Pair->Snapshot), 20000, []() { return true; });
	TestTrue(TEXT("Cancellation stops the shared projection"), !Cancelled.bSucceeded && Cancelled.Error.ToString().Contains(TEXT("cancelled")));
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsStableOrderTest, "StableOrder")
bool FCharacterTattooBuilderSeamsStableOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	UCharacterTattooBuilderSurfaceData* BodyData = MakeHalf(-10.f, 0.f);
	UCharacterTattooBuilderSurfaceData* FaceData = MakeHalf(0.f, 10.f);
	FSnapshotFixture A({ { Body, BodyData }, { Face, FaceData } });
	FSnapshotFixture B({ { Face, FaceData }, { Body, BodyData } });
	TestEqual(TEXT("Surface input order does not change the identity"), A.Snapshot->Revision, B.Snapshot->Revision);
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsOneSurfaceTest, "OneSurfaceWorks")
bool FCharacterTattooBuilderSeamsOneSurfaceTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	FSnapshotFixture One({ { Body, MakeHalf(-10.f, 10.f) } });
	TestEqual(TEXT("One surface has no seam"), One.Snapshot->Seams.Num(), 0);
	const FProjectionResult Result = Project(*One.Snapshot, MakeStamp(AnchorAt(*One.Snapshot, Body, 0, FVector(0.5, 0.0, 0.5))));
	TestTrue(TEXT("One surface projects"), Result.bSucceeded && AffectedSurfaces(Result.Patch) == TArray<int32>({ 0 }));
	TestEqual(TEXT("One surface: full coverage"), Coverage(Result.Patch), 1.0, 1e-5);
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsNormalsTest, "NormalReconciliation")
bool FCharacterTattooBuilderSeamsNormalsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	// test_seam_normal_reconciliation_preserves_sources_and_interiors.
	UCharacterTattooBuilderSurfaceData* FaceData = MakeHalf(0.f, 10.f, 0.f, FVector3f(0.f, 0.8f, 0.6f));
	UCharacterTattooBuilderSurfaceData* BodyData = MakeHalf(-10.f, 0.f);
	const TArray<FVector3f> FaceSource = FaceData->Normals;
	FSnapshotFixture Joined({ { Body, BodyData }, { Face, FaceData } });
	TSet<FIntVector> SeamNormals;
	bool bInteriorsKept = true;
	for (const TSharedPtr<const FCharacterTattooBuilderSkinSurface>& Surface : Joined.Snapshot->Surfaces)
	{
		for (int32 Vertex = 0; Vertex < Surface->Positions.Num(); ++Vertex)
		{
			const FVector3d& Normal = Surface->UnitNormals[Vertex];
			if (Surface->Positions[Vertex].X == 0.0)
			{
				SeamNormals.Add(FIntVector(FMath::RoundToInt32(Normal.X * 1e9), FMath::RoundToInt32(Normal.Y * 1e9), FMath::RoundToInt32(Normal.Z * 1e9)));
			}
			else
			{
				bInteriorsKept &= Normal.Equals(FVector3d(Surface->Data->Normals[Vertex]).GetSafeNormal(), 1e-12);
			}
		}
	}
	TestEqual(TEXT("Seam vertices share one reconciled normal"), SeamNormals.Num(), 1);
	TestTrue(TEXT("Interior normals are untouched"), bInteriorsKept);
	TestTrue(TEXT("Source data normals are untouched"), FaceData->Normals == FaceSource);
	FSnapshotFixture Unjoined({ { Body, BodyData }, { Face, FaceData } }, NoSeams);
	bool bUnjoinedKept = true;
	for (const TSharedPtr<const FCharacterTattooBuilderSkinSurface>& Surface : Unjoined.Snapshot->Surfaces)
	{
		for (int32 Vertex = 0; Vertex < Surface->Positions.Num(); ++Vertex)
		{
			bUnjoinedKept &= Surface->UnitNormals[Vertex].Equals(FVector3d(Surface->Data->Normals[Vertex]).GetSafeNormal(), 1e-12);
		}
	}
	TestTrue(TEXT("Without a seam no normal changes"), bUnjoinedKept);
	return true;
}

TATTOO_SEAM_TEST(FCharacterTattooBuilderSeamsFacingTest, "FacingContinuous")
bool FCharacterTattooBuilderSeamsFacingTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;
	using namespace UE::CharacterEditTools::Tattoo::Tests::SeamTests;

	// test_seam_facing_is_continuous_with_mismatched_imported_normals.
	const TUniquePtr<FSnapshotFixture> Pair = MakePair(true, FVector3f(0.f, 0.8f, 0.6f));
	const FCharacterTattooBuilderSkinSnapshot& Snapshot = *Pair->Snapshot;
	const FProjectionResult Result = Project(Snapshot, StampOn(Snapshot, Body, FVector2D(12.0, 12.0), 0.f, 0.7f));
	TestTrue(FString::Printf(TEXT("Projection (%s)"), *Result.Error.ToString()), Result.bSucceeded);
	const TSet<FIntPoint> BodySide = SeamSamples(Result.Patch, Snapshot.FindSurface(Body), 1.f, /*bInFacing*/ true);
	const TSet<FIntPoint> FaceSide = SeamSamples(Result.Patch, Snapshot.FindSurface(Face), 0.f, /*bInFacing*/ true);
	TestTrue(TEXT("The seam is sampled"), !BodySide.IsEmpty());
	TestTrue(TEXT("Facing is continuous across the seam"), BodySide.Num() == FaceSide.Num() && BodySide.Includes(FaceSide));
	return true;
}

#undef TATTOO_SEAM_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
