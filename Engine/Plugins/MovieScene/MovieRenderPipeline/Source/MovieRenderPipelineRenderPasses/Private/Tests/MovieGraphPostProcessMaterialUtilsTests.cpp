// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Graph/MovieGraphPostProcessMaterialUtils.h"

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "MoviePipelineDeferredPasses.h"
#include "MoviePipelineQueue.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

// Kept in its own namespace so these helpers cannot collide with same-named helpers in other test files in unity builds
namespace UE::MovieGraph::Private::Tests::PostProcessMaterialUtils
{
namespace
{
constexpr EAutomationTestFlags PostProcessMaterialUtilsTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

const TCHAR* DefaultMaterialPath = TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial");
const TCHAR* WorldGridMaterialPath = TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial");

/** Makes a pass. */
FMoviePipelinePostProcessPass MakePass(const FString& InName, const TCHAR* InMaterialPath, const bool bInIsEnabled)
{
	FMoviePipelinePostProcessPass Pass;
	Pass.Name = InName;
	Pass.Material = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(InMaterialPath));
	Pass.bEnabled = bInIsEnabled;
	return Pass;
}

/** Makes an enabled pass whose material is an object, which can be one that is not an asset. */
FMoviePipelinePostProcessPass MakeObjectPass(const FString& InName, UMaterialInterface* InMaterial)
{
	FMoviePipelinePostProcessPass Pass;
	Pass.Name = InName;
	Pass.Material = InMaterial;
	Pass.bEnabled = true;
	return Pass;
}

/** Materials that are not assets: two that have the same name in different objects, and one with another name in the first object. */
struct FNestedMaterials
{
	FNestedMaterials()
	{
		UMaterialInterface* ParentMaterial = LoadObject<UMaterialInterface>(nullptr, DefaultMaterialPath);
		UObject* FirstOuter = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage());
		UObject* SecondOuter = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage());
		FirstLeft.Reset(UMaterialInstanceDynamic::Create(ParentMaterial, FirstOuter, "Left"));
		SecondLeft.Reset(UMaterialInstanceDynamic::Create(ParentMaterial, SecondOuter, "Left"));
		FirstRight.Reset(UMaterialInstanceDynamic::Create(ParentMaterial, FirstOuter, "Right"));
	}

	bool IsValid() const
	{
		return FirstLeft.IsValid() && SecondLeft.IsValid() && FirstRight.IsValid();
	}

	TStrongObjectPtr<UMaterialInterface> FirstLeft;
	TStrongObjectPtr<UMaterialInterface> SecondLeft;
	TStrongObjectPtr<UMaterialInterface> FirstRight;
};
}

