// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetProcessorManager.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetVisibilityFilter.h"
#include "Async/Async.h"
#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/PlatformTime.h"
#include "ISemanticSearchModule.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Settings/SemanticSearchSettings.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"
#include "UObject/NoExportTypes.h"
#include "UObject/UObjectGlobals.h"

namespace UE::SemanticSearch
{
	struct FIndexingPreparationTestState
	{
		bool bComplete = false;
		bool bCompletedOnGameThread = false;
		int32 Count = INDEX_NONE;
	};

	class FVerifyIndexingPreparation : public IAutomationLatentCommand
	{
	public:
		FVerifyIndexingPreparation(FAutomationTestBase* InTest, const TSharedRef<FIndexingPreparationTestState>& InState)
			: Test(InTest)
			, State(InState)
			, StartTime(FPlatformTime::Seconds())
		{
		}

		virtual bool Update() override
		{
			if (!State->bComplete)
			{
				if (FPlatformTime::Seconds() - StartTime > 30.0)
				{
					Test->AddError(TEXT("Background asset counting timed out."));
					return true;
				}
				return false;
			}
			Test->TestTrue(TEXT("Asset counting completes on the game thread"), State->bCompletedOnGameThread);
			Test->TestEqual(TEXT("Asset counting retains its captured empty folder after settings change"), State->Count, 0);
			return true;
		}

	private:
		FAutomationTestBase* Test;
		TSharedRef<FIndexingPreparationTestState> State;
		double StartTime;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIndexingPreparationTest,
		"System.SemanticSearch.Indexing.Preparation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FIndexingPreparationTest::RunTest(const FString& Parameters)
	{
		USemanticSearchSettings* Settings = GetMutableDefault<USemanticSearchSettings>();
		const TArray<FDirectoryPath> OriginalPaths = Settings->IndexedPaths;
		ON_SCOPE_EXIT
		{
			Settings->IndexedPaths = OriginalPaths;
		};
		FDirectoryPath CapturedDirectory;
		CapturedDirectory.Path = TEXT("/Game/SemanticSearchPreparationTest_") + FGuid::NewGuid().ToString() + TEXT("/");
		Settings->IndexedPaths = {CapturedDirectory};
		const TArray<FString> IndexedPaths = ISemanticSearchModule::GetIndexedPaths();
		const TSharedRef<const FAssetVisibilityFilter> Visibility = ISemanticSearchModule::GetAssetVisibilityFilter();
		FAssetData Asset;
		Asset.PackageName = FName(*(CapturedDirectory.Path + TEXT("Asset")));
		const bool bExpectedVisibility = Visibility->IsVisible(Asset);

		Settings->IndexedPaths.Reset();
		TFuture<TArray<bool>> WorkerQueries = Async(EAsyncExecution::ThreadPool,
			[IndexedPaths, Visibility, Asset]()
			{
				const FNameBuilder PackageName(Asset.PackageName);
				const FARFilter Filter = FAssetProcessorManager::Get().MakeSupportedAssetFilter();
				return TArray<bool>{
					ISemanticSearchModule::IsInIndexedFolder(PackageName.ToView(), IndexedPaths),
					ISemanticSearchModule::IsInIndexedFolder(TEXT("/Other/Asset"), IndexedPaths),
					Visibility->IsVisible(Asset),
					Filter.bIncludeOnlyOnDiskAssets};
			});
		const TArray<bool> Results = WorkerQueries.Get();
		TestTrue(TEXT("Worker folder checks retain their snapshot after live settings change"), Results[0]);
		TestFalse(TEXT("Worker folder checks reject assets outside the captured paths"), Results[1]);
		TestEqual(TEXT("The captured visibility rules agree on the game and worker threads"), Results[2], bExpectedVisibility);
		TestTrue(TEXT("The public supported-asset filter permits on-disk worker enumeration"), Results[3]);
		TestTrue(TEXT("The live folder settings are now empty"), ISemanticSearchModule::GetIndexedPaths().IsEmpty());

		Settings->IndexedPaths = {CapturedDirectory};
		const TSharedRef<FIndexingPreparationTestState> State = MakeShared<FIndexingPreparationTestState>();
		FAssetProcessorManager::Get().GetSupportedAssetCountAsync(
			[State](int32 Count)
			{
				State->Count = Count;
				State->bCompletedOnGameThread = IsInGameThread();
				State->bComplete = true;
			});
		AddCommand(new FVerifyIndexingPreparation(this, State));
		return true;
	}
}

#endif
