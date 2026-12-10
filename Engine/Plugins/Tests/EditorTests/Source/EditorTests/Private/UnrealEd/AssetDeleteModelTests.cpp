// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetDeleteModel.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ObjectToolsTests.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAssetDeleteModelTests_MemoryReferences,
	"Editor.AssetDeleteModel.MemoryReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FAssetDeleteModelTests_MemoryReferences::RunTest(const FString&)
{
	constexpr int32 NumAssets = 10;

	TArray<UObjectToolsTestObject*> Assets;
	for (int32 Index = 0; Index < NumAssets; ++Index)
	{
		const FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Engine/Editor/AssetDeleteModelTests/Asset"));
		UPackage* const Package = NewObject<UPackage>(nullptr, PackageName, RF_Transient);
		Assets.Add(NewObject<UObjectToolsTestObject>(Package, NAME_None, RF_Transactional | RF_Standalone));
	}

	// Assets[1] is referenced by another asset being deleted, Assets[3] by an object that is not being deleted.
	Assets[0]->StrongReference = Assets[1];

	UObjectToolsTestObject* const Referencer = NewObject<UObjectToolsTestObject>(GetTransientPackage());
	Referencer->AddToRoot();
	ON_SCOPE_EXIT
	{
		Referencer->RemoveFromRoot();
	};
	Referencer->StrongReference = Assets[3];

	TArray<UObject*> ObjectsToDelete;
	ObjectsToDelete.Append(Assets);
	FAssetDeleteModel Model(ObjectsToDelete);

	for (int32 TickCount = 0; TickCount < 100 && Model.GetState() != FAssetDeleteModel::Finished; ++TickCount)
	{
		Model.Tick(0.f);
	}
	if (!TestEqual(TEXT("The model should finish scanning"), (int32)Model.GetState(), (int32)FAssetDeleteModel::Finished))
	{
		return false;
	}

	const TArray<TSharedPtr<FPendingDelete>>& PendingDeletes = *Model.GetPendingDeletedAssets();
	TestEqual(TEXT("Number of pending deletes"), PendingDeletes.Num(), NumAssets);
	for (const TSharedPtr<FPendingDelete>& PendingDelete : PendingDeletes)
	{
		const int32 AssetIndex = Assets.IndexOfByKey(PendingDelete->GetObject());
		const int32 ExpectedRemaining = AssetIndex == 3 ? 1 : 0;
		TestEqual(*FString::Printf(TEXT("Remaining memory references of asset %d"), AssetIndex), PendingDelete->RemainingMemoryReferences, ExpectedRemaining);
		TestEqual(*FString::Printf(TEXT("Is asset %d referenced"), AssetIndex), PendingDelete->IsReferencedInMemoryByNonUndo(), AssetIndex == 3);
		TestFalse(*FString::Printf(TEXT("Is asset %d referenced by undo"), AssetIndex), PendingDelete->IsReferencedInMemoryByUndo());
		if (AssetIndex == 3)
		{
			TestTrue(TEXT("Asset 3 should report its external referencer"), PendingDelete->MemoryReferences.ExternalReferences.ContainsByPredicate([Referencer](const FReferencerInformation& Info) { return Info.Referencer == Referencer; }));
		}
	}
	TestTrue(TEXT("Something is referenced in memory"), Model.IsAnythingReferencedInMemoryByNonUndo());

	return true;
}
