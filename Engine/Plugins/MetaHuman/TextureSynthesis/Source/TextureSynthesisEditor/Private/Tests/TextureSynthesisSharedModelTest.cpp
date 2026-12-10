// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/App.h"
#include "Misc/Paths.h"
#include "ResourceSource.h"
#include "Tasks/Task.h"
#include "TextureModel.h"
#include "TextureSynthesisTestModel.h"
#include "TextureSynthesisTestUtils.h"

namespace UE::TextureSynthesis::Tests
{
	/** The linear model bytes that the live model objects hold, each model once (FTextureModel::GetLoadedModelBytes). */
	static double GetLoadedModelMiB()
	{
		return static_cast<double>(FTextureModel::GetLoadedModelBytes()) / (1024.0 * 1024.0);
	}
}

/**
 * Model objects that load with ETextureModelSharing::Shared share one model: three objects, two of them loaded on two
 * tasks at once, hold one shared model and about the memory of one, while private objects hold one each. The head and the head
 * maps stay per object, a shared object gives the pixels of a private one, and the model goes with the last object.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisSharedModelTest,
	"TextureSynthesis.SharedModel.ThreeObjects", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisSharedModelTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	// The config file on disk keys a shared model of its own, apart from the one that hosts may hold.
	const FString Exported = ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	const FString ConfigFile = FPaths::Combine(Exported, TEXT("Config/texture_synthesis.json"));
	const int32 SharedBefore = FTextureModel::GetNumSharedModels();
	const double MemoryBefore = GetLoadedModelMiB();

	// One shared object, then two more loaded on two tasks at once.
	TArray<TUniquePtr<FTextureModel>> Shared;
	FString Error;
	Shared.Add(MakeUnique<FTextureModel>());
	if (!TestTrueWithError(*this, TEXT("The first shared object loads"), Shared[0]->Load(ConfigFile, Error, ETextureModelSharing::Shared), Error))
	{
		return false;
	}
	const double MemoryOneShared = GetLoadedModelMiB();
	TestEqual(TEXT("One shared model more"), FTextureModel::GetNumSharedModels(), SharedBefore + 1);

	TArray<FString> Errors;
	Errors.SetNum(2);
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Shared.Add(MakeUnique<FTextureModel>());
	}
	// Both loads start together on workers, so that they meet at the shared model's load lock.
	RunOnWorkers(*this, TEXT("Two shared loads"), 2, [&Shared, &Errors, &ConfigFile](int32 Index)
	{
		Shared[Index + 1]->Load(ConfigFile, Errors[Index], ETextureModelSharing::Shared);
	});
	for (int32 Index = 1; Index < Shared.Num(); ++Index)
	{
		TestTrue(FString::Printf(TEXT("Shared object %d loads on a task: %s"), Index, *Errors[Index - 1]), Shared[Index]->IsValid());
	}
	const double MemoryThreeShared = GetLoadedModelMiB();
	TestEqual(TEXT("Three shared objects hold one shared model"), FTextureModel::GetNumSharedModels(), SharedBefore + 1);

	// Private objects on top, for the comparison: each holds its own model.
	TArray<TUniquePtr<FTextureModel>> Private;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Private.Add(MakeUnique<FTextureModel>());
		TestTrueWithError(*this, FString::Printf(TEXT("Private object %d loads"), Index), Private.Last()->Load(ConfigFile, Error), Error);
		if (Index == 0)
		{
			TestEqual(TEXT("A private object adds no shared model"), FTextureModel::GetNumSharedModels(), SharedBefore + 1);
		}
	}
	const double MemoryThreePrivate = GetLoadedModelMiB();

	const double OneShared = MemoryOneShared - MemoryBefore;
	const double ThreeShared = MemoryThreeShared - MemoryBefore;
	const double ThreePrivate = MemoryThreePrivate - MemoryThreeShared;
	AddInfo(FString::Printf(TEXT("TSShared model memory (linear model bytes held): 1 shared object %.1f MiB, 3 shared objects %.1f MiB, 3 private objects %.1f MiB"),
		OneShared, ThreeShared, ThreePrivate));
	TestTrue(FString::Printf(TEXT("Two more shared objects add less than a tenth of a model (%.1f MiB for the first, %.1f MiB for three)"), OneShared, ThreeShared),
		ThreeShared - OneShared < 0.1 * OneShared);
	TestTrue(FString::Printf(TEXT("Three private objects hold more than twice the memory of one shared (%.1f against %.1f MiB)"), ThreePrivate, OneShared),
		ThreePrivate > 2.0 * OneShared);

	TestEqual(TEXT("A shared object reads the shared model"), Shared[1]->GetNumCharacters(), Private[0]->GetNumCharacters());
	TestEqual(TEXT("The model version is the same"), Shared[2]->GetModelVersion(), Private[0]->GetModelVersion());

	// The head stays per object, and a shared object makes the pixels of a private one. Needs a GPU and the test head.
	FHeadMesh Head;
	if (FApp::CanEverRender() && LoadTestHead(*this, Head) == ETestHeadResult::Loaded)
	{
		if (TestTrueWithError(*this, TEXT("SetHeadMesh"), Shared[0]->SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error)
				&& Private[0]->SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error), Error))
		{
			TestFalse(TEXT("The other shared objects have no head"), Shared[1]->HasHeadMesh() || Shared[2]->HasHeadMesh());

			FSynthesizeParams Params;
			Shared[0]->GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, Params.SkinColor, Error);
			Shared[0]->GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, Params.LipColor, Error);
			Params.HFIndex = 15;
			Params.Resolution = Shared[0]->GetTextureSize();
			TArray<FColor> SharedPixels;
			TArray<FColor> PrivatePixels;
			SharedPixels.SetNumUninitialized(Params.Resolution.X * Params.Resolution.Y);
			PrivatePixels.SetNumUninitialized(SharedPixels.Num());
			if (TestTrueWithError(*this, TEXT("GetTexture on the shared object"), Shared[0]->GetTexture(SharedPixels, Params, Error), Error)
				&& TestTrueWithError(*this, TEXT("GetTexture on the private object"), Private[0]->GetTexture(PrivatePixels, Params, Error), Error))
			{
				TestTrue(TEXT("The shared object makes the pixels of the private one"), SharedPixels == PrivatePixels);
			}
			TestTrue(TEXT("The shared object keeps its head maps"), Shared[0]->AreHeadMapsCurrent());
			TestFalse(TEXT("The other shared objects have no head maps"), Shared[1]->AreHeadMapsCurrent());
		}
	}

	// The shared model goes with the last object that holds it.
	Private.Reset();
	Shared.RemoveAt(0);
	TestEqual(TEXT("The shared model stays while objects hold it"), FTextureModel::GetNumSharedModels(), SharedBefore + 1);
	Shared.Reset();
	TestEqual(TEXT("The shared model is released with the last object"), FTextureModel::GetNumSharedModels(), SharedBefore);
	return true;
}

#endif
