// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintBrushMath.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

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
	BlendTextureColor(Brush, Brush.PaintColor, 0.5f, Color);
	TestEqual(TEXT("Texture blend only changes the written channels"), Color, FLinearColor(0.5f, 0.25f, 0.25f, 0.25f));

	Color = FLinearColor(0.0f, 0.5f, 0.5f, 0.25f);
	BlendVertexColor(Brush, Brush.PaintColor, 0.25f, Color);
	TestEqual(TEXT("Vertex blend only changes the written channels"), Color, FLinearColor(0.25f, 0.25f, 0.25f, 0.25f));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
