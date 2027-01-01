// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "UserGeneratedContentLocalizationExport.h"

#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Text.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Tests/FakeSourceControlProvider.h"
#include "Tests/TestHarnessAdapter.h"

TEST_CASE_NAMED(FUserGeneratedContentSetLocalizationTargetNameTest, "System::Editor::Localization::UserGeneratedContent::SetLocalizationTargetName", "[EditorContext][Localization][EngineFilter]")
{
	using namespace UserGeneratedContentLocalization;

	const FString PluginName = TEXT("TestUGC") + FGuid::NewGuid().ToString();
	const FString PluginDirectory = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / PluginName);
	const FString PluginFilename = PluginDirectory / PluginName + TEXT(".uplugin");
	ON_SCOPE_EXIT
	{
		IPluginManager::Get().RemoveFromPluginsList(PluginFilename);
		IFileManager::Get().DeleteDirectory(*PluginDirectory, /*RequireExists*/false, /*Tree*/true);
	};

	REQUIRE(FFileHelper::SaveStringToFile(TEXT("{ \"FileVersion\": 3, \"CanContainContent\": true }"), *PluginFilename));
	REQUIRE(IPluginManager::Get().AddToPluginsList(PluginFilename));
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
	REQUIRE(Plugin.IsValid());
	REQUIRE(GetLocalizationTargetName(Plugin.ToSharedRef()) == PluginName);

	UE::SourceControl::Testing::FScopedFakeSourceControl SourceControl;
	UE::SourceControl::Testing::FFakeSourceControlProvider& Provider = SourceControl.GetFake();

	// Setting the name writes the descriptor, which has to be checked out first
	FText FailReason;
	REQUIRE(SetLocalizationTargetName(Plugin.ToSharedRef(), TEXT("TestTarget"), /*bUseSourceControl*/true, FailReason));
	CHECK(GetLocalizationTargetName(Plugin.ToSharedRef()) == TEXT("TestTarget"));
	CHECK(Provider.NumCheckOuts == 1);
	CHECK(Provider.LastCheckedOutFiles == TArray<FString>{ PluginFilename });

	FString DescriptorContents;
	REQUIRE(FFileHelper::LoadFileToString(DescriptorContents, *PluginFilename));
	CHECK(DescriptorContents.Contains(TEXT("TestTarget")));

	// An empty name goes back to the name of the plugin
	REQUIRE(SetLocalizationTargetName(Plugin.ToSharedRef(), FString(), /*bUseSourceControl*/false, FailReason));
	CHECK(GetLocalizationTargetName(Plugin.ToSharedRef()) == PluginName);
	CHECK(Provider.NumCheckOuts == 1);
	REQUIRE(FFileHelper::LoadFileToString(DescriptorContents, *PluginFilename));
	CHECK_FALSE(DescriptorContents.Contains(TEXT("TestTarget")));
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
