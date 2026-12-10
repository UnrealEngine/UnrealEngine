// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintWorldChannel.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingCore::Tests
{
	/** The first quadrant of the Vega biome mask channel set. */
	static FMeshPaintWorldChannelMapping MakeVegaMapping()
	{
		FMeshPaintWorldChannelMapping Mapping;
		Mapping.UVToWorldScale = FVector2D(520192.0, 520192.0);
		Mapping.WorldToUVBias = FVector2D(0.25, 0.25);
		Mapping.ClampUVMin = FVector2D(0.0, 0.0);
		Mapping.ClampUVMax = FVector2D(0.5, 0.5);
		Mapping.bWriteGreen = true;
		return Mapping;
	}

	static const FIntPoint VegaTextureSize(1024, 1024);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelMappingTest, "Editor.MeshPainting.Core.WorldChannel.Mapping", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelMappingTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;
	const FMeshPaintWorldChannelMapping Mapping = Tests::MakeVegaMapping();

	// World to UV.
	{
		const FVector2D Origin = Mapping.WorldToUV(FVector(0.0, 0.0, 123.0));
		TestTrue(TEXT("World origin maps to the bias"), Origin.Equals(FVector2D(0.25, 0.25), 1.e-9));

		const FVector2D QuadrantEdge = Mapping.WorldToUV(FVector(130048.0, 0.0, 0.0));
		TestTrue(TEXT("A quarter of the scale moves a quarter UV"), QuadrantEdge.Equals(FVector2D(0.5, 0.25), 1.e-9));

		const FLinearColor WriteMask = Mapping.GetWriteMask();
		TestTrue(TEXT("Write mask is green only"), WriteMask.Equals(FLinearColor(0.0f, 1.0f, 0.0f, 0.0f)));
	}

	// Clamp rect.
	{
		FMeshPaintWorldChannelMapping SecondQuadrant = Mapping;
		TestEqual(TEXT("First quadrant"), SecondQuadrant.GetClampTexelRect(Tests::VegaTextureSize), FIntRect(0, 0, 512, 512));

		SecondQuadrant.WorldToUVBias = FVector2D(0.75, 0.25);
		SecondQuadrant.ClampUVMin = FVector2D(0.5, 0.0);
		SecondQuadrant.ClampUVMax = FVector2D(1.0, 0.5);
		TestEqual(TEXT("Second quadrant"), SecondQuadrant.GetClampTexelRect(Tests::VegaTextureSize), FIntRect(512, 0, 1024, 512));

		const FBox2D WorldRect = SecondQuadrant.GetClampWorldRect();
		TestTrue(TEXT("Second quadrant world rect min"), WorldRect.Min.Equals(FVector2D(-130048.0, -130048.0), 1.e-6));
		TestTrue(TEXT("Second quadrant world rect max"), WorldRect.Max.Equals(FVector2D(130048.0, 130048.0), 1.e-6));
	}

	// Dab rect.
	{
		const FVector Outside = FVector(-200000.0, 0.0, 0.0);
		TestTrue(TEXT("A dab outside the clamp rect reaches nothing"), Mapping.GetDabTexelRect(Outside, 1.0, Tests::VegaTextureSize).IsEmpty());

		FMeshPaintWorldChannelMapping NonUniform;
		NonUniform.UVToWorldScale = FVector2D(1000.0, 2000.0);
		NonUniform.WorldToUVBias = FVector2D(0.5, 0.5);
		const FIntRect Rect = NonUniform.GetDabTexelRect(FVector::ZeroVector, 100.0, FIntPoint(100, 100));
		TestTrue(TEXT("Width is the world diameter over the X texel size"), Rect.Width() >= 20 && Rect.Width() <= 22);
		TestTrue(TEXT("Height is the world diameter over the Y texel size"), Rect.Height() >= 10 && Rect.Height() <= 12);
	}

	// Texel centre round trip.
	for (const FIntPoint Texel : { FIntPoint(0, 0), FIntPoint(511, 511), FIntPoint(300, 17) })
	{
		const FVector2D WorldXY = Mapping.TexelCentreToWorldXY(Texel, Tests::VegaTextureSize);
		const FVector2D BackToTexel = Mapping.WorldToUV(FVector(WorldXY, 0.0)) * FVector2D(Tests::VegaTextureSize) - FVector2D(0.5, 0.5);
		TestTrue(*FString::Printf(TEXT("Texel centre round trip %d %d"), Texel.X, Texel.Y), BackToTexel.Equals(FVector2D(Texel), 1.e-6));
	}
	return true;
}

#endif