/**
* 1) Find the conflicts between post-process material passes with the function that the Deferred Renderer stops a render with
* 2) Verify passes with different output names and materials have none, and that a pass conflicts with an earlier pass that has its
*    output name (the name of its material, if it has no name) or a material with the same name, and with the beauty pass if it has
*    its output name and is written
* 3) Verify passes that are not rendered (not enabled, or with no material) have no conflicts, and that materials are told apart by
*    their own names, not by the names of the assets that they are in
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsConflictsTest, "VirtualProduction.MovieGraph.PostProcessMaterials.Conflicts", PostProcessMaterialUtilsTestFlags);
bool FMovieGraphPostProcessMaterialsConflictsTest::RunTest(const FString& Parameters)
{
	// Tests that InPasses have one conflict for each of InExpectedConflictParts, in order, whose description has that text
	auto TestConflicts = [this](const TCHAR* InWhat, const TArray<FMoviePipelinePostProcessPass>& InPasses, const FStringView InBeautyOutputName, const TArray<FString>& InExpectedConflictParts)
	{
		TArray<FString> Conflicts;
		const bool bHasConflicts = UE::MovieGraph::Private::FindPostProcessMaterialConflicts(InPasses, InBeautyOutputName, Conflicts);
		const FString AllConflicts = FString::Join(Conflicts, TEXT(" | "));

		TestEqual(FString::Printf(TEXT("%s: has conflicts"), InWhat), bHasConflicts, !InExpectedConflictParts.IsEmpty());
		if (!TestEqual(FString::Printf(TEXT("%s: number of conflicts (%s)"), InWhat, *AllConflicts), Conflicts.Num(), InExpectedConflictParts.Num()))
		{
			return;
		}

		for (int32 Index = 0; Index < Conflicts.Num(); ++Index)
		{
			TestTrue(FString::Printf(TEXT("%s: conflict %d has \"%s\" (%s)"), InWhat, Index, *InExpectedConflictParts[Index], *Conflicts[Index]),
				Conflicts[Index].Contains(InExpectedConflictParts[Index], ESearchCase::CaseSensitive));
		}
	};

	const FStringView BeautyName = TEXTVIEW("beauty");
	const FStringView NoBeauty;

	TestConflicts(TEXT("Different names and materials"), { MakePass(TEXT("base"), DefaultMaterialPath, true), MakePass(TEXT("extra"), WorldGridMaterialPath, true) }, BeautyName, {});
	TestConflicts(TEXT("Two passes with one material"), { MakePass(TEXT("base"), DefaultMaterialPath, true), MakePass(TEXT("second"), DefaultMaterialPath, true) }, BeautyName,
		{ TEXT("'base' and 'second' both use a material named 'DefaultMaterial'") });
	TestConflicts(TEXT("Two passes with one name"), { MakePass(TEXT("Same"), DefaultMaterialPath, true), MakePass(TEXT("SAME"), WorldGridMaterialPath, true) }, BeautyName,
		{ TEXT("is named 'SAME'") });
	TestConflicts(TEXT("A pass that is named like the material that names another pass"),
		{ MakePass(FString(), WorldGridMaterialPath, true), MakePass(TEXT("WorldGridMaterial"), DefaultMaterialPath, true) }, BeautyName, { TEXT("is named 'WorldGridMaterial'") });
	TestConflicts(TEXT("Three passes with one name and material"),
		{ MakePass(FString(), DefaultMaterialPath, true), MakePass(FString(), DefaultMaterialPath, true), MakePass(FString(), DefaultMaterialPath, true) }, BeautyName,
		{ TEXT("is named 'DefaultMaterial'"), TEXT("is named 'DefaultMaterial'") });

	TestConflicts(TEXT("A pass with the name of the beauty pass"), { MakePass(TEXT("Beauty"), DefaultMaterialPath, true) }, BeautyName, { TEXT("'Beauty' has the same name as the beauty pass") });
	TestConflicts(TEXT("A pass with the name of a beauty pass that is not written"), { MakePass(TEXT("Beauty"), DefaultMaterialPath, true) }, NoBeauty, {});

	FMoviePipelinePostProcessPass PassWithNoMaterial;
	PassWithNoMaterial.Name = TEXT("base");
	PassWithNoMaterial.bEnabled = true;
	TestConflicts(TEXT("A pass that is not enabled"), { MakePass(TEXT("base"), DefaultMaterialPath, true), MakePass(TEXT("base"), DefaultMaterialPath, false) }, BeautyName, {});
	TestConflicts(TEXT("A pass with no material"), { MakePass(TEXT("base"), DefaultMaterialPath, true), PassWithNoMaterial }, BeautyName, {});

	const FNestedMaterials Materials;
	if (!Materials.IsValid())
	{
		AddError(TEXT("Unable to create the material instances."));
		return false;
	}

	TestConflicts(TEXT("Materials with one name in different objects"), { MakeObjectPass(TEXT("one"), Materials.FirstLeft.Get()), MakeObjectPass(TEXT("two"), Materials.SecondLeft.Get()) }, BeautyName,
		{ TEXT("'one' and 'two' both use a material named 'Left'") });
	TestConflicts(TEXT("Materials with different names in one object"), { MakeObjectPass(TEXT("one"), Materials.FirstLeft.Get()), MakeObjectPass(TEXT("two"), Materials.FirstRight.Get()) }, BeautyName, {});
	TestConflicts(TEXT("Passes that are named by materials that are not assets"), { MakeObjectPass(FString(), Materials.FirstLeft.Get()), MakeObjectPass(TEXT("left"), Materials.FirstRight.Get()) }, BeautyName,
		{ TEXT("is named 'left'") });

	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
