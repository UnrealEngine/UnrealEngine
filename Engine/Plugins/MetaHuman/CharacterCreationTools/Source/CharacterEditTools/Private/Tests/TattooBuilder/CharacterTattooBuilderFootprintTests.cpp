// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderProjectionTestUtils.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "Misc/AutomationTest.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderStampFootprint.h"
#include "UObject/StrongObjectPtr.h"

// Stamp footprints on the UV canvases: the prototype test_uv_projection behaviours (not 1:1) on the native footprint
// builder, the transfer inverse and the tool's GetStampFootprints.

namespace UE::CharacterEditTools::Tattoo::Tests::FootprintTests
{
	using namespace UE::CharacterEditTools::Tattoo::Tests::Projection;

	constexpr EAutomationTestFlags FootprintTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
	const FName FootprintBodyId = TEXT("m_med");
	const FVector FootprintCentre(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0);

	/** uv_projection.feather. */
	double PrototypeFeather(double InFacing, double InMinimum)
	{
		const double T = FMath::Clamp((InFacing - InMinimum) / 0.2, 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	}

	double FootprintTriangleArea(const FVector2f& InA, const FVector2f& InB, const FVector2f& InC)
	{
		return FMath::Abs((double(InB.X) - InA.X) * (double(InC.Y) - InA.Y) - (double(InB.Y) - InA.Y) * (double(InC.X) - InA.X)) * 0.5;
	}

	double FootprintSumArea(const TArray<FVector2f>& InCorners)
	{
		double Sum = 0.0;
		for (int32 Index = 0; Index + 2 < InCorners.Num(); Index += 3)
		{
			Sum += FootprintTriangleArea(InCorners[Index], InCorners[Index + 1], InCorners[Index + 2]);
		}
		return Sum;
	}

	/** test_uv_projection.mapping: the transfer target (UV0) triangles InTarget with source = .4 p + (.5, .1) unless InSource is given. */
	void SetFootprintTransfer(TNotNull<UCharacterTattooBuilderSurfaceData*> InOutData, const TArray<FVector2f>& InTarget, const TArray<FVector2f>& InSource = {})
	{
		InOutData->TransferTargetUVs = InTarget;
		InOutData->TransferSourceUVs.Reset();
		for (int32 Index = 0; Index < InTarget.Num(); ++Index)
		{
			InOutData->TransferSourceUVs.Add(InSource.IsValidIndex(Index) ? InSource[Index] : InTarget[Index] * 0.4f + FVector2f(0.5f, 0.1f));
		}
		InOutData->AuthoringTriangleUVs = InOutData->TransferSourceUVs;
		InOutData->MappingRevision = FString::Printf(TEXT("%s-mapping-%d"), *InOutData->Revision, InTarget.Num());
		InOutData->LayoutRevision = InOutData->MappingRevision;
	}

	/** The full UV0 square as two triangles. */
	TArray<FVector2f> FootprintFullSquare()
	{
		TArray<FVector2f> Corners;
		AppendQuad(Corners, 0.f, 0.f, 1.f, 1.f);
		return Corners;
	}

	/** One patch triangle: projector corners (u, v, 0, facing) and the surface UV0. */
	FCharacterTattooBuilderStampPatch MakeFootprintPatch(const TArray<FVector4f>& InProjector, const TArray<FVector2f>& InUV0)
	{
		FCharacterTattooBuilderStampPatch Patch;
		Patch.ProjectorCorners = InProjector;
		Patch.TargetUVs = InUV0;
		for (int32 Index = 0; Index + 2 < InUV0.Num(); Index += 3)
		{
			Patch.SurfaceTriangles.Add(0);
		}
		return Patch;
	}

	/**
	 * Face (Native): a 4 x 4 grid of 5 cm cells, x -10..10. Body m_med (Transfer): the same grid at x -30..-10 with a transfer covering the whole
	 * UV0 square (source .4 p + (.5, .1)). Seam { Body, Face } at x = -10.
	 */
	struct FFootprintFixture
	{
		TStrongObjectPtr<UTexture2D> Art;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Face;
		TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Body;
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config;
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool;

		FFootprintFixture()
		{
			Art.Reset(MakeSolidTexture(FColor::Red, 8));
			Face.Reset(MakeGridSurfaceData(4, 4, 5.f, true, TEXT("fp-face")));
			Body.Reset(MakeGridSurfaceData(4, 4, 5.f, true, TEXT("fp-body")));
			for (FVector3f& Position : Body->Positions)
			{
				Position.X -= 20.f;
			}
			FinalizeTestGeometry(Body.Get());
			SetFootprintTransfer(Body.Get(), FootprintFullSquare());
			Config.Reset(MakeTestConfigWithBodies({ { FootprintBodyId, Body.Get() } }, Art.Get(), Face.Get()));
			for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
			{
				ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
			}
			Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::CPU;
			Tool.Reset(NewObject<UCharacterEditTattooBuilderTool>());
			FCharacterTattooBuilderToolInitParams Params;
			Params.Config = Config.Get();
			Params.BodyId = FootprintBodyId;
			Params.ToolName = TEXT("TattooBuilder");
			Tool->Initialize(Params);
		}

		~FFootprintFixture()
		{
			Tool->Shutdown();
		}

		FGuid AddStamp(FName InSurface, int32 InTriangle, const FVector& InBarycentric, const FVector2D& InSizeCm, FText& OutError) const
		{
			FCharacterTattooBuilderSurfaceAnchor Anchor;
			if (!Tool->MakeAnchorFromSurfacePoint(InSurface, InTriangle, InBarycentric, Anchor, OutError))
			{
				return FGuid();
			}
			return Tool->AddStamp(Art.Get(), Anchor, InSizeCm, 0.f, 0.f, OutError);
		}

		/** GetStampFootprints, waiting for the projections when they are pending. */
		bool Footprints(FName InSurface, TArray<FCharacterTattooBuilderStampFootprint>& OutFootprints) const
		{
			if (Tool->GetStampFootprints(InSurface, OutFootprints))
			{
				return true;
			}
			Tool->WaitForIdle(10.f);
			return Tool->GetStampFootprints(InSurface, OutFootprints);
		}
	};

	/** Face triangle 18 is near the face centre (cell 1, 2); body triangle 22 has corners 1 and 2 on the seam x = -10. */
	constexpr int32 FootprintFaceTriangle = 18;
	constexpr int32 FootprintSeamTriangle = 22;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderFootprintFaceNativeTest, "CharacterCreationTools.TattooBuilder.Footprint.FaceNative", UE::CharacterEditTools::Tattoo::Tests::FootprintTests::FootprintTestFlags)
bool FCharacterTattooBuilderFootprintFaceNativeTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::FootprintTests;

