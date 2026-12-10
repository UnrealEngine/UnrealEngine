// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CharacterTattooBuilderTestUtils.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Tests/AutomationCommon.h"

/** Self-checks of the shared posed-grid and test image fixtures, so the other tests can rely on them. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderTestUtilsFixturesTest, "CharacterCreationTools.TattooBuilder.TestUtils.Fixtures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderTestUtilsFixturesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;

	// The fake host outfit service is editor test code (no test UCLASS in the runtime module); Tool.Wardrobe checks it.

	// Test images: written and decodable at their size.
	const FString Directory = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("TattooBuilderTestUtils"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager::Get().MakeDirectory(*Directory, /*Tree*/ true);
	for (const TCHAR* Extension : { TEXT("png"), TEXT("tga"), TEXT("jpg") })
	{
		const FString Path = FPaths::Combine(Directory, FString::Printf(TEXT("Test.%s"), Extension));
		if (!TestTrue(FString::Printf(TEXT("MakeTestPng writes .%s"), Extension), MakeTestPng(Path, 24, 16, /*bInAlpha*/ true)))
		{
			continue;
		}
		FImage Image;
		if (TestTrue(FString::Printf(TEXT(".%s decodes"), Extension), FImageUtils::LoadImage(*Path, Image)))
		{
			TestEqual(FString::Printf(TEXT(".%s width"), Extension), int32(Image.SizeX), 24);
			TestEqual(FString::Printf(TEXT(".%s height"), Extension), int32(Image.SizeY), 16);
		}
		IFileManager::Get().Delete(*Path);
	}
	IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/ false, /*Tree*/ true);

#if WITH_EDITOR
	// Posed grid: built, mapped to the render order, posable.
	FTestWorldWrapper WorldWrapper;
	if (!TestTrue(TEXT("Test world"), WorldWrapper.CreateTestWorld(EWorldType::Editor)))
	{
		return false;
	}
	FPosedGrid Grid;
	FString Error;
	const bool bGrid = MakePosedGridComponent(WorldWrapper.GetTestWorld(), Grid, Error);
	if (!TestTrue(FString::Printf(TEXT("MakePosedGridComponent (%s)"), *Error), bGrid))
	{
		return false;
	}
	TestEqual(TEXT("One render vertex per surface vertex"), Grid.SurfaceData->RenderVertexIndices.Num(), Grid.SurfaceData->Positions.Num());
	TestEqual(TEXT("One render triangle per surface triangle"), Grid.SurfaceData->TriangleIds.Num(), Grid.SurfaceData->Indices.Num() / 3);
	TestEqual(TEXT("Two bones"), Grid.Mesh->GetRefSkeleton().GetNum(), 2);

	SetPosedGridBend(Grid, FRotator(0.0, 0.0, 30.0));
	const TArray<FTransform>& ComponentSpace = Grid.Component->GetComponentSpaceTransforms();
	if (TestEqual(TEXT("Component-space transforms of both bones"), ComponentSpace.Num(), 2))
	{
		TestFalse(TEXT("The Bend bone is posed"), ComponentSpace[1].GetRotation().Equals(FQuat::Identity, 1e-4));
	}
	Grid.Component->UnregisterComponent();
#endif
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
