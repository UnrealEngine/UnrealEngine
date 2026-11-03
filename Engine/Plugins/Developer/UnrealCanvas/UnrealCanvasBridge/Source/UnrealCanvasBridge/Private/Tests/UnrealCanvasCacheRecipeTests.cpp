// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Cache/UnrealCanvasAssetConversionCache.h"
#include "RenderUtils.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealCanvasCacheMeshRecipeSubstrate,
	"UnrealCanvas.AssetCache.MeshRecipeSubstrate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealCanvasCacheMeshRecipeSubstrate::RunTest(const FString& Parameters)
{
	const FString Recipe = UUnrealCanvasAssetConversionCache::RecipeForKind(TEXT("mesh"));
	TestEqual(TEXT("The mesh recipe names this session's Substrate setting"),
		Recipe, Substrate::IsSubstrateEnabled() ? FString(TEXT("mesh3substrate")) : FString(TEXT("mesh3")));

	// Entries of the other setting and of earlier versions stay in the mesh folder for eviction and the sweep.
	for (const TCHAR* Other : { TEXT("mesh3"), TEXT("mesh3substrate"), TEXT("mesh2"), TEXT("mesh1") })
	{
		const FUnrealCanvasConversionKindDesc* Desc = UUnrealCanvasAssetConversionCache::FindConversionKindForRecipe(Other);
		TestTrue(FString::Printf(TEXT("%s maps to the mesh kind"), Other), Desc != nullptr && Desc->Kind == TEXT("mesh"));
	}
	TestNull(TEXT("A variant alone names no kind"), UUnrealCanvasAssetConversionCache::FindConversionKindForRecipe(TEXT("substrate")));
	return true;
}

#endif // WITH_AUTOMATION_TESTS