	// test_one_stamp_both_views_preserves_recipe_and_native_face_uv: a face stamp's footprint is its patch in UV0, the recipe is not edited.
	FFootprintFixture Fixture;
	FText Error;
	const FGuid Stamp = Fixture.AddStamp(FaceSurface, FootprintFaceTriangle, FootprintCentre, FVector2D(6.0, 6.0), Error);
	if (!TestTrue(*FString::Printf(TEXT("Face stamp added (%s)"), *Error.ToString()), Stamp.IsValid()))
	{
		return false;
	}
	const FCharacterTattooBuilderState Before = Fixture.Tool->GetState();
	int32 Commits = 0;
	Fixture.Tool->OnCommitted.AddLambda([&Commits](FConstStructView) { ++Commits; });

	TArray<FCharacterTattooBuilderStampFootprint> Footprints;
	TestTrue(TEXT("Footprints are ready after the projection"), Fixture.Footprints(FaceSurface, Footprints));
	if (!TestEqual(TEXT("One face footprint"), Footprints.Num(), 1))
	{
		return false;
	}
	const FCharacterTattooBuilderStampFootprint& Footprint = Footprints[0];
	TestEqual(TEXT("LayerId"), Footprint.LayerId, Stamp);
	TestEqual(TEXT("Surface"), Footprint.Surface, FaceSurface);
	TestTrue(TEXT("3 canvas, artwork UVs and feathers per triangle"), Footprint.CanvasUVs.Num() > 0 && Footprint.CanvasUVs.Num() % 3 == 0
		&& Footprint.ArtworkUVs.Num() == Footprint.CanvasUVs.Num() && Footprint.Feather.Num() == Footprint.CanvasUVs.Num());
	// UV0 = .045 per cm on both axes (MakeGridSurfaceData), so a 6 x 6 cm stamp covers 36 * .045^2 of the canvas; the artwork its full square.
	TestEqual(TEXT("Canvas area = the stamp's UV0 area"), FootprintSumArea(Footprint.CanvasUVs), 36.0 * 0.045 * 0.045, 1e-5);
	TestEqual(TEXT("Artwork area = the full artwork"), FootprintSumArea(Footprint.ArtworkUVs), 1.0, 1e-5);
	bool bFlat = true;
	for (const float Feather : Footprint.Feather)
	{
		bFlat &= FMath::IsNearlyEqual(Feather, 1.f, 1e-6f);
	}
	TestTrue(TEXT("Flat skin facing the projector: feather 1"), bFlat);
	TestFalse(TEXT("No ambiguous note on a Native surface"), Footprint.bAmbiguousOverlap);

