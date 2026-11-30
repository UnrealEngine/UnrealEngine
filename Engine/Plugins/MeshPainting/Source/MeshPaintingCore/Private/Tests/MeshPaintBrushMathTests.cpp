// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintBrushMath.h"
#include "MeshPaintCore.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingCore::Tests
{
	/** ComputeBrushFalloff as it was before the brush alpha, the reference its rewrite must match. */
	static float ComputeBrushFalloffBeforeAlpha(FBrushFalloff const& InFalloff, const float InRadialDistance, const float InDepth)
	{
		if (InRadialDistance > InFalloff.Radius || InDepth > InFalloff.Depth)
		{
			return 0.0f;
		}

		float Amount = 1.0f;
		const float RadialRange = InFalloff.Radius - InFalloff.InnerRadius;
		if (InRadialDistance > InFalloff.InnerRadius && RadialRange > 0.0f)
		{
			Amount *= 1.0f - (InRadialDistance - InFalloff.InnerRadius) / RadialRange;
		}
		const float DepthRange = InFalloff.Depth - InFalloff.InnerDepth;
		if (InDepth > InFalloff.InnerDepth && DepthRange > 0.0f)
		{
			Amount *= 1.0f - (InDepth - InFalloff.InnerDepth) / DepthRange;
		}

		return FMath::Max(Amount, 0.0f) * InFalloff.Strength;
	}

	/** Names of the struct's properties in reflection order, the order Python takes positional arguments in. */
	static TArray<FString> GetPropertyNames(UScriptStruct const* InStruct)
	{
		TArray<FString> Names;
		for (TFieldIterator<FProperty> It(InStruct); It; ++It)
		{
			Names.Add(It->GetName());
		}
		return Names;
	}

	/** Joins InCount names of InNames from InStart, or fewer when the array is shorter. */
	static FString JoinPropertyNames(TConstArrayView<FString> InNames, const int32 InStart, const int32 InCount)
	{
		const int32 Start = FMath::Min(InStart, InNames.Num());
		const int32 Count = FMath::Min(InCount, InNames.Num() - Start);
		return FString::Join(InNames.Slice(Start, Count), TEXT(", "));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintBrushMathTest, "Editor.MeshPainting.Core.BrushMath", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintBrushMathTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	FMeshPaintBrush Brush;
	Brush.Radius = 100.0f;
	Brush.Strength = 0.5f;
	Brush.Falloff = 0.5f;
	Brush.PaintColor = FLinearColor(1.0f, 0.0f, 0.0f, 1.0f);
	Brush.EraseColor = FLinearColor(0.0f, 0.0f, 1.0f, 0.0f);

	const FBrushFalloff Falloff = MakeBrushFalloff(Brush);
	TestEqual(TEXT("Inner radius"), Falloff.InnerRadius, 50.0f);
	TestEqual(TEXT("Depth equals the radius"), Falloff.Depth, 100.0f);
	TestEqual(TEXT("Full strength at the center"), ComputeBrushFalloff(Falloff, 0.0f, 0.0f), 0.5f);
	TestEqual(TEXT("Full strength at the inner radius"), ComputeBrushFalloff(Falloff, 50.0f, 0.0f), 0.5f);
	TestEqual(TEXT("Half way through the radial falloff"), ComputeBrushFalloff(Falloff, 75.0f, 0.0f), 0.25f);
	TestEqual(TEXT("Half way through the depth falloff"), ComputeBrushFalloff(Falloff, 0.0f, 75.0f), 0.25f);
	TestEqual(TEXT("Radial and depth falloff multiply"), ComputeBrushFalloff(Falloff, 75.0f, 75.0f), 0.125f);
	TestEqual(TEXT("Nothing at the radius"), ComputeBrushFalloff(Falloff, 100.0f, 0.0f), 0.0f);
	TestEqual(TEXT("Nothing outside the radius"), ComputeBrushFalloff(Falloff, 100.1f, 0.0f), 0.0f);
	TestEqual(TEXT("Nothing outside the depth"), ComputeBrushFalloff(Falloff, 0.0f, 100.1f), 0.0f);

	FMeshPaintBrush HardBrush = Brush;
	HardBrush.Falloff = 0.0f;
	TestEqual(TEXT("A hard brush is at full strength up to its edge"), ComputeBrushFalloff(MakeBrushFalloff(HardBrush), 100.0f, 100.0f), 0.5f);

	FMeshPaintDab Dab;
	Dab.Location = FVector(1000.0, 2000.0, 3000.0);
	Dab.Normal = FVector(0.0, 0.0, 2.0);
	const FBrushFrame Frame = MakeBrushFrame(Brush, Dab);
	TestEqual(TEXT("The dab normal is normalized"), Frame.Normal, FVector::UpVector);
	TestEqual(TEXT("A dab that doesn't erase uses the paint color"), Frame.Color, Brush.PaintColor);
	TestEqual(TEXT("Amount at the dab location"), ComputePaintAmount(Frame, Dab.Location), 0.5f);
	TestEqual(TEXT("Radial distance is measured in the dab plane"), ComputePaintAmount(Frame, Dab.Location + FVector(75.0, 0.0, 0.0)), 0.25f);
	TestEqual(TEXT("Depth is measured along the dab normal, on both sides"), ComputePaintAmount(Frame, Dab.Location - FVector(0.0, 0.0, 75.0)), 0.25f);
	TestTrue(TEXT("The bounds sphere contains the corner of the brush cylinder"), GetBrushBoundsRadius(Frame) >= FVector(100.0, 0.0, 100.0).Size());

	Dab.bErase = true;
	TestEqual(TEXT("An erasing dab uses the erase color"), MakeBrushFrame(Brush, Dab).Color, Brush.EraseColor);

	TestEqual(TEXT("Step toward moves up by the amount"), BlendStepToward(0.2f, 1.0f, 0.25f), 0.45f);
	TestEqual(TEXT("Step toward moves down by the amount"), BlendStepToward(0.8f, 0.0f, 0.25f), 0.55f);
	TestEqual(TEXT("Step toward stops at the target"), BlendStepToward(0.9f, 1.0f, 0.25f), 1.0f);
	TestEqual(TEXT("Lerp moves by a fraction of the distance"), BlendLerp(0.2f, 1.0f, 0.25f), 0.4f);
	TestEqual(TEXT("Lerp reaches the target at full amount"), BlendLerp(0.2f, 1.0f, 1.0f), 1.0f);

	// Alpha is not written by default.
	FLinearColor Color(0.0f, 0.5f, 0.5f, 0.25f);
	BlendVertexColor(Brush, Brush.PaintColor, 0.25f, Color);
	TestEqual(TEXT("Vertex blend only changes the written channels"), Color, FLinearColor(0.25f, 0.25f, 0.25f, 0.25f));

	// Stroke layer: the dabs of one stroke don't add up.
	{
		const FLinearColor Red(1.0f, 0.0f, 0.0f, 1.0f);
		const FLinearColor Blue(0.0f, 0.0f, 1.0f, 1.0f);

		FStrokeLayerTexel Layer;
		AccumulateStrokeLayer(Red, 0.5f, 1.0f, Layer);
		TestEqual(TEXT("First dab sets the mask"), Layer.Mask, 0.5f);
		TestEqual(TEXT("First dab sets the color"), Layer.Color, Red);
		AccumulateStrokeLayer(Red, 0.3f, 1.0f, Layer);
		TestEqual(TEXT("A weaker dab leaves the mask"), Layer.Mask, 0.5f);
		AccumulateStrokeLayer(Red, 0.5f, 1.0f, Layer);
		TestEqual(TEXT("An equal dab leaves the mask"), Layer.Mask, 0.5f);
		const FStrokeLayerTexel HalfRed = Layer;

		AccumulateStrokeLayer(Blue, 1.0f, 1.0f, Layer);
		TestEqual(TEXT("A stronger dab raises the mask to its coverage"), Layer.Mask, 1.0f);
		TestEqual(TEXT("The color moves by the share of the rise"), Layer.Color, FMath::Lerp(Red, Blue, 0.5f));

		FStrokeLayerTexel Untouched;
		AccumulateStrokeLayer(Red, 0.0f, 1.0f, Untouched);
		TestEqual(TEXT("A dab without coverage leaves the mask at zero"), Untouched.Mask, 0.0f);
		TestEqual(TEXT("A dab without coverage leaves the color"), Untouched.Color, FLinearColor::Transparent);

		// Alpha is not written by default.
		const FLinearColor Start(0.0f, 0.5f, 0.5f, 0.25f);
		TestEqual(TEXT("The result moves the written channels by the mask"), ComposeStrokeResult(Brush, Start, HalfRed), FLinearColor(0.5f, 0.25f, 0.25f, 0.25f));
		TestEqual(TEXT("A zero mask leaves the start value"), ComposeStrokeResult(Brush, Start, FStrokeLayerTexel()), Start);

		FMeshPaintBrush AlphaBrush = Brush;
		AlphaBrush.bWriteRed = false;
		AlphaBrush.bWriteAlpha = true;
		TestEqual(TEXT("The result follows the write mask"), ComposeStrokeResult(AlphaBrush, Start, HalfRed), FLinearColor(0.0f, 0.25f, 0.25f, 0.625f));
	}

	// Flow: each dab moves the mask that share of the way to its coverage, so overlapping dabs build up.
	{
		const FLinearColor Red(1.0f, 0.0f, 0.0f, 1.0f);
		const FLinearColor Blue(0.0f, 0.0f, 1.0f, 1.0f);

		FStrokeLayerTexel FullFlow;
		AccumulateStrokeLayer(Red, 0.6f, 1.0f, FullFlow);
		AccumulateStrokeLayer(Red, 0.4f, 1.0f, FullFlow);
		TestEqual(TEXT("Flow 1: the mask is the largest coverage"), FullFlow.Mask, 0.6f);

		FStrokeLayerTexel HalfFlow;
		const float ExpectedMasks[] = { 0.5f, 0.75f, 0.875f };
		for (const float ExpectedMask : ExpectedMasks)
		{
			AccumulateStrokeLayer(Red, 1.0f, 0.5f, HalfFlow);
			TestEqual(FString::Printf(TEXT("Flow 0.5: the mask builds up to %.3f"), ExpectedMask), HalfFlow.Mask, ExpectedMask);
			TestTrue(TEXT("Flow 0.5: the mask never passes the coverage"), HalfFlow.Mask <= 1.0f);
		}

		FStrokeLayerTexel WeakFlow;
		for (int32 DabIndex = 0; DabIndex < 10; ++DabIndex)
		{
			AccumulateStrokeLayer(Red, 0.4f, 0.5f, WeakFlow);
		}
		TestTrue(FString::Printf(TEXT("Flow 0.5: ten dabs of coverage 0.4 stay below 0.4 (mask %f)"), WeakFlow.Mask), WeakFlow.Mask < 0.4f);
		TestTrue(FString::Printf(TEXT("Flow 0.5: ten dabs of coverage 0.4 get above 0.39 (mask %f)"), WeakFlow.Mask), WeakFlow.Mask > 0.39f);

		FStrokeLayerTexel NoFlow;
		AccumulateStrokeLayer(Red, 0.5f, 1.0f, NoFlow);
		const FStrokeLayerTexel BeforeNoFlow = NoFlow;
		AccumulateStrokeLayer(Blue, 1.0f, 0.0f, NoFlow);
		TestEqual(TEXT("Flow 0: the mask is unchanged"), NoFlow.Mask, BeforeNoFlow.Mask);
		TestEqual(TEXT("Flow 0: the color is unchanged"), NoFlow.Color, BeforeNoFlow.Color);

		FStrokeLayerTexel Mixed;
		AccumulateStrokeLayer(Red, 1.0f, 0.5f, Mixed);
		AccumulateStrokeLayer(Blue, 1.0f, 0.5f, Mixed);
		TestEqual(TEXT("Flow 0.5: the color moves by the share of the rise"), Mixed.Color, FMath::Lerp(Red, Blue, 0.25f / 0.75f));
	}

	// Culling angle: a surface takes paint when its normal is less than the angle away from the dab normal.
	{
		FMeshPaintBrush CullingBrush;
		CullingBrush.bOnlyFrontFacing = true;
		CullingBrush.BackfaceAngle = 90.0f;
		const float CosineAt90 = GetBackfaceCosine(CullingBrush);
		TestTrue(FString::Printf(TEXT("The cosine at 90 degrees is exactly 0 (%g)"), CosineAt90), CosineAt90 == 0.0f);
		TestFalse(TEXT("At 90 degrees a perpendicular surface is culled"), IsFacingBrush(0.0f, CosineAt90));

		CullingBrush.BackfaceAngle = 91.0f;
		TestTrue(TEXT("At 91 degrees a perpendicular surface takes paint"), IsFacingBrush(0.0f, GetBackfaceCosine(CullingBrush)));

		CullingBrush.BackfaceAngle = 180.0f;
		TestEqual(TEXT("At 180 degrees nothing is culled"), GetBackfaceCosine(CullingBrush), -2.0f);

		CullingBrush.BackfaceAngle = std::numeric_limits<float>::quiet_NaN();
		TestEqual(TEXT("A NaN angle culls nothing"), GetBackfaceCosine(CullingBrush), -2.0f);

		CullingBrush.BackfaceAngle = 45.0f;
		CullingBrush.bOnlyFrontFacing = false;
		TestEqual(TEXT("With culling off nothing is culled, whatever the angle"), GetBackfaceCosine(CullingBrush), -2.0f);
	}

	// Brush axes: AxisY is the top of the brush alpha, AxisX its right as seen from outside the surface.
	{
		const FVector Normals[] = { FVector::UpVector, FVector(1.0, 0.0, 0.0), FVector(0.3, -0.5, 0.8).GetSafeNormal() };
		for (FVector const& Normal : Normals)
		{
			FVector ExpectedX;
			FVector ExpectedY;
			Normal.FindBestAxisVectors(ExpectedX, ExpectedY);

			FVector AxisX;
			FVector AxisY;
			MakeBrushAxes(Normal, FVector::ZeroVector, 0.0f, AxisX, AxisY);
			TestTrue(FString::Printf(TEXT("Zero tangent, angle 0: the axes of %s are FindBestAxisVectors bit for bit"), *Normal.ToString()), AxisX == ExpectedX && AxisY == ExpectedY);

			// Over a sharp edge the stroke can run along the dab normal.
			MakeBrushAxes(Normal, Normal * 3.0, 0.0f, AxisX, AxisY);
			TestTrue(FString::Printf(TEXT("A tangent along the normal %s falls back to FindBestAxisVectors"), *Normal.ToString()), AxisX == ExpectedX && AxisY == ExpectedY);

			MakeBrushAxes(Normal, FVector::ZeroVector, 90.0f, AxisX, AxisY);
			TestEqual(FString::Printf(TEXT("Zero tangent, angle 90: AxisY of %s turns onto the old AxisX"), *Normal.ToString()), AxisY, ExpectedX);
			TestEqual(FString::Printf(TEXT("Zero tangent, angle 90: AxisX of %s turns onto minus the old AxisY"), *Normal.ToString()), AxisX, -ExpectedY);
		}

		// The view looks down +X with +Y to its right and +Z up, at a surface that faces it.
		const FVector Normal(-1.0, 0.0, 0.0);
		FVector AxisX;
		FVector AxisY;
		MakeBrushAxes(Normal, FVector(0.0, 0.0, 1.0), 0.0f, AxisX, AxisY);
		TestEqual(TEXT("The tangent is AxisY"), AxisY, FVector(0.0, 0.0, 1.0));
		TestEqual(TEXT("AxisX is the right of the viewer"), AxisX, FVector(0.0, 1.0, 0.0));
		TestTrue(TEXT("The axes are unit length"), FMath::IsNearlyEqual(AxisX.Size(), 1.0) && FMath::IsNearlyEqual(AxisY.Size(), 1.0));
		TestTrue(TEXT("The axes are orthogonal to each other and to the normal"),
			FMath::IsNearlyZero(AxisX | AxisY) && FMath::IsNearlyZero(AxisX | Normal) && FMath::IsNearlyZero(AxisY | Normal));

		MakeBrushAxes(Normal, FVector(-5.0, 0.0, 2.0), 0.0f, AxisX, AxisY);
		TestEqual(TEXT("The normal part of the tangent is removed"), AxisY, FVector(0.0, 0.0, 1.0));

		// A positive angle turns AxisY toward AxisX, clockwise as the viewer sees it.
		MakeBrushAxes(Normal, FVector(0.0, 0.0, 1.0), 90.0f, AxisX, AxisY);
		TestEqual(TEXT("Angle 90: AxisY turns onto the old AxisX"), AxisY, FVector(0.0, 1.0, 0.0));
		TestEqual(TEXT("Angle 90: AxisX turns onto minus the old AxisY"), AxisX, FVector(0.0, 0.0, -1.0));

		MakeBrushAxes(Normal, Normal + FVector(0.0, 0.0, 1.e-6), 0.0f, AxisX, AxisY);
		FVector FallbackX;
		FVector FallbackY;
		Normal.FindBestAxisVectors(FallbackX, FallbackY);
		TestTrue(TEXT("A tangent nearly along the normal falls back to FindBestAxisVectors"), AxisX == FallbackX && AxisY == FallbackY);

		// The frame of a dab uses the axes.
		FMeshPaintDab TangentDab;
		TangentDab.Normal = Normal;
		TangentDab.Tangent = FVector(0.0, 0.0, 1.0);
		TestEqual(TEXT("The dab tangent is the brush space Y of the frame"), MakeBrushFrame(Brush, TangentDab).WorldToBrush.TransformVector(FVector(0.0, 0.0, 10.0)), FVector(0.0, 10.0, 0.0));

		FMeshPaintBrush AngleBrush = Brush;
		AngleBrush.AlphaAngle = 90.0f;
		TestEqual(TEXT("The brush angle turns the frame"), MakeBrushFrame(AngleBrush, TangentDab).WorldToBrush.TransformVector(FVector(0.0, 10.0, 0.0)), FVector(0.0, 10.0, 0.0));

		FMeshPaintDab DefaultDab;
		DefaultDab.Location = FVector(10.0, 20.0, 30.0);
		DefaultDab.Normal = FVector(0.3, -0.5, 0.8).GetSafeNormal();
		const FVector DefaultNormal = DefaultDab.Normal.GetSafeNormal();
		FVector DefaultX;
		FVector DefaultY;
		DefaultNormal.FindBestAxisVectors(DefaultX, DefaultY);
		const FMatrix ExpectedWorldToBrush = FMatrix(DefaultX, DefaultY, DefaultNormal, DefaultDab.Location).Inverse();
		TestTrue(TEXT("A dab without a tangent keeps today's frame bit for bit"), MakeBrushFrame(Brush, DefaultDab).WorldToBrush.Equals(ExpectedWorldToBrush, 0.0));
	}

	// Brush alpha math. ComputeBrushFalloff is built on ComputeBrushDepthFalloff and must give what it gave before, bit for bit.
	{
		const float FalloffValues[] = { 0.0f, 0.3f, 0.5f, 1.0f };
		int32 NumDifferent = 0;
		int32 NumDepthDifferent = 0;
		for (const float FalloffValue : FalloffValues)
		{
			FMeshPaintBrush GridBrush = Brush;
			GridBrush.Radius = 37.0f;
			GridBrush.Strength = 0.7f;
			GridBrush.Falloff = FalloffValue;
			const FBrushFalloff GridFalloff = MakeBrushFalloff(GridBrush);
			for (int32 RadialIndex = 0; RadialIndex < 100; ++RadialIndex)
			{
				const float RadialDistance = GridFalloff.Radius * 1.1f * (float)RadialIndex / 99.0f;
				for (int32 DepthIndex = 0; DepthIndex < 100; ++DepthIndex)
				{
					const float Depth = GridFalloff.Depth * 1.1f * (float)DepthIndex / 99.0f;
					if (ComputeBrushFalloff(GridFalloff, RadialDistance, Depth) != Tests::ComputeBrushFalloffBeforeAlpha(GridFalloff, RadialDistance, Depth))
					{
						++NumDifferent;
					}
					// With no radial falloff left the depth factor times Strength is the whole falloff.
					if (ComputeBrushDepthFalloff(GridFalloff, Depth) * GridFalloff.Strength != Tests::ComputeBrushFalloffBeforeAlpha(GridFalloff, 0.0f, Depth))
					{
						++NumDepthDifferent;
					}
				}
			}
		}
		TestEqual(TEXT("ComputeBrushFalloff matches its old values on the grid"), NumDifferent, 0);
		TestEqual(TEXT("ComputeBrushDepthFalloff is the depth factor of the old falloff"), NumDepthDifferent, 0);

		FBrushFalloff BoundsFalloff;
		BoundsFalloff.Radius = 10.0f;
		BoundsFalloff.Depth = 10.0f;
		TestEqual(TEXT("The round brush is bounded by Radius * sqrt(2)"), GetBrushBoundsRadius(BoundsFalloff, false), 10.0 * UE_DOUBLE_SQRT_2);
		TestEqual(TEXT("A brush with an alpha is bounded by Radius * sqrt(3)"), GetBrushBoundsRadius(BoundsFalloff, true), 10.0 * UE_DOUBLE_SQRT_3);

		// A brush of radius 32 with a 64 texel alpha has texels of 1 world unit.
		TestEqual(TEXT("Mip 0 when a brush texel is larger than a target texel"), ComputeBrushAlphaMip(32.0f, 64, 0.5f), 0.0f);
		TestEqual(TEXT("Mip 0 when a brush texel is a target texel"), ComputeBrushAlphaMip(32.0f, 64, 1.0f), 0.0f);
		TestEqual(TEXT("Mip 1 when a brush texel is half a target texel"), ComputeBrushAlphaMip(32.0f, 64, 2.0f), 1.0f, 1.e-5f);
		TestEqual(TEXT("Mip 2 when a brush texel is a quarter of a target texel"), ComputeBrushAlphaMip(32.0f, 64, 4.0f), 2.0f, 1.e-5f);
		TestEqual(TEXT("Mip 0 when the texel size is unknown"), ComputeBrushAlphaMip(32.0f, 64, 0.0f), 0.0f);

		TestEqual(TEXT("A 100 x 100 unit surface over the whole UV square of a 100 x 100 texture has texels of 1 unit"), ComputeTexelWorldSize(10000.0, 1.0, FIntPoint(100, 100)), 1.0f);
		TestEqual(TEXT("Over a quarter of the UV square the texels are twice as large"), ComputeTexelWorldSize(10000.0, 0.25, FIntPoint(100, 100)), 2.0f);
		TestEqual(TEXT("Without UV area the texel size is unknown"), ComputeTexelWorldSize(10000.0, 0.0, FIntPoint(100, 100)), 0.0f);
	}

	{
		// Scripts that build these structs by position must keep working, so new fields only go at the end.
		const TArray<FString> BrushNames = Tests::GetPropertyNames(FMeshPaintBrush::StaticStruct());
		TestEqual(TEXT("FMeshPaintBrush keeps its older fields first, in their order"), Tests::JoinPropertyNames(BrushNames, 0, 12), FString(TEXT("Radius, Strength, Falloff, PaintColor, EraseColor, bWriteRed, bWriteGreen, bWriteBlue, bWriteAlpha, bOnlyFrontFacing, LODIndex, bPropagateToLODs")));
		TestEqual(TEXT("FMeshPaintBrush adds its newer fields after them"), Tests::JoinPropertyNames(BrushNames, 12, 4), FString(TEXT("Flow, BackfaceAngle, Alpha, AlphaAngle")));

		const TArray<FString> DabNames = Tests::GetPropertyNames(FMeshPaintDab::StaticStruct());
		TestEqual(TEXT("FMeshPaintDab keeps its older fields first, in their order"), Tests::JoinPropertyNames(DabNames, 0, 3), FString(TEXT("Location, Normal, bErase")));
		TestEqual(TEXT("FMeshPaintDab adds its newer fields after them"), Tests::JoinPropertyNames(DabNames, 3, 1), FString(TEXT("Tangent")));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
