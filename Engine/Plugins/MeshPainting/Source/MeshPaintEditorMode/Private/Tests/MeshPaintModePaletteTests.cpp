// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintMode.h"
#include "MeshPaintStrokeToolBase.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintModeValidPaletteNameTest, "Editor.MeshPainting.Mode.ValidPaletteName", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintModeValidPaletteNameTest::RunTest(const FString& Parameters)
{
	// Current names are kept.
	TestEqual(TEXT("VertexColor"), UMeshPaintMode::GetValidPaletteName(FName(TEXT("VertexColor"))), FName(TEXT("VertexColor")));
	TestEqual(TEXT("VertexWeights"), UMeshPaintMode::GetValidPaletteName(FName(TEXT("VertexWeights"))), FName(TEXT("VertexWeights")));
	TestEqual(TEXT("TextureColor"), UMeshPaintMode::GetValidPaletteName(FName(TEXT("TextureColor"))), FName(TEXT("TextureColor")));
	TestEqual(TEXT("Texture"), UMeshPaintMode::GetValidPaletteName(FName(TEXT("Texture"))), FName(TEXT("Texture")));
	TestEqual(TEXT("WorldChannel"), UMeshPaintMode::GetValidPaletteName(FName(TEXT("WorldChannel"))), FName(TEXT("WorldChannel")));

	// Anything else, the names of the removed V2 palettes too, opens the vertex color palette.
	TestEqual(TEXT("TextureV2"), UMeshPaintMode::GetValidPaletteName(FName(TEXT("TextureV2"))), FName(TEXT("VertexColor")));
	TestEqual(TEXT("None"), UMeshPaintMode::GetValidPaletteName(NAME_None), FName(TEXT("VertexColor")));
	TestEqual(TEXT("Bogus"), UMeshPaintMode::GetValidPaletteName(FName(TEXT("Bogus"))), FName(TEXT("VertexColor")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintModePaletteVisualizationTest, "Editor.MeshPainting.Mode.PaletteVisualization", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintModePaletteVisualizationTest::RunTest(const FString& Parameters)
{
	// Without a tool the viewport shows what the palette paints, as it did before the tools were asked.
	auto PaintModeOf = [](const TCHAR* InPalette)
	{
		FMeshPaintViewportVisualization Visualization;
		UMeshPaintMode::GetPaletteViewportVisualization(FName(InPalette), Visualization);
		return TPair<int32, bool>((int32)Visualization.PaintMode, Visualization.Texture == nullptr && !Visualization.WorldChannel.IsSet());
	};
	TestEqual(TEXT("VertexColor"), PaintModeOf(TEXT("VertexColor")), TPair<int32, bool>((int32)EMeshPaintVisualizePaintMode::VertexColor, true));
	TestEqual(TEXT("VertexWeights"), PaintModeOf(TEXT("VertexWeights")), TPair<int32, bool>((int32)EMeshPaintVisualizePaintMode::VertexColor, true));
	TestEqual(TEXT("TextureColor"), PaintModeOf(TEXT("TextureColor")), TPair<int32, bool>((int32)EMeshPaintVisualizePaintMode::TextureColor, true));
	TestEqual(TEXT("Texture"), PaintModeOf(TEXT("Texture")), TPair<int32, bool>((int32)EMeshPaintVisualizePaintMode::TextureAsset, true));
	TestEqual(TEXT("WorldChannel"), PaintModeOf(TEXT("WorldChannel")), TPair<int32, bool>((int32)EMeshPaintVisualizePaintMode::TextureAsset, true));
	TestEqual(TEXT("Bogus"), PaintModeOf(TEXT("Bogus")), TPair<int32, bool>((int32)EMeshPaintVisualizePaintMode::VertexColor, true));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