	TArray<FCharacterTattooBuilderStampFootprint> BodyFootprints;
	TestTrue(TEXT("Body footprints ready"), Fixture.Footprints(BodySurface, BodyFootprints));
	TestEqual(TEXT("The face stamp doesn't reach the body"), BodyFootprints.Num(), 0);
	TestTrue(TEXT("Footprints never edit the recipe"), Fixture.Tool->GetState() == Before && Fixture.Tool->GetWorkingState() == Before);
	TestEqual(TEXT("No commit"), Commits, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderFootprintBodyTransferTest, "CharacterCreationTools.TattooBuilder.Footprint.BodyTransfer", UE::CharacterEditTools::Tattoo::Tests::FootprintTests::FootprintTestFlags)
bool FCharacterTattooBuilderFootprintBodyTransferTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::FootprintTests;

	using namespace UE::CharacterEditTools::Tattoo::Footprint;

	// test_body_coverage_uses_authoring_layout_and_keeps_artwork_coordinates.
	{
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(MakeGridSurfaceData(2, 2, 5.f, false, TEXT("fp-transfer")));
		SetFootprintTransfer(Data.Get(), FootprintFullSquare());
		const FCharacterTattooBuilderTransferInverse Inverse(Data.Get());
		const FCharacterTattooBuilderStampPatch Patch = MakeFootprintPatch({ FVector4f(0.f, 0.f, 0.f, 1.f), FVector4f(1.f, 0.f, 0.f, 1.f), FVector4f(0.f, 1.f, 0.f, 1.f) }, { { 0.2f, 0.2f }, { 0.6f, 0.2f }, { 0.2f, 0.6f } });
		FCharacterTattooBuilderStampFootprint Footprint;
		FText Error;
		TestTrue(*FString::Printf(TEXT("Transfer footprint (%s)"), *Error.ToString()), Build(Patch, &Inverse, 0.25f, 120000, Footprint, Error));
		TestTrue(TEXT("The quad diagonal cuts the triangle"), Footprint.CanvasUVs.Num() > 3);
		TestEqual(TEXT("Canvas area = UV0 area * .16"), FootprintSumArea(Footprint.CanvasUVs), 0.08 * 0.16, 1e-7);
		TestEqual(TEXT("Artwork area kept"), FootprintSumArea(Footprint.ArtworkUVs), 0.5, 1e-7);
		bool bMapped = true;
		for (int32 Index = 0; Index < Footprint.CanvasUVs.Num(); ++Index)
		{
			// UV0 = (.2 + .4 u, .2 + .4 v) on the patch, canvas = .4 UV0 + (.5, .1).
			const FVector2f& Art = Footprint.ArtworkUVs[Index];
			bMapped &= Footprint.CanvasUVs[Index].Equals(FVector2f(0.58f + 0.16f * Art.X, 0.18f + 0.16f * Art.Y), 1e-5f);
		}
		TestTrue(TEXT("Canvas UVs are the authoring UVs of the artwork points"), bMapped);
	}

