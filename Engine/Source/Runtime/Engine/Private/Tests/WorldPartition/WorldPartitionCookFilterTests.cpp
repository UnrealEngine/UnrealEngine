// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/Cook/WorldPartitionCookPackageContextInterface.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace WorldPartitionTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPartitionCookRootPathFilterTest, "System.Engine.WorldPartition.Cook.RootPathFilter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FWorldPartitionCookRootPathFilterTest::RunTest(const FString& Parameters)
	{
		FWorldPartitionCookPackageContextParams Params;
		TestTrue(TEXT("No filter: a world's own root is included"), Params.IsGeneratedRootPathIncluded(TEXTVIEW("/BasePlugin/Maps/MapA")));
		TestTrue(TEXT("No filter: an External Data Layer root is included"), Params.IsGeneratedRootPathIncluded(TEXTVIEW("/MyPlugin/EDL/70D7A16C/BasePlugin/Maps/MapA")));

		Params.GeneratedRootPathFilter = TEXT("/MyPlugin/");
		TestTrue(TEXT("Filter: a root under the filter is included"), Params.IsGeneratedRootPathIncluded(TEXTVIEW("/MyPlugin/EDL/70D7A16C/BasePlugin/Maps/MapA")));
		TestTrue(TEXT("Filter: a root under the filter in another case is included"), Params.IsGeneratedRootPathIncluded(TEXTVIEW("/myplugin/EDL/70D7A16C/BasePlugin/Maps/MapA")));
		TestFalse(TEXT("Filter: the world's own root is excluded"), Params.IsGeneratedRootPathIncluded(TEXTVIEW("/BasePlugin/Maps/MapA")));
		TestFalse(TEXT("Filter: another plugin's External Data Layer root is excluded"), Params.IsGeneratedRootPathIncluded(TEXTVIEW("/OtherPlugin/EDL/12345678/BasePlugin/Maps/MapA")));
		TestFalse(TEXT("Filter: a plugin whose name starts with the filtered plugin's name is excluded"), Params.IsGeneratedRootPathIncluded(TEXTVIEW("/MyPluginExtra/EDL/12345678/BasePlugin/Maps/MapA")));
		TestFalse(TEXT("Filter: a content bundle root of another plugin is excluded"), Params.IsGeneratedRootPathIncluded(TEXTVIEW("/OtherPlugin/CB/ABC/BasePlugin/Maps/MapA/_Generated_/")));
		return true;
	}

	class FTestCookPackageContext : public IWorldPartitionCookPackageContext
	{
	public:
		virtual void RegisterPackageCookPackageGenerator(IWorldPartitionCookPackageGenerator* Generator) override {}
		virtual void UnregisterPackageCookPackageGenerator(IWorldPartitionCookPackageGenerator* Generator) override {}
		virtual const FWorldPartitionCookPackage* AddPackageToGenerate(IWorldPartitionCookPackageGenerator* Generator, IWorldPartitionCookPackageObject* InCookPackageObject, const FString& Root, const FString& RelativePath) override
		{
			return nullptr;
		}
		virtual FString GetGeneratedPackagePath(IWorldPartitionCookPackageObject* InCookPackageObject) const override
		{
			return FString();
		}
		virtual bool GatherPackagesToCook(const FWorldPartitionCookPackageContextParams& InParams) override
		{
			return false;
		}
		virtual const FWorldPartitionCookPackageContextParams& GetParams() const override
		{
			return Params;
		}
		virtual void ReportSaveDependency(UE::Cook::FCookDependency CookDependency) const override {}

	private:
		FWorldPartitionCookPackageContextParams Params;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldPartitionCookWithStreamingDisabledTest, "System.Engine.WorldPartition.Cook.ShouldCookWithStreamingDisabled", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FWorldPartitionCookWithStreamingDisabledTest::RunTest(const FString& Parameters)
	{
		const UWorld::InitializationValues IVS = UWorld::InitializationValues()
			.InitializeScenes(false)
			.AllowAudioPlayback(false)
			.RequiresHitProxies(false)
			.CreatePhysicsScene(false)
			.CreateNavigation(false)
			.CreateAISystem(false)
			.ShouldSimulatePhysics(false)
			.EnableTraceCollision(false)
			.SetTransactional(false)
			.CreateFXSystem(false)
			.CreateWorldPartition(true)
			.EnableWorldPartitionStreaming(true);
		UWorld* World = UWorld::CreateWorld(EWorldType::Inactive, /*bInformEngineOfWorld=*/false, TEXT("CookWithStreamingDisabledWorld"), /*InWorldPackage=*/nullptr,
			/*bAddToRoot=*/true, SP_NumPlatforms, &IVS, /*bInSkipInitWorld=*/true);
		if (!TestNotNull(TEXT("Expected a world"), World))
		{
			return false;
		}
		ON_SCOPE_EXIT { World->DestroyWorld(/*bInformEngineOfWorld=*/false); };

		UWorldPartition* WorldPartition = World->GetWorldPartition();
		if (!TestNotNull(TEXT("Expected a partitioned world"), WorldPartition))
		{
			return false;
		}

		const UWorldPartition::FShouldCookWithStreamingDisabled SavedDelegate = UWorldPartition::ShouldCookWithStreamingDisabled;
		ON_SCOPE_EXIT { UWorldPartition::ShouldCookWithStreamingDisabled = SavedDelegate; };

		FTestCookPackageContext CookContext;

		UWorldPartition::ShouldCookWithStreamingDisabled.Unbind();
		WorldPartition->bEnableStreaming = true;
		WorldPartition->BeginCook(CookContext);
		TestTrue(TEXT("Unbound: streaming stays enabled during the cook"), WorldPartition->bEnableStreaming);
		WorldPartition->EndCook(CookContext);
		TestTrue(TEXT("Unbound: streaming is enabled after the cook"), WorldPartition->bEnableStreaming);

		const UWorldPartition* QueriedWorldPartition = nullptr;
		UWorldPartition::ShouldCookWithStreamingDisabled.BindLambda([&QueriedWorldPartition](const UWorldPartition& InWorldPartition)
		{
			QueriedWorldPartition = &InWorldPartition;
			return false;
		});
		WorldPartition->BeginCook(CookContext);
		TestTrue(TEXT("The delegate is asked about the world partition being cooked"), QueriedWorldPartition == WorldPartition);
		TestTrue(TEXT("Delegate returns false: streaming stays enabled during the cook"), WorldPartition->bEnableStreaming);
		WorldPartition->EndCook(CookContext);
		TestTrue(TEXT("Delegate returns false: streaming is enabled after the cook"), WorldPartition->bEnableStreaming);

		UWorldPartition::ShouldCookWithStreamingDisabled.BindLambda([](const UWorldPartition&) { return true; });
		WorldPartition->BeginCook(CookContext);
		TestFalse(TEXT("Delegate returns true: streaming is disabled during the cook"), WorldPartition->bEnableStreaming);
		WorldPartition->EndCook(CookContext);
		TestTrue(TEXT("Delegate returns true: EndCook enables streaming again"), WorldPartition->bEnableStreaming);

		WorldPartition->bEnableStreaming = false;
		WorldPartition->BeginCook(CookContext);
		TestFalse(TEXT("Streaming already disabled: it stays disabled during the cook"), WorldPartition->bEnableStreaming);
		WorldPartition->EndCook(CookContext);
		TestFalse(TEXT("Streaming already disabled: EndCook does not enable it"), WorldPartition->bEnableStreaming);

		return true;
	}
}

#endif
