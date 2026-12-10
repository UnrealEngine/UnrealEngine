// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderProjectionTestUtils.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "Misc/AutomationTest.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderAnchors.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderUprightFrames.h"
#include "UObject/StrongObjectPtr.h"

// Upright frames with anchor history: the 9 prototype test_stamp_orientation cases and the 2 test_multi_surface cases.

namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests
{
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;

	constexpr EAutomationTestFlags UprightTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
	const FVector UprightCentre(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0);

	/**
	 * test_stamp_orientation.surface_samples: one triangle per normal, centred at InCentres[i] (default (.1 i, 0, 0)), corners p + x r + y u
	 * for (-1, -1), (1, -1), (0, 2), every corner normal = the sample normal.
	 */
	UCharacterTattooBuilderSurfaceData* UprightSurfaceSamples(const TArray<FVector>& InNormals, const TArray<FVector>& InCentres = {})
	{
		TArray<FVector3f> Positions;
		TArray<FVector3f> Normals;
		TArray<FVector2f> UVs;
		for (int32 Index = 0; Index < InNormals.Num(); ++Index)
		{
			const FVector N = InNormals[Index].GetSafeNormal();
			const FVector P = InCentres.IsValidIndex(Index) ? InCentres[Index] : FVector(0.1 * Index, 0.0, 0.0);
			const FVector Hint = FMath::Abs(N.X) < 0.8 ? FVector(1, 0, 0) : FVector(0, 1, 0);
			const FVector R = (Hint - N * Hint.Dot(N)).GetSafeNormal();
			const FVector U = R.Cross(N);
			for (const FVector2D& Corner : { FVector2D(-1, -1), FVector2D(1, -1), FVector2D(0, 2) })
			{
				Positions.Add(FVector3f(P + R * Corner.X + U * Corner.Y));
				Normals.Add(FVector3f(N));
			}
			UVs.Append({ FVector2f(0, 0), FVector2f(1, 0), FVector2f(0.5f, 1) });
		}
		return MakeCornerData(Positions, Normals, UVs);
	}

	double UprightAngleDegrees(const FVector& InA, const FVector& InB)
	{
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(InA.Dot(InB), -1.0, 1.0)));
	}

	/** Unit projection of +Z onto the plane of InNormal (the upright direction). */
	FVector UprightDirectionOf(const FVector& InNormal)
	{
		return (FVector::UnitZ() - InNormal * InNormal.Z).GetSafeNormal();
	}

	bool UprightSameFrame(const FCharacterTattooBuilderSurfaceAnchor& InA, const FCharacterTattooBuilderSurfaceAnchor& InB, double InTolerance = 1e-12)
	{
		return InA.Surface == InB.Surface && InA.Triangle == InB.Triangle && InA.Barycentric.Equals(InB.Barycentric, InTolerance) && InA.Right.Equals(InB.Right, InTolerance)
			&& InA.Up.Equals(InB.Up, InTolerance) && InA.Normal.Equals(InB.Normal, InTolerance);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightCameraRollTest, "CharacterCreationTools.TattooBuilder.UprightFrames.CameraRollInvariant",
	UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightCameraRollTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// test_all_camera_rolls_and_oblique_camera_right_keep_same_anchor: the native API takes no camera axis at all, so every sample at the
	// same point gives the same frame (single sample and continued), with up = +Z projected on the skin.
	FSnapshotFixture Fixture({ { BodySurface, UprightSurfaceSamples({ FVector(0.35, 0.9, 0.1) }) } });
	FCharacterTattooBuilderUprightFrames Frames;
	FCharacterTattooBuilderSurfaceAnchor First;
	FText Error;
	TestTrue(TEXT("First anchor"), Frames.Make(*Fixture.Snapshot, BodySurface, 0, UprightCentre, false, First, Error));
	bool bAllSame = true;
	for (int32 Index = 0; Index < 72; ++Index)
	{
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		bAllSame &= Frames.Make(*Fixture.Snapshot, BodySurface, 0, UprightCentre, Index % 2 == 0, Anchor, Error) && UprightSameFrame(Anchor, First);
	}
	TestTrue(TEXT("72 samples give the same anchor"), bAllSame);
	TestTrue(TEXT("Up is +Z on the skin"), First.Up.Dot(UprightDirectionOf(First.Normal)) > 0.999999);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightFacesTest, "CharacterCreationTools.TattooBuilder.UprightFrames.FacesPointUp", UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightFacesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// test_front_back_sides_point_up_with_left_handed_frame.
	for (const FVector& Normal : { FVector(0, 1, 0), FVector(0, -1, 0), FVector(1, 0, 0), FVector(-1, 0, 0) })
	{
		FSnapshotFixture Fixture({ { BodySurface, UprightSurfaceSamples({ Normal }) } });
		FCharacterTattooBuilderUprightFrames Frames;
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		FText Error;
		const FString What = Normal.ToString();
		TestTrue(*FString::Printf(TEXT("%s: anchor (%s)"), *What, *Error.ToString()), Frames.Make(*Fixture.Snapshot, BodySurface, 0, UprightCentre, true, Anchor, Error));
		TestTrue(*FString::Printf(TEXT("%s: up is +Z (%s)"), *What, *Anchor.Up.ToString()), Anchor.Up.Equals(FVector::UnitZ(), 1e-12));
		TestEqual(*FString::Printf(TEXT("%s: left-handed (right x up . normal = -1)"), *What), Anchor.Right.Cross(Anchor.Up).Dot(Anchor.Normal), -1.0, 1e-9);
		TestTrue(*FString::Printf(TEXT("%s: validates"), *What), UE::CharacterEditTools::Tattoo::Anchors::Resolve(*Fixture.Snapshot, Anchor, Error));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightPoseTest, "CharacterCreationTools.TattooBuilder.UprightFrames.PoseDoesNotReorient", UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightPoseTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// test_pose_rotation_shear_and_translation_do_not_reorient_reference: MakeAnchorFromHit uses the hit's surface point only; a posed
	// (rotated, sheared, moved) world position and normal give the same reference-space anchor.
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(UprightSurfaceSamples({ FVector(0.3, 0.95, 0.1) }));
	const TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(MakeTestConfig());
	Config->Surfaces[1].SurfaceData.Add(NAME_None, Data.Get());
	const TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>());
	FCharacterTattooBuilderToolInitParams Params;
	Params.Config = Config.Get();
	Params.ToolName = TEXT("TattooBuilder");
	Tool->Initialize(Params);

	FCharacterTattooBuilderSurfaceHit Hit;
	Hit.bHit = true;
	Hit.Surface = FaceSurface;
	Hit.Triangle = 0;
	Hit.Barycentric = UprightCentre;
	Hit.WorldPosition = FVector(0.0, 0.0, 0.0);
	Hit.WorldNormal = FVector(0.3, 0.95, 0.1).GetSafeNormal();
	FCharacterTattooBuilderSurfaceAnchor Expected;
	FText Error;
	TestTrue(*FString::Printf(TEXT("Reference anchor (%s)"), *Error.ToString()), Tool->MakeAnchorFromHit(Hit, false, Expected, Error));

	const auto Transform = [](const FVector& InPosition) { return FVector(7.0 - 0.5 * InPosition.Y + 0.3 * InPosition.X, -2.0 + 2.0 * InPosition.X, 9.0 + InPosition.Z); };
	FCharacterTattooBuilderSurfaceHit Posed = Hit;
	Posed.WorldPosition = Transform(Hit.WorldPosition);
	Posed.WorldNormal = FVector(0.0, 1.0, 0.0);
	Posed.bPosed = true;
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	TestTrue(TEXT("Posed anchor"), Tool->MakeAnchorFromHit(Posed, false, Anchor, Error));
	TestTrue(TEXT("The pose doesn't reorient the anchor"), UprightSameFrame(Anchor, Expected));
	TestTrue(TEXT("Continued: the same frame"), Tool->MakeAnchorFromHit(Posed, true, Anchor, Error) && UprightSameFrame(Anchor, Expected));
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightNoiseTest, "CharacterCreationTools.TattooBuilder.UprightFrames.HorizontalNoiseStable", UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightNoiseTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// test_nearly_horizontal_normal_noise_does_not_spin.
	TArray<FVector> Normals = { FVector(0.4, 0.0, FMath::Sqrt(0.84)) };
	for (int32 Index = 0; Index < 100; ++Index)
	{
		Normals.Add(FVector(1e-4 * FMath::Cos(double(Index)), 1e-4 * FMath::Sin(double(Index)), 1.0));
	}
	FSnapshotFixture Fixture({ { BodySurface, UprightSurfaceSamples(Normals) } });
	FCharacterTattooBuilderUprightFrames Frames;
	TArray<FCharacterTattooBuilderSurfaceAnchor> Anchors;
	bool bAllMade = true;
	for (int32 Index = 0; Index < Normals.Num(); ++Index)
	{
		FText Error;
		bAllMade &= Frames.Make(*Fixture.Snapshot, BodySurface, Index, UprightCentre, true, Anchors.AddDefaulted_GetRef(), Error)
			&& UE::CharacterEditTools::Tattoo::Anchors::Resolve(*Fixture.Snapshot, Anchors.Last(), Error);
	}
	TestTrue(TEXT("Every anchor is made and validates"), bAllMade);
	TestTrue(TEXT("Near-pole samples carry the prior -Y heading instead of using the fresh +X fallback"), Anchors.Num() > 1
		&& Anchors[1].Right.Dot(-FVector::UnitY()) > 0.99);
	double MaxStep = 0.0;
	for (int32 Index = 1; Index < Anchors.Num(); ++Index)
	{
		MaxStep = FMath::Max(MaxStep, UprightAngleDegrees(Anchors[Index - 1].Right, Anchors[Index].Right));
	}
	TestTrue(*FString::Printf(TEXT("Normal noise near the pole doesn't spin the frame (max step %.4f deg < 1)"), MaxStep), MaxStep < 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightRidgeTest, "CharacterCreationTools.TattooBuilder.UprightFrames.RidgeRecovery", UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightRidgeTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// test_ridge_crossing_recovers_upright_by_distance_without_tick_drift.
	TArray<FVector> Normals = { FVector(0.0, 0.4, FMath::Sqrt(0.84)), FVector(0.0, 0.1, FMath::Sqrt(0.99)), FVector(0.0, 0.0, 1.0), FVector(0.0, -0.1, FMath::Sqrt(0.99)) };
	for (int32 Index = 0; Index < 55; ++Index)
	{
		Normals.Add(FVector(0.0, -0.4, FMath::Sqrt(0.84)));
	}
	FSnapshotFixture Fixture({ { BodySurface, UprightSurfaceSamples(Normals) } });
	FCharacterTattooBuilderUprightFrames Frames;
	TArray<FCharacterTattooBuilderSurfaceAnchor> Anchors;
	bool bNoDrift = true;
	for (int32 Index = 0; Index < Normals.Num(); ++Index)
	{
		FText Error;
		FCharacterTattooBuilderSurfaceAnchor& Anchor = Anchors.AddDefaulted_GetRef();
		TestTrue(TEXT("Anchor"), Frames.Make(*Fixture.Snapshot, BodySurface, Index, UprightCentre, true, Anchor, Error));
		// Hover refresh, then a click at the same point: no extra rotation.
		for (int32 Repeat = 0; Repeat < 4; ++Repeat)
		{
			FCharacterTattooBuilderSurfaceAnchor Again;
			bNoDrift &= Frames.Make(*Fixture.Snapshot, BodySurface, Index, UprightCentre, true, Again, Error) && UprightSameFrame(Again, Anchor, 0.0);
		}
	}
	TestTrue(TEXT("Identical queries return the cached frame (no tick drift)"), bNoDrift);
	double MaxStep = 0.0;
	for (int32 Index = 1; Index < Anchors.Num(); ++Index)
	{
		MaxStep = FMath::Max(MaxStep, UprightAngleDegrees(Anchors[Index - 1].Right, Anchors[Index].Right));
	}
	TestTrue(*FString::Printf(TEXT("The turn is limited to 45 deg/cm over .1 cm steps (max %.4f deg <= 4.501)"), MaxStep), MaxStep < 4.501);
	TestTrue(TEXT("After the ridge the frame is upright again"), Anchors.Last().Up.Dot(UprightDirectionOf(Anchors.Last().Normal)) > 0.999999);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightFirstHorizontalTest, "CharacterCreationTools.TattooBuilder.UprightFrames.FirstHorizontalHit", UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightFirstHorizontalTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// test_first_horizontal_hit_has_deterministic_heading.
	for (const FVector& Normal : { FVector(0, 0, 1), FVector(0, 0, -1) })
	{
		FSnapshotFixture Fixture({ { BodySurface, UprightSurfaceSamples({ Normal }) } });
		FCharacterTattooBuilderUprightFrames Frames;
		FCharacterTattooBuilderSurfaceAnchor Anchor;
		FText Error;
		TestTrue(TEXT("Anchor"), Frames.Make(*Fixture.Snapshot, BodySurface, 0, UprightCentre, true, Anchor, Error));
		TestTrue(*FString::Printf(TEXT("%s: right is +X (%s)"), *Normal.ToString(), *Anchor.Right.ToString()), Anchor.Right.Equals(FVector::UnitX(), 1e-12));
		TestTrue(TEXT("Validates"), UE::CharacterEditTools::Tattoo::Anchors::Resolve(*Fixture.Snapshot, Anchor, Error));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightFarJumpTest, "CharacterCreationTools.TattooBuilder.UprightFrames.FarJumpResets", UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightFarJumpTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// Keep the preceding and destination normals identical at the pole so only the distance limit can break history.
	FSnapshotFixture Fixture({ { BodySurface, UprightSurfaceSamples({ FVector(0.4, 0.0, FMath::Sqrt(0.84)), FVector(0, 0, 1), FVector(0, 0, 1) },
		{ FVector(0, 0, 0), FVector(0.1, 0, 0), FVector(20, 0, 0) }) } });
	FCharacterTattooBuilderUprightFrames Frames;
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	FCharacterTattooBuilderSurfaceAnchor BeforeJump;
	FText Error;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		TestTrue(TEXT("Frame sample is made"), Frames.Make(*Fixture.Snapshot, BodySurface, Index, UprightCentre, true, Anchor, Error));
		if (Index == 1)
		{
			BeforeJump = Anchor;
		}
	}
	FCharacterTattooBuilderUprightFrames Fresh;
	FCharacterTattooBuilderSurfaceAnchor Expected;
	TestTrue(TEXT("Fresh anchor"), Fresh.Make(*Fixture.Snapshot, BodySurface, 2, UprightCentre, true, Expected, Error));
	TestTrue(TEXT("The carried pole heading differs from a fresh heading"), BeforeJump.Right.Dot(Expected.Right) < 0.5);
	TestTrue(TEXT("A 20 cm jump starts a new heading"), UprightSameFrame(Anchor, Expected));

	// ResetAnchorFrame semantics: after Reset the next continued pole sample is a fresh one.
	Frames.Make(*Fixture.Snapshot, BodySurface, 0, UprightCentre, true, Anchor, Error);
	Frames.Make(*Fixture.Snapshot, BodySurface, 1, UprightCentre, true, Anchor, Error);
	TestTrue(TEXT("Before Reset, the pole carries the oblique heading"), Anchor.Right.Dot(FVector::UnitX()) < 0.5);
	Frames.Reset();
	FCharacterTattooBuilderSurfaceAnchor AfterReset;
	Frames.Make(*Fixture.Snapshot, BodySurface, 1, UprightCentre, true, AfterReset, Error);
	Fresh.Reset();
	Fresh.Make(*Fixture.Snapshot, BodySurface, 1, UprightCentre, true, Expected, Error);
	TestTrue(TEXT("Reset drops the carried heading"), UprightSameFrame(AfterReset, Expected));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightDegenerateTest, "CharacterCreationTools.TattooBuilder.UprightFrames.DegenerateRejected", UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightDegenerateTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// test_degenerate_pose_remains_rejected: native frames come from the reference snapshot, so the degenerate cases are a degenerate
	// normal (opposite corner normals), invalid barycentrics and triangles out of range; all are refused with a reason.
	const TArray<FVector3f> Positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
	const TArray<FVector3f> Normals = { { 0, 1, 0 }, { 0, -1, 0 }, { 0, 1, 0 } };
	const TArray<FVector2f> UVs = { { 0, 0 }, { 1, 0 }, { 0, 1 } };
	FSnapshotFixture Fixture({ { BodySurface, MakeCornerData(Positions, Normals, UVs) } });
	FCharacterTattooBuilderUprightFrames Frames;
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	FText Error;
	TestFalse(TEXT("Opposite corner normals are degenerate"), Frames.Make(*Fixture.Snapshot, BodySurface, 0, FVector(0.5, 0.5, 0.0), true, Anchor, Error));
	TestTrue(*FString::Printf(TEXT("Degenerate reason (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("degenerate")));
	TestFalse(TEXT("Barycentric outside the triangle"), Frames.Make(*Fixture.Snapshot, BodySurface, 0, FVector(1.5, -0.5, 0.0), true, Anchor, Error));
	TestFalse(TEXT("Triangle out of range"), Frames.Make(*Fixture.Snapshot, BodySurface, 3, UprightCentre, true, Anchor, Error));
	TestFalse(TEXT("Unknown surface"), Frames.Make(*Fixture.Snapshot, FaceSurface, 0, UprightCentre, true, Anchor, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightManualRotationTest, "CharacterCreationTools.TattooBuilder.UprightFrames.ManualRotationUntouched", UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightManualRotationTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// test_manual_rotation_and_existing_saved_anchors_are_not_rewritten.
	FSnapshotFixture Fixture({ { BodySurface, UprightSurfaceSamples({ FVector(0, 1, 0) }) } });
	FCharacterTattooBuilderUprightFrames Frames;
	FCharacterTattooBuilderSurfaceAnchor Anchor;
	FText Error;
	TestTrue(TEXT("Anchor"), Frames.Make(*Fixture.Snapshot, BodySurface, 0, UprightCentre, true, Anchor, Error));

	const FCharacterTattooBuilderLayer Base = MakeStamp(Anchor, FVector2D(12.0, 12.0), 0.f, 3.6f);
	FCharacterTattooBuilderLayer Rotated = Base;
	Rotated.Stamp.RotationDegrees = 90.f;
	const FProjectionResult A = Project(*Fixture.Snapshot, Base);
	const FProjectionResult B = Project(*Fixture.Snapshot, Rotated);
	TestTrue(TEXT("Both project"), A.bSucceeded && B.bSucceeded && A.Patch.PerSurface[0] && B.Patch.PerSurface[0]);
	if (A.bSucceeded && B.bSucceeded && A.Patch.PerSurface[0] && B.Patch.PerSurface[0])
	{
		TestTrue(TEXT("The manual rotation changes the projection"), A.Patch.PerSurface[0]->ProjectorCorners != B.Patch.PerSurface[0]->ProjectorCorners);
	}
	TestTrue(TEXT("The manual rotation leaves the anchor frame alone"), Rotated.Stamp.Anchor == Base.Stamp.Anchor);

	// A saved right-handed (prototype v1) anchor seeds the history without being rewritten.
	FCharacterTattooBuilderSurfaceAnchor Saved = AnchorAt(*Fixture.Snapshot, BodySurface, 0, UprightCentre);
	const FVector SavedRight = Saved.Right;
	Saved.Right = -Saved.Up;
	Saved.Up = SavedRight;
	const FCharacterTattooBuilderSurfaceAnchor SavedCopy = Saved;
	Frames.Seed(*Fixture.Snapshot, Saved);
	TestTrue(TEXT("Seeding doesn't rewrite the saved anchor"), Saved == SavedCopy);
	FCharacterTattooBuilderSurfaceAnchor Continued;
	TestTrue(TEXT("The history continues from the seed"), Frames.Make(*Fixture.Snapshot, BodySurface, 0, FVector(0.3334, 0.3333, 0.3333), true, Continued, Error));
	TestEqual(TEXT("The continued frame is native (left-handed)"), Continued.Right.Cross(Continued.Up).Dot(Continued.Normal), -1.0, 1e-9);
	TestTrue(TEXT("Seeded heading carried"), Continued.Right.Dot(Saved.Right) > 0.99);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightSeamTest, "CharacterCreationTools.TattooBuilder.UprightFrames.OneHistoryAcrossSeam", UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightSeamTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// test_multi_surface.cross_region_anchor_uses_one_history_and_normal: the same seam point from Body and from Face gives one frame
	// (reconciled seam normal, connected across the surfaces).
	FSnapshotFixture Fixture({ { BodySurface, MakeHalf(-10.f, 0.f) }, { FaceSurface, MakeHalf(0.f, 10.f, 0.f, FVector3f(0.f, 0.8f, 0.6f)) } });
	TestEqual(TEXT("The seam matched"), Fixture.Snapshot->Seams.Num(), 1);
	FCharacterTattooBuilderUprightFrames Frames;
	FCharacterTattooBuilderSurfaceAnchor A;
	FCharacterTattooBuilderSurfaceAnchor B;
	FText Error;
	TestTrue(TEXT("Body anchor"), Frames.Make(*Fixture.Snapshot, BodySurface, 0, FVector(0.0, 0.5, 0.5), true, A, Error));
	const FVector BodyRight = A.Right;
	A.Right = -A.Up;
	A.Up = BodyRight;
	TestTrue(TEXT("The seeded seam frame resolves"), UE::CharacterEditTools::Tattoo::Anchors::Resolve(*Fixture.Snapshot, A, Error));
	Frames.Seed(*Fixture.Snapshot, A);
	TestTrue(TEXT("The face sample continues the seeded body history"), Frames.Make(*Fixture.Snapshot, FaceSurface, 1, FVector(0.5, 0.0, 0.5), true, B, Error));
	TestTrue(*FString::Printf(TEXT("One normal (%s vs %s)"), *A.Normal.ToString(), *B.Normal.ToString()), A.Normal.Equals(B.Normal, 1e-9));
	TestTrue(TEXT("The non-default body heading crosses the seam"), A.Right.Equals(B.Right, 1e-9));
	TestTrue(TEXT("The up axis crosses the seam"), A.Up.Equals(B.Up, 1e-9));
	TestEqual(TEXT("A keeps its surface"), A.Surface, BodySurface);
	TestEqual(TEXT("B keeps its surface"), B.Surface, FaceSurface);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUprightPrimaryRegionTest, "CharacterCreationTools.TattooBuilder.UprightFrames.PrimaryRegionKeepsFrame", UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests::UprightTestFlags)
bool FCharacterTattooBuilderUprightPrimaryRegionTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::UprightFramesTests;

	// test_multi_surface.primary_region_does_not_reset_the_frame: anchoring the same seam point from either surface projects the same patches.
	FSnapshotFixture Fixture({ { BodySurface, MakeHalf(-10.f, 0.f) }, { FaceSurface, MakeHalf(0.f, 10.f) } });
	FCharacterTattooBuilderUprightFrames BodyFrames;
	FCharacterTattooBuilderUprightFrames FaceFrames;
	FCharacterTattooBuilderSurfaceAnchor A;
	FCharacterTattooBuilderSurfaceAnchor B;
	FText Error;
	TestTrue(TEXT("Body anchor"), BodyFrames.Make(*Fixture.Snapshot, BodySurface, 0, FVector(0.0, 0.5, 0.5), true, A, Error));
	TestTrue(TEXT("Face anchor"), FaceFrames.Make(*Fixture.Snapshot, FaceSurface, 1, FVector(0.5, 0.0, 0.5), true, B, Error));
	const FProjectionResult PA = Project(*Fixture.Snapshot, MakeStamp(A, FVector2D(12.0, 12.0), 35.f));
	const FProjectionResult PB = Project(*Fixture.Snapshot, MakeStamp(B, FVector2D(12.0, 12.0), 35.f));
	if (!TestTrue(TEXT("Both project"), PA.bSucceeded && PB.bSucceeded))
	{
		return false;
	}
	if (!TestTrue(TEXT("Both projections contain body and face data"), PA.Patch.PerSurface.Num() >= 2 && PB.Patch.PerSurface.Num() >= 2))
	{
		return false;
	}
	for (int32 Surface = 0; Surface < 2; ++Surface)
	{
		TestEqual(*FString::Printf(TEXT("Surface %d: same coverage"), Surface), Coverage(PA.Patch, Surface), Coverage(PB.Patch, Surface), 1e-9);
	}
	TestEqual(TEXT("Same triangle count"), PA.Patch.NumTriangles, PB.Patch.NumTriangles);
	TestEqual(TEXT("The stamp covers both surfaces"), AffectedSurfaces(PA.Patch).Num(), 2);

	// Compare artwork projector coordinates at matching render-triangle UVs, not only symmetric footprint coverage.
	bool bSameProjectorCoordinates = true;
	int32 MatchedCorners = 0;
	for (int32 Surface = 0; Surface < 2; ++Surface)
	{
		const TSharedPtr<const FCharacterTattooBuilderStampPatch>& PatchA = PA.Patch.PerSurface[Surface];
		const TSharedPtr<const FCharacterTattooBuilderStampPatch>& PatchB = PB.Patch.PerSurface[Surface];
		if (!PatchA || !PatchB || PatchA->TargetUVs.Num() != PatchA->ProjectorCorners.Num()
			|| PatchB->TargetUVs.Num() != PatchB->ProjectorCorners.Num()
			|| PatchA->TargetUVs.Num() != PatchA->SurfaceTriangles.Num() * 3
			|| PatchB->TargetUVs.Num() != PatchB->SurfaceTriangles.Num() * 3)
		{
			bSameProjectorCoordinates = false;
			continue;
		}

		for (int32 CornerA = 0; CornerA < PatchA->TargetUVs.Num(); ++CornerA)
		{
			const int32 TriangleA = PatchA->SurfaceTriangles[CornerA / 3];
			int32 MatchingCorner = INDEX_NONE;
			for (int32 CornerB = 0; CornerB < PatchB->TargetUVs.Num(); ++CornerB)
			{
				if (PatchB->SurfaceTriangles[CornerB / 3] == TriangleA && PatchA->TargetUVs[CornerA].Equals(PatchB->TargetUVs[CornerB], 1e-5f))
				{
					MatchingCorner = CornerB;
					break;
				}
			}
			if (MatchingCorner == INDEX_NONE)
			{
				bSameProjectorCoordinates = false;
				continue;
			}
			++MatchedCorners;
			bSameProjectorCoordinates &= PatchA->ProjectorCorners[CornerA].Equals(PatchB->ProjectorCorners[MatchingCorner], 1e-4f);
		}
	}
	TestTrue(TEXT("Matching surface UVs retain the same artwork orientation"), bSameProjectorCoordinates && MatchedCorners > 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