	// test_subdivided_body_inverse_preserves_cuts: transfer triangles with the other diagonal and an authoring cut.
	{
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(MakeGridSurfaceData(2, 2, 5.f, false, TEXT("fp-split")));
		SetFootprintTransfer(Data.Get(), { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 }, { 0, 1 } },
			{ { 0.05f, 0.05f }, { 0.45f, 0.05f }, { 0.05f, 0.45f }, { 0.55f, 0.55f }, { 0.95f, 0.55f }, { 0.55f, 0.95f } });
		const FCharacterTattooBuilderTransferInverse Inverse(Data.Get());
		const FCharacterTattooBuilderStampPatch Patch = MakeFootprintPatch({ FVector4f(0.f, 0.f, 0.f, 1.f), FVector4f(1.f, 0.f, 0.f, 1.f), FVector4f(1.f, 1.f, 0.f, 1.f) }, { { 0, 0 }, { 1, 0 }, { 1, 1 } });
		FCharacterTattooBuilderStampFootprint Footprint;
		FText Error;
		TestTrue(*FString::Printf(TEXT("Split footprint (%s)"), *Error.ToString()), Build(Patch, &Inverse, 0.25f, 120000, Footprint, Error));
		TestTrue(TEXT("More than one piece"), Footprint.CanvasUVs.Num() > 3);
		bool bCutKept = true;
		bool bMapped = true;
		for (int32 Index = 0; Index + 2 < Footprint.CanvasUVs.Num(); Index += 3)
		{
			const bool bLow = Footprint.CanvasUVs[Index].X < 0.5f;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const FVector2f& Canvas = Footprint.CanvasUVs[Index + Corner];
				const FVector2f& P = Footprint.ArtworkUVs[Index + Corner];
				bCutKept &= bLow ? (Canvas.X < 0.5f && Canvas.Y < 0.5f) : (Canvas.X > 0.5f && Canvas.Y > 0.5f);
				const FVector2f Expected = bLow ? FVector2f(0.05f + 0.4f * P.X, 0.05f + 0.4f * P.Y) : FVector2f(0.55f + 0.4f * (P.X + P.Y - 1.f), 0.55f + 0.4f * (1.f - P.X));
				bMapped &= Canvas.Equals(Expected, 1e-5f);
			}
		}
		TestTrue(TEXT("Every piece stays on one side of the authoring cut"), bCutKept);
		TestTrue(TEXT("Every piece maps through its own transfer triangle"), bMapped);
		TestEqual(TEXT("Artwork area kept across the cut"), FootprintSumArea(Footprint.ArtworkUVs), 0.5, 1e-7);
	}

	// Through the tool: a body stamp's footprint lies in the authoring (TattooUV) region of the transfer.
	FFootprintFixture Fixture;
	FText Error;
	const FGuid Stamp = Fixture.AddStamp(BodySurface, 10, FootprintCentre, FVector2D(4.0, 4.0), Error);
	TestTrue(*FString::Printf(TEXT("Body stamp (%s)"), *Error.ToString()), Stamp.IsValid());
	TArray<FCharacterTattooBuilderStampFootprint> Footprints;
	TestTrue(TEXT("Body footprints ready"), Fixture.Footprints(BodySurface, Footprints));
	if (TestEqual(TEXT("One body footprint"), Footprints.Num(), 1))
	{
		bool bInside = true;
		for (const FVector2f& UV : Footprints[0].CanvasUVs)
		{
			bInside &= UV.X >= 0.5f - 1e-5f && UV.X <= 0.9f + 1e-5f && UV.Y >= 0.1f - 1e-5f && UV.Y <= 0.5f + 1e-5f;
		}
		TestTrue(TEXT("Canvas UVs are TattooUV (inside the transfer source region)"), bInside);
		TestEqual(TEXT("Canvas area = 16 cm2 * .045^2 * .16"), FootprintSumArea(Footprints[0].CanvasUVs), 16.0 * 0.045 * 0.045 * 0.16, 1e-6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderFootprintFeatherTest, "CharacterCreationTools.TattooBuilder.Footprint.Feather", UE::CharacterEditTools::Tattoo::Tests::FootprintTests::FootprintTestFlags)
bool FCharacterTattooBuilderFootprintFeatherTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::FootprintTests;

	using namespace UE::CharacterEditTools::Tattoo::Footprint;

	// test_facing_feather_bound_and_triangle_area_preserved: facing .25 -> .45 across u; the 17 knots approximate the smoothstep to .003.
	const FCharacterTattooBuilderStampPatch Patch = MakeFootprintPatch({ FVector4f(0.f, 0.f, 0.f, 0.25f), FVector4f(1.f, 0.f, 0.f, 0.45f), FVector4f(0.f, 1.f, 0.f, 0.25f) }, { { 0, 0 }, { 1, 0 }, { 0, 1 } });
	FCharacterTattooBuilderStampFootprint Footprint;
	FText Error;
	TestTrue(TEXT("Feathered footprint"), Build(Patch, nullptr, 0.25f, 120000, Footprint, Error));
	TestTrue(TEXT("The ramp splits the triangle"), Footprint.CanvasUVs.Num() > 3);
	TestEqual(TEXT("Area kept"), FootprintSumArea(Footprint.ArtworkUVs), 0.5, 1e-7);
	double MaxError = 0.0;
	for (int32 Index = 0; Index + 2 < Footprint.CanvasUVs.Num(); Index += 3)
	{
		for (const FVector& W : { FVector(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0), FVector(0.1, 0.6, 0.3), FVector(0.7, 0.2, 0.1) })
		{
			const double X = W.X * Footprint.ArtworkUVs[Index].X + W.Y * Footprint.ArtworkUVs[Index + 1].X + W.Z * Footprint.ArtworkUVs[Index + 2].X;
			const double Alpha = W.X * Footprint.Feather[Index] + W.Y * Footprint.Feather[Index + 1] + W.Z * Footprint.Feather[Index + 2];
			MaxError = FMath::Max(MaxError, FMath::Abs(Alpha - FootprintTests::PrototypeFeather(0.25 + 0.2 * X, 0.25)));
		}
	}
	TestTrue(*FString::Printf(TEXT("Piecewise feather within .003 of the smoothstep (max %.5f)"), MaxError), MaxError <= 0.003);
	float MinFeather = 1.f;
	float MaxFeather = 0.f;
	for (const float Value : Footprint.Feather)
	{
		MinFeather = FMath::Min(MinFeather, Value);
		MaxFeather = FMath::Max(MaxFeather, Value);
	}
	TestEqual(TEXT("Feather 0 at MinFacing"), MinFeather, 0.f, 1e-6f);
	TestEqual(TEXT("Feather 1 at MinFacing + .2"), MaxFeather, 1.f, 1e-6f);

	// Below MinFacing everywhere: feather 0 (the projection already clipped there; the footprint keeps what it is given).
	const FCharacterTattooBuilderStampPatch Flat = MakeFootprintPatch({ FVector4f(0.f, 0.f, 0.f, 1.f), FVector4f(1.f, 0.f, 0.f, 1.f), FVector4f(0.f, 1.f, 0.f, 1.f) }, { { 0, 0 }, { 1, 0 }, { 0, 1 } });
	TestTrue(TEXT("Flat footprint"), Build(Flat, nullptr, 0.25f, 120000, Footprint, Error));
	TestEqual(TEXT("A triangle facing the projector is not split"), Footprint.CanvasUVs.Num(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderFootprintCoverageTest, "CharacterCreationTools.TattooBuilder.Footprint.CoverageCheck", UE::CharacterEditTools::Tattoo::Tests::FootprintTests::FootprintTestFlags)
bool FCharacterTattooBuilderFootprintCoverageTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::FootprintTests;

	using namespace UE::CharacterEditTools::Tattoo::Footprint;

	const FCharacterTattooBuilderStampPatch Patch = MakeFootprintPatch({ FVector4f(0.f, 0.f, 0.f, 1.f), FVector4f(1.f, 0.f, 0.f, 1.f), FVector4f(0.f, 1.f, 0.f, 1.f) }, { { 0.1f, 0.1f }, { 0.9f, 0.1f }, { 0.1f, 0.9f } });

	// test_inverse_rejects_uncovered_or_duplicated_native_area: a transfer covering half the UV0 square leaves part of the patch uncovered.
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Half(MakeGridSurfaceData(2, 2, 5.f, false, TEXT("fp-half")));
	SetFootprintTransfer(Half.Get(), { { 0, 0 }, { 1, 0 }, { 1, 1 } });
	FCharacterTattooBuilderStampFootprint Footprint;
	FText Error;
	const FCharacterTattooBuilderTransferInverse HalfInverse(Half.Get());
	TestFalse(TEXT("Uncovered patch area is refused"), Build(Patch, &HalfInverse, 0.25f, 120000, Footprint, Error));
	TestTrue(*FString::Printf(TEXT("Prototype reason (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("incomplete or ambiguous")));

	// A target region mapped twice to different authoring places: kept, with the AmbiguousOverlap note (drawn hatched).
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Twice(MakeGridSurfaceData(2, 2, 5.f, false, TEXT("fp-twice")));
	TArray<FVector2f> Target = FootprintFullSquare();
	Target.Append(FootprintFullSquare());
	TArray<FVector2f> Source;
	for (const FVector2f& P : FootprintFullSquare())
	{
		Source.Add(P * 0.4f + FVector2f(0.05f, 0.05f));
	}
	for (const FVector2f& P : FootprintFullSquare())
	{
		Source.Add(P * 0.4f + FVector2f(0.55f, 0.55f));
	}
	SetFootprintTransfer(Twice.Get(), Target, Source);
	const FCharacterTattooBuilderTransferInverse TwiceInverse(Twice.Get());
	TestTrue(*FString::Printf(TEXT("Overlapping targets still cover once (%s)"), *Error.ToString()), Build(Patch, &TwiceInverse, 0.25f, 120000, Footprint, Error));
	TestTrue(TEXT("The footprint gets the AmbiguousOverlap note"), Footprint.bAmbiguousOverlap);

	// Three coincident pieces cover one triangle, not three pairwise areas; coverage must use the actual union.
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Triple(MakeGridSurfaceData(2, 2, 5.f, false, TEXT("fp-triple")));
	TArray<FVector2f> TripleTarget;
	TArray<FVector2f> TripleSource;
	for (int32 Copy = 0; Copy < 3; ++Copy)
	{
		const TArray<FVector2f> Square = FootprintFullSquare();
		TripleTarget.Append(Square);
		for (const FVector2f& Point : Square)
		{
			TripleSource.Add(Point * 0.4f + FVector2f(0.5f, 0.1f));
		}
	}
	SetFootprintTransfer(Triple.Get(), TripleTarget, TripleSource);
	const FCharacterTattooBuilderTransferInverse TripleInverse(Triple.Get());
	TestTrue(*FString::Printf(TEXT("Triple-overlap coverage (%s)"), *Error.ToString()), Build(Patch, &TripleInverse, 0.25f, 120000, Footprint, Error));
	TestFalse(TEXT("Identical triple mappings are not ambiguous"), Footprint.bAmbiguousOverlap);

	// A positive overlap smaller than MinArea still needs the source-UV ambiguity check.
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> TinyOverlap(MakeGridSurfaceData(2, 2, 5.f, false, TEXT("fp-tiny-overlap")));
	const float TinyDelta = 1e-8f;
	const float TinyEdge = 1e-4f;
	const TArray<FVector2f> TinyTarget = { { 0.f, 0.f }, { TinyEdge, 0.f }, { 0.f, TinyEdge },
		{ TinyEdge - TinyDelta, 0.f }, { 2.f * TinyEdge - TinyDelta, 0.f }, { TinyEdge - TinyDelta, TinyEdge } };
	TArray<FVector2f> TinySource;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		TinySource.Add(TinyTarget[Index]);
	}
	for (int32 Index = 3; Index < TinyTarget.Num(); ++Index)
	{
		TinySource.Add(TinyTarget[Index] + FVector2f(0.2f, 0.2f));
	}
	SetFootprintTransfer(TinyOverlap.Get(), TinyTarget, TinySource);
	const FCharacterTattooBuilderTransferInverse TinyOverlapInverse(TinyOverlap.Get());
	const FVector2f TinyPatch[3] = { { 0.f, 0.f }, { 3.f * TinyEdge, 0.f }, { 0.f, 3.f * TinyEdge } };
	TArray<FVector2f> TinyCanvas;
	TArray<FVector3f> TinyWeights;
	double TinyCoveredArea = 0.0;
	bool bTinyAmbiguous = false;
	TestTrue(TEXT("Tiny-overlap mapping completes"), TinyOverlapInverse.MapTriangle(TinyPatch, 1000, TinyCanvas, TinyWeights, TinyCoveredArea, bTinyAmbiguous));
	TestTrue(TEXT("Tiny positive overlap is marked ambiguous"), bTinyAmbiguous);

	// A clean transfer: no note.
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Clean(MakeGridSurfaceData(2, 2, 5.f, false, TEXT("fp-clean")));
	SetFootprintTransfer(Clean.Get(), FootprintFullSquare());
	const FCharacterTattooBuilderTransferInverse CleanInverse(Clean.Get());
	TestTrue(TEXT("Clean transfer"), Build(Patch, &CleanInverse, 0.25f, 120000, Footprint, Error));
	TestFalse(TEXT("No note on a clean transfer"), Footprint.bAmbiguousOverlap);

	// Non-finite input is refused.
	FCharacterTattooBuilderStampPatch Bad = Patch;
	Bad.TargetUVs[1].X = std::numeric_limits<float>::quiet_NaN();
	TestFalse(TEXT("Non-finite triangle"), Build(Bad, nullptr, 0.25f, 120000, Footprint, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderFootprintBudgetTest, "CharacterCreationTools.TattooBuilder.Footprint.Budget", UE::CharacterEditTools::Tattoo::Tests::FootprintTests::FootprintTestFlags)
bool FCharacterTattooBuilderFootprintBudgetTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::FootprintTests;

	using namespace UE::CharacterEditTools::Tattoo::Footprint;

	// test_cancel_stale_and_geometry_budget_never_return_partial_payload (budget part).
	const FCharacterTattooBuilderStampPatch Ramp = MakeFootprintPatch({ FVector4f(0.f, 0.f, 0.f, 0.25f), FVector4f(1.f, 0.f, 0.f, 0.45f), FVector4f(0.f, 1.f, 0.f, 0.25f) }, { { 0, 0 }, { 1, 0 }, { 0, 1 } });
	FCharacterTattooBuilderStampFootprint Footprint;
	FText Error;
	TestFalse(TEXT("Over the triangle budget"), Build(Ramp, nullptr, 0.25f, 2, Footprint, Error));
	TestTrue(*FString::Printf(TEXT("Budget reason (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("budget")));

	// Dense overlapping transfer pieces exhaust pair-work budget before footprint tessellation can grow without bound.
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Dense(MakeGridSurfaceData(2, 2, 5.f, false, TEXT("fp-dense")));
	TArray<FVector2f> DenseTarget;
	TArray<FVector2f> DenseSource;
	for (int32 Copy = 0; Copy < 5; ++Copy)
	{
		const TArray<FVector2f> Square = FootprintFullSquare();
		DenseTarget.Append(Square);
		for (const FVector2f& Point : Square)
		{
			DenseSource.Add(Point * 0.4f + FVector2f(0.5f, 0.1f));
		}
	}
	SetFootprintTransfer(Dense.Get(), DenseTarget, DenseSource);
	const FCharacterTattooBuilderTransferInverse DenseInverse(Dense.Get());
	TestFalse(TEXT("Dense overlap work is refused at the budget"), Build(Ramp, &DenseInverse, 0.25f, 1, Footprint, Error));
	TestTrue(*FString::Printf(TEXT("Dense-overlap budget reason (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("budget")));

	// The tool: Limits.MaxFootprintTriangles bounds a surface's footprints; a stamp over it is left out (nothing partial).
	FFootprintFixture Fixture;
	const FGuid Stamp = Fixture.AddStamp(FaceSurface, FootprintFaceTriangle, FootprintCentre, FVector2D(6.0, 6.0), Error);
	TestTrue(TEXT("Stamp"), Stamp.IsValid());
	TArray<FCharacterTattooBuilderStampFootprint> Footprints;
	Fixture.Footprints(FaceSurface, Footprints);
	const int32 Triangles = Footprints.Num() == 1 ? Footprints[0].CanvasUVs.Num() / 3 : 0;
	TestTrue(TEXT("The stamp has triangles"), Triangles > 1);
	Fixture.Config->Limits.MaxFootprintTriangles = Triangles - 1;
	FText Unused;
	Fixture.Tool->SetLayerOpacity(Stamp, 0.9f, Unused);
	TestTrue(TEXT("Ready"), Fixture.Footprints(FaceSurface, Footprints));
	TestEqual(TEXT("A footprint over the budget is not drawn"), Footprints.Num(), 0);
	Fixture.Config->Limits.MaxFootprintTriangles = 120000;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderFootprintCacheTest, "CharacterCreationTools.TattooBuilder.Footprint.CachePresentationOnly", UE::CharacterEditTools::Tattoo::Tests::FootprintTests::FootprintTestFlags)
bool FCharacterTattooBuilderFootprintCacheTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::FootprintTests;

	// test_ui_edits_and_uv_changes_do_not_reproject_or_change_stamp_signature, test_hide_opacity_zero_and_delete_clear_coverage_and_show_reuses_cache,
	// test_resize_and_rotation_update_geometry.
	FFootprintFixture Fixture;
	FText Error;
	const FGuid Stamp = Fixture.AddStamp(FaceSurface, FootprintFaceTriangle, FootprintCentre, FVector2D(6.0, 6.0), Error);
	TArray<FCharacterTattooBuilderStampFootprint> First;
	TestTrue(TEXT("Ready"), Fixture.Footprints(FaceSurface, First));
	if (!TestEqual(TEXT("One footprint"), First.Num(), 1))
	{
		return false;
	}

	// Presentation edits are answered from the cache at once (no projection pending), with the same geometry.
	auto ExpectCached = [this, &Fixture, &First](const TCHAR* InWhat)
	{
		TArray<FCharacterTattooBuilderStampFootprint> Now;
		TestTrue(*FString::Printf(TEXT("%s: ready without a new projection"), InWhat), Fixture.Tool->GetStampFootprints(FaceSurface, Now));
		TestTrue(*FString::Printf(TEXT("%s: same geometry"), InWhat), Now.Num() == 1 && Now[0].CanvasUVs == First[0].CanvasUVs && Now[0].Feather == First[0].Feather);
	};
	Fixture.Tool->SetLayerOpacity(Stamp, 0.4f, Error);
	ExpectCached(TEXT("Opacity"));
	Fixture.Tool->RenameLayer(Stamp, TEXT("Renamed"), Error);
	ExpectCached(TEXT("Rename"));
	FCharacterTattooBuilderUVPlacement Placement;
	Placement.Surface = FaceSurface;
	Placement.Center = FVector2D(0.5, 0.5);
	Placement.Size = FVector2D(0.2, 0.2);
	Fixture.Tool->AddUVLayer(Fixture.Art.Get(), Placement, false, Error);
	ExpectCached(TEXT("A UV layer added"));

	TArray<FCharacterTattooBuilderStampFootprint> Now;
	Fixture.Tool->SetLayerVisible(Stamp, false, Error);
	TestTrue(TEXT("Hidden: ready"), Fixture.Tool->GetStampFootprints(FaceSurface, Now));
	TestEqual(TEXT("Hidden: no coverage"), Now.Num(), 0);
	Fixture.Tool->SetLayerVisible(Stamp, true, Error);
	ExpectCached(TEXT("Shown again"));
	Fixture.Tool->SetLayerOpacity(Stamp, 0.f, Error);
	TestTrue(TEXT("Zero opacity: ready"), Fixture.Tool->GetStampFootprints(FaceSurface, Now));
	TestEqual(TEXT("Zero opacity: no coverage"), Now.Num(), 0);
	Fixture.Tool->SetLayerOpacity(Stamp, 1.f, Error);

	// Geometry edits change the footprint.
	FCharacterTattooBuilderLayer Layer;
	Fixture.Tool->GetLayer(Stamp, Layer);
	Fixture.Tool->SetStampTransform(Stamp, FVector2D(4.0, 4.0), 30.f, Layer.Stamp.DepthCm, Error);
	TestTrue(TEXT("Resized: ready after the projection"), Fixture.Footprints(FaceSurface, Now));
	TestTrue(TEXT("Resized: one footprint"), Now.Num() == 1);
	if (Now.Num() == 1)
	{
		TestEqual(TEXT("Resized: the canvas area follows the size"), FootprintSumArea(Now[0].CanvasUVs), 16.0 * 0.045 * 0.045, 1e-5);
	}
	Fixture.Tool->RemoveLayer(Stamp, Error);
	TestTrue(TEXT("Deleted: ready"), Fixture.Tool->GetStampFootprints(FaceSurface, Now));
	TestEqual(TEXT("Deleted: no coverage"), Now.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderFootprintPrimaryScopeTest, "CharacterCreationTools.TattooBuilder.Footprint.PrimaryScopeNoLeak", UE::CharacterEditTools::Tattoo::Tests::FootprintTests::FootprintTestFlags)
bool FCharacterTattooBuilderFootprintPrimaryScopeTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::FootprintTests;

	// test_primary_only_migration_does_not_invent_face_coverage: a body stamp on the neck seam covers the face only with Skin scope.
	FFootprintFixture Fixture;
	FText Error;
	const FGuid Stamp = Fixture.AddStamp(BodySurface, FootprintSeamTriangle, FVector(0.0, 0.5, 0.5), FVector2D(8.0, 8.0), Error);
	if (!TestTrue(*FString::Printf(TEXT("Seam stamp (%s)"), *Error.ToString()), Stamp.IsValid()))
	{
		return false;
	}
	TArray<FCharacterTattooBuilderStampFootprint> Face;
	TArray<FCharacterTattooBuilderStampFootprint> Body;
	TestTrue(TEXT("Face ready"), Fixture.Footprints(FaceSurface, Face));
	TestTrue(TEXT("Body ready"), Fixture.Footprints(BodySurface, Body));
	TestEqual(TEXT("Skin scope: the face gets coverage"), Face.Num(), 1);
	TestEqual(TEXT("Skin scope: the body gets coverage"), Body.Num(), 1);

	FCharacterTattooBuilderLayer Layer;
	Fixture.Tool->GetLayer(Stamp, Layer);
	Layer.Stamp.Scope = ECharacterTattooBuilderStampScope::PrimarySurface;
	TestTrue(*FString::Printf(TEXT("Primary scope (%s)"), *Error.ToString()), Fixture.Tool->SetLayer(Layer, Error));
	TestTrue(TEXT("Face ready (primary)"), Fixture.Footprints(FaceSurface, Face));
	TestTrue(TEXT("Body ready (primary)"), Fixture.Footprints(BodySurface, Body));
	TestEqual(TEXT("Primary scope: no face coverage"), Face.Num(), 0);
	TestEqual(TEXT("Primary scope: body coverage"), Body.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderFootprintCacheLruTest, "CharacterCreationTools.TattooBuilder.Footprint.CacheLru", UE::CharacterEditTools::Tattoo::Tests::FootprintTests::FootprintTestFlags)
bool FCharacterTattooBuilderFootprintCacheLruTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::FootprintTests;

	FCharacterTattooBuilderFootprintCache Cache(2);
	auto Make = []() { return MakeShared<const FCharacterTattooBuilderStampFootprint>(); };
	const FString A = FCharacterTattooBuilderFootprintCache::MakeKey(TEXT("s"), TEXT("m"), TEXT("a"), FaceSurface);
	const FString B = FCharacterTattooBuilderFootprintCache::MakeKey(TEXT("s"), TEXT("m"), TEXT("b"), FaceSurface);
	const FString C = FCharacterTattooBuilderFootprintCache::MakeKey(TEXT("s"), TEXT("m"), TEXT("c"), FaceSurface);
	TestNotEqual(TEXT("The surface is part of the key"), A, FCharacterTattooBuilderFootprintCache::MakeKey(TEXT("s"), TEXT("m"), TEXT("a"), BodySurface));
	Cache.Add(A, Make());
	Cache.Add(B, Make());
	TestTrue(TEXT("A found (now most recent)"), Cache.Find(A).IsValid());
	Cache.Add(C, Make());
	TestEqual(TEXT("Bounded"), Cache.Num(), 2);
	TestFalse(TEXT("Least recently used evicted"), Cache.Find(B).IsValid());
	TestTrue(TEXT("A kept"), Cache.Find(A).IsValid());
	Cache.Reset();
	TestEqual(TEXT("Reset"), Cache.Num(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
