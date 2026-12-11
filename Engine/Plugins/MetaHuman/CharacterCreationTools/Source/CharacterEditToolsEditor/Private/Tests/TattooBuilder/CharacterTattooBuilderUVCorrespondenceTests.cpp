// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "TattooBuilder/SurfaceData/CharacterTattooBuilderUVCorrespondence.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "VectorTypes.h"

/**
 * Seven transfer-layout cases exercise matching inputs and assertions against the native helper;
 * rendered_corners is also tested on a hand-made body.
 */
namespace UE::CharacterEditToolsEditor::Tattoo::UVCorrespondenceTests
{
	using FTriangles = TArray<FVector2d>;

	const FVector2d A(0.0, 0.0);
	const FVector2d B(1.0, 0.0);
	const FVector2d C(1.0, 1.0);
	const FVector2d D(0.0, 1.0);

	/** [[A, B, C], [A, C, D]]. */
	FTriangles Base()
	{
		return { A, B, C, A, C, D };
	}

	/** [[A, B, D], [B, C, D]]: the same quad with the other diagonal. */
	FTriangles Flipped()
	{
		return { A, B, D, B, C, D };
	}

	/** [t[::-1] for t in InTriangles[::-1]]. */
	FTriangles ReverseOrderAndWinding(const FTriangles& InTriangles)
	{
		FTriangles Result;
		for (int32 Triangle = InTriangles.Num() / 3 - 1; Triangle >= 0; --Triangle)
		{
			Result.Add(InTriangles[Triangle * 3 + 2]);
			Result.Add(InTriangles[Triangle * 3 + 1]);
			Result.Add(InTriangles[Triangle * 3 + 0]);
		}
		return Result;
	}

	struct FResult
	{
		bool bSuccess = false;
		FTriangles Source;
		FTriangles Target;
		FTransferLayoutReport Report;
		FText Error;
	};

	FResult Run(const FTriangles& InDiffuse, const FTriangles& InTattoo, const FTriangles& InBodyDiffuse, const FTriangles& InBodyRendered)
	{
		FResult Result;
		Result.bSuccess = TransferLayout(InDiffuse, InTattoo, InBodyDiffuse, InBodyRendered, Result.Source, Result.Target, Result.Report, Result.Error);
		return Result;
	}

	/** assertRaisesRegex(ValueError, InPattern) with '|' alternatives. */
	bool ErrorMatches(const FResult& InResult, std::initializer_list<const TCHAR*> InNeedles)
	{
		if (InResult.bSuccess)
		{
			return false;
		}
		const FString Message = InResult.Error.ToString();
		for (const TCHAR* Needle : InNeedles)
		{
			if (Message.Contains(Needle, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}
		return false;
	}

	/** unittest assertAlmostEqual (7 places). */
	bool AlmostEqual(double InA, double InB)
	{
		return FMath::Abs(InA - InB) < 5e-8;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVCorrespondenceRetriangulatedQuadTest, "CharacterCreationTools.TattooBuilder.UVCorrespondence.RetriangulatedQuad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVCorrespondenceRetriangulatedQuadTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::UVCorrespondenceTests;
	namespace Geometry = UE::CharacterEditTools::Tattoo::Geometry;

	// test_retriangulated_quad_keeps_identity_field
	const FResult Result = Run(Base(), Base(), Flipped(), Flipped());
	if (!TestTrue(FString::Printf(TEXT("The layout transfers (%s)"), *Result.Error.ToString()), Result.bSuccess))
	{
		return true;
	}
	TestEqual(TEXT("transfer_triangles"), Result.Report.TransferTriangles, 4);
	TestTrue(FString::Printf(TEXT("max_coverage_area_error < 1e-12 (%g)"), Result.Report.MaxCoverageAreaError), Result.Report.MaxCoverageAreaError < 1e-12);
	TestTrue(TEXT("source == target (identity field)"), Result.Source == Result.Target);
	double Area = 0.0;
	for (int32 Start = 0; Start + 2 < Result.Target.Num(); Start += 3)
	{
		Area += FMath::Abs(UE::Geometry::Orient(Result.Target[Start], Result.Target[Start + 1], Result.Target[Start + 2])) / 2.0;
	}
	TestTrue(FString::Printf(TEXT("The pieces cover the unit square (%.12f)"), Area), AlmostEqual(Area, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVCorrespondenceCutRetainedTest, "CharacterCreationTools.TattooBuilder.UVCorrespondence.CutRetained",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVCorrespondenceCutRetainedTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::UVCorrespondenceTests;

	// test_tattoo_cut_is_retained_when_body_diagonal_crosses_it
	const FTriangles Tattoo = { FVector2d(0.0, 0.0), FVector2d(0.4, 0.0), FVector2d(0.4, 0.4), FVector2d(0.6, 0.6), FVector2d(1.0, 1.0), FVector2d(0.6, 1.0) };
	const FResult Result = Run(Base(), Tattoo, Flipped(), Flipped());
	if (!TestTrue(FString::Printf(TEXT("The layout transfers (%s)"), *Result.Error.ToString()), Result.bSuccess))
	{
		return true;
	}
	TestEqual(TEXT("transfer_triangles"), Result.Report.TransferTriangles, 4);
	for (int32 Start = 0; Start + 2 < Result.Source.Num(); Start += 3)
	{
		bool bLow = true;
		bool bHigh = true;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const FVector2d& UV = Result.Source[Start + Corner];
			bLow &= UV.X <= 0.4000001 && UV.Y <= 0.4000001;
			bHigh &= UV.X >= 0.5999999 && UV.Y >= 0.5999999;
		}
		TestTrue(FString::Printf(TEXT("Piece %d stays on one side of the TattooUV cut"), Start / 3), bLow || bHigh);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVCorrespondencePackedInterpolatedSeparatelyTest, "CharacterCreationTools.TattooBuilder.UVCorrespondence.PackedInterpolatedSeparately",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVCorrespondencePackedInterpolatedSeparatelyTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::UVCorrespondenceTests;

	// test_packed_render_coordinates_are_interpolated_separately
	FTriangles Packed = Flipped();
	for (FVector2d& UV : Packed)
	{
		UV = FVector2d(UV.X * 0.99, UV.Y * 0.98);
	}
	const FResult Result = Run(Base(), Base(), Flipped(), Packed);
	if (!TestTrue(FString::Printf(TEXT("The layout transfers (%s)"), *Result.Error.ToString()), Result.bSuccess)
		|| !TestEqual(TEXT("Corner counts"), Result.Target.Num(), Result.Source.Num()))
	{
		return true;
	}
	for (int32 Index = 0; Index < Result.Source.Num(); ++Index)
	{
		const FVector2d& Source = Result.Source[Index];
		const FVector2d& Target = Result.Target[Index];
		TestTrue(FString::Printf(TEXT("Corner %d: target (%.9f, %.9f) = packed source (%.9f, %.9f)"), Index, Target.X, Target.Y, Source.X * 0.99, Source.Y * 0.98),
			AlmostEqual(Target.X, Source.X * 0.99) && AlmostEqual(Target.Y, Source.Y * 0.98));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVCorrespondenceOrderAndWindingTest, "CharacterCreationTools.TattooBuilder.UVCorrespondence.OrderAndWinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVCorrespondenceOrderAndWindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::UVCorrespondenceTests;

	// test_order_and_winding_do_not_change_coverage
	const FTriangles Reversed = ReverseOrderAndWinding(Flipped());
	const FResult Result = Run(Base(), Base(), Reversed, Reversed);
	if (TestTrue(FString::Printf(TEXT("The layout transfers (%s)"), *Result.Error.ToString()), Result.bSuccess))
	{
		TestTrue(FString::Printf(TEXT("max_coverage_area_error < 1e-12 (%g)"), Result.Report.MaxCoverageAreaError), Result.Report.MaxCoverageAreaError < 1e-12);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVCorrespondenceMissingOrDuplicateFailsTest, "CharacterCreationTools.TattooBuilder.UVCorrespondence.MissingOrDuplicateFails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVCorrespondenceMissingOrDuplicateFailsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::UVCorrespondenceTests;

	// test_missing_triangle_or_duplicate_fails_coverage
	const FTriangles Missing = { A, B, C };
	const FTriangles Duplicate = { A, B, C, A, B, C, A, C, D };
	for (const FTriangles& Invalid : { Missing, Duplicate })
	{
		const FResult Result = Run(Base(), Base(), Invalid, Invalid);
		TestTrue(FString::Printf(TEXT("%d body triangles are refused with a vertices/coverage error (%s)"), Invalid.Num() / 3, *Result.Error.ToString()),
			ErrorMatches(Result, { TEXT("vertices"), TEXT("coverage") }));
		TestTrue(TEXT("Nothing is emitted on failure"), Result.Source.IsEmpty() && Result.Target.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVCorrespondenceChangedVertexRejectedTest, "CharacterCreationTools.TattooBuilder.UVCorrespondence.ChangedVertexRejected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVCorrespondenceChangedVertexRejectedTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::UVCorrespondenceTests;

	// test_changed_vertex_is_not_silently_projected
	const FTriangles Changed = { FVector2d(0.1, 0.1), B, C, A, C, D };
	const FResult Result = Run(Base(), Base(), Changed, Changed);
	TestTrue(FString::Printf(TEXT("A moved vertex is refused with a vertices error (%s)"), *Result.Error.ToString()), ErrorMatches(Result, { TEXT("vertices") }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVCorrespondenceInvalidAndDegenerateRejectedTest, "CharacterCreationTools.TattooBuilder.UVCorrespondence.InvalidAndDegenerateRejected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVCorrespondenceInvalidAndDegenerateRejectedTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::UVCorrespondenceTests;

	// test_invalid_uvs_and_degenerate_triangles_are_rejected
	const FTriangles NotANumber = { FVector2d(std::numeric_limits<double>::quiet_NaN(), 0.0), B, C, A, C, D };
	const FTriangles Degenerate = { A, A, C, A, C, D };
	for (const FTriangles& Invalid : { NotANumber, Degenerate })
	{
		const FResult Result = Run(Base(), Base(), Invalid, Invalid);
		TestTrue(FString::Printf(TEXT("Refused with an atlas/degenerate error (%s)"), *Result.Error.ToString()), ErrorMatches(Result, { TEXT("atlas"), TEXT("Degenerate") }));
	}
	return true;
}

/** rendered_corners: one-to-one match by centroid cell and corner permutation; the packed UV0 comes back in source corner order. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVCorrespondenceRenderedCornersTest, "CharacterCreationTools.TattooBuilder.UVCorrespondence.RenderedCorners",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVCorrespondenceRenderedCornersTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo;
	using FTriangle = FCharacterTattooBuilderSurfaceDataBuilder::FTriangle;

	auto MakeTriangle = [](const FVector3d (&InPositions)[3], const FVector2f (&InUV0)[3])
	{
		FTriangle Triangle;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Triangle.Positions[Corner] = InPositions[Corner];
			Triangle.UVs[Corner].Add(InUV0[Corner]);
		}
		return Triangle;
	};
	const FVector3d P0(0.0, 0.0, 0.0);
	const FVector3d P1(1.0, 0.0, 0.0);
	const FVector3d P2(0.0, 1.0, 0.0);
	const FVector3d P3(1.0, 1.0, 0.0);
	const FVector2f U0(0.1f, 0.1f);
	const FVector2f U1(0.2f, 0.1f);
	const FVector2f U2(0.1f, 0.2f);
	const FVector2f U3(0.2f, 0.2f);

	const TArray<FTriangle> Source = { MakeTriangle({ P0, P1, P2 }, { U0, U1, U2 }), MakeTriangle({ P1, P3, P2 }, { U1, U3, U2 }) };
	// The render buffer lists the triangles in another order, rotates the corners and packs UV0 slightly (< .001).
	const FVector2f Packing(0.0004f, -0.0003f);
	const TArray<FTriangle> Rendered = { MakeTriangle({ P3, P2, P1 }, { U3 + Packing, U2 + Packing, U1 + Packing }), MakeTriangle({ P2, P0, P1 }, { U2 + Packing, U0 + Packing, U1 + Packing }) };

	TArray<FVector2d> Packed;
	FTransferLayoutReport Report;
	FText Error;
	if (TestTrue(FString::Printf(TEXT("The render triangles match (%s)"), *Error.ToString()), RenderedCorners(Source, Rendered, Packed, Report, Error))
		&& TestEqual(TEXT("Packed corners"), Packed.Num(), 6))
	{
		const FVector2f Expected[6] = { U0, U1, U2, U1, U3, U2 };
		for (int32 Corner = 0; Corner < 6; ++Corner)
		{
			TestTrue(FString::Printf(TEXT("Corner %d is the render UV0 of the same position"), Corner), Packed[Corner] == FVector2d(Expected[Corner] + Packing));
		}
		TestTrue(TEXT("The packing difference is reported"), Report.MaxRenderUVError > 0.0 && Report.MaxRenderUVError <= 0.001);
	}

	// Missing (count differs) and not one-to-one (two source triangles on one render triangle).
	TestFalse(TEXT("Different counts are refused"), RenderedCorners(Source, TArrayView<const FTriangle>(Rendered).Left(1), Packed, Report, Error));
	const TArray<FTriangle> Twice = { Source[0], Source[0] };
	TestFalse(TEXT("A render triangle used twice is refused"), RenderedCorners(Twice, Rendered, Packed, Report, Error));
	TestTrue(FString::Printf(TEXT("The one-to-one error text (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("not one-to-one")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
