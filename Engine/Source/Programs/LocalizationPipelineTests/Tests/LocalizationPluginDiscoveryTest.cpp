// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationBatchBuilder.h"
#include "LocalizationPluginDiscovery.h"

#include "LocalizationPipelineTestUtil.h"
#include "Misc/Paths.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
	/** A plugin descriptor declaring one localization target named after the plugin. */
	FString MakePluginDescriptor(const TCHAR* PluginName, const bool bIsPluginExtension = false)
	{
		return FString::Printf(TEXT("{\"FileVersion\":3,\"FriendlyName\":\"%s\",%s\"LocalizationTargets\":[{\"Name\":\"%s\",\"LoadingPolicy\":\"Game\",\"ConfigGenerationPolicy\":\"User\"}]}"),
			PluginName, bIsPluginExtension ? TEXT("\"bIsPluginExtension\":true,") : TEXT(""), PluginName);
	}

	void WritePlugin(const FString& PluginsDirectory, const TCHAR* PluginName, const bool bIsPluginExtension = false)
	{
		REQUIRE(WriteTestFile(PluginsDirectory / PluginName / FString(PluginName) + TEXT(".uplugin"), MakePluginDescriptor(PluginName, bIsPluginExtension)));
	}

	TArray<FString> GetNames(const TArray<FDiscoveredPlugin>& Plugins)
	{
		TArray<FString> Names;
		for (const FDiscoveredPlugin& Plugin : Plugins)
		{
			Names.Add(Plugin.Name);
		}
		return Names;
	}
}

TEST_CASE("System::Localization::Pipeline::PluginDiscovery::Discover", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;
	const FString& ProjectDirectory = TestDirectory.GetPath();

	SECTION("Plugins are found in the base directory, then the platform extensions, then the restricted ones, by name within each")
	{
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("Beta"));
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("Alpha"));
		WritePlugin(ProjectDirectory / TEXT("Platforms") / TEXT("Windows") / TEXT("Plugins"), TEXT("OnWindows"));
		WritePlugin(ProjectDirectory / TEXT("Restricted") / TEXT("NotForLicensees") / TEXT("Plugins"), TEXT("Restricted"));
		WritePlugin(ProjectDirectory / TEXT("Restricted") / TEXT("NotForLicensees") / TEXT("Platforms") / TEXT("Windows") / TEXT("Plugins"), TEXT("RestrictedOnWindows"));

		TArray<FDiscoveredPlugin> Plugins;
		REQUIRE(DiscoverPlugins(ProjectDirectory, TEXT("Plugins"), Plugins));
		CHECK(GetNames(Plugins) == TArray<FString>{ TEXT("Alpha"), TEXT("Beta"), TEXT("OnWindows"), TEXT("RestrictedOnWindows"), TEXT("Restricted") });
	}

	SECTION("Paths are ordered as UAT orders them, with backslashes and in upper case")
	{
		// "Foo/" before "FooBar/" with forward slashes; UAT compares "Foo\\" with "FooBar\\", and '\\' sorts after 'B'
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("Foo"));
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("FooBar"));
		// '_' sorts after the upper case letters UAT compares in, and before the lower case ones
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("A_b"));
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("Ab"));

		TArray<FDiscoveredPlugin> Plugins;
		REQUIRE(DiscoverPlugins(ProjectDirectory, TEXT("Plugins"), Plugins));
		CHECK(GetNames(Plugins) == TArray<FString>{ TEXT("Ab"), TEXT("A_b"), TEXT("FooBar"), TEXT("Foo") });
	}

	SECTION("A plugin under a .ubtignore is hidden, even one whose descriptor would not parse")
	{
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("Visible"));
		WritePlugin(ProjectDirectory / TEXT("Plugins") / TEXT("Ignored"), TEXT("Hidden"));
		REQUIRE(WriteTestFile(ProjectDirectory / TEXT("Plugins") / TEXT("Ignored") / TEXT("Broken") / TEXT("Broken.uplugin"), TEXT("{ not json")));
		REQUIRE(WriteTestFile(ProjectDirectory / TEXT("Plugins") / TEXT("Ignored") / TEXT(".ubtignore"), FString()));

		TArray<FDiscoveredPlugin> Plugins;
		REQUIRE(DiscoverPlugins(ProjectDirectory, TEXT("Plugins"), Plugins));
		CHECK(GetNames(Plugins) == TArray<FString>{ TEXT("Visible") });
	}

	SECTION("A .ubtignore beside a plugin's own descriptor does not hide it, as UBT finds the descriptor first")
	{
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("Kept"));
		REQUIRE(WriteTestFile(ProjectDirectory / TEXT("Plugins") / TEXT("Kept") / TEXT(".ubtignore"), FString()));

		TArray<FDiscoveredPlugin> Plugins;
		REQUIRE(DiscoverPlugins(ProjectDirectory, TEXT("Plugins"), Plugins));
		CHECK(GetNames(Plugins) == TArray<FString>{ TEXT("Kept") });
	}

	SECTION("A second plugin of a name already found is listed too, as UAT lists it, after the first")
	{
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("Twin"));
		WritePlugin(ProjectDirectory / TEXT("Restricted") / TEXT("NoRedist") / TEXT("Plugins"), TEXT("Twin"));

		TArray<FDiscoveredPlugin> Plugins;
		REQUIRE(DiscoverPlugins(ProjectDirectory, TEXT("Plugins"), Plugins));
		REQUIRE(Plugins.Num() == 2);
		CHECK(FPaths::IsUnderDirectory(Plugins[0].FilePath, ProjectDirectory / TEXT("Plugins")));
	}

	SECTION("Outside the engine, a platform the engine does not have contributes nothing")
	{
		WritePlugin(ProjectDirectory / TEXT("Platforms") / TEXT("NotAPlatform") / TEXT("Plugins"), TEXT("Unsynced"));

		TArray<FDiscoveredPlugin> Plugins;
		REQUIRE(DiscoverPlugins(ProjectDirectory, TEXT("Plugins"), Plugins));
		CHECK(Plugins.IsEmpty());
	}

	SECTION("A plugin extension is part of its parent, so it is not listed on its own")
	{
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("Parent"));
		WritePlugin(ProjectDirectory / TEXT("Platforms") / TEXT("Windows") / TEXT("Plugins"), TEXT("Parent_Windows"), /*bIsPluginExtension*/true);

		TArray<FDiscoveredPlugin> Plugins;
		REQUIRE(DiscoverPlugins(ProjectDirectory, TEXT("Plugins"), Plugins));
		CHECK(GetNames(Plugins) == TArray<FString>{ TEXT("Parent") });
	}

	SECTION("A descriptor that cannot be read fails the discovery, as UAT stops the run for it")
	{
		WritePlugin(ProjectDirectory / TEXT("Plugins"), TEXT("Readable"));
		REQUIRE(WriteTestFile(ProjectDirectory / TEXT("Plugins") / TEXT("Broken") / TEXT("Broken.uplugin"), TEXT("{ not json")));

		TArray<FDiscoveredPlugin> Plugins;
		CHECK_FALSE(DiscoverPlugins(ProjectDirectory, TEXT("Plugins"), Plugins));
		CHECK(GetNames(Plugins) == TArray<FString>{ TEXT("Readable") });
	}
}

TEST_CASE("System::Localization::Pipeline::PluginDiscovery::Batches", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;

	FBatchRequest Request;
	Request.ProjectRoot = TestDirectory.GetPath();
	Request.ProjectDirectory = TEXT("MyProject");
	Request.bIncludePlugins = true;

	const FString PluginsDirectory = Request.ProjectRoot / Request.ProjectDirectory / TEXT("Plugins");
	WritePlugin(PluginsDirectory, TEXT("MyPlugin"));

	SECTION("Included plugins are matched by name case-sensitively, as UAT matches them")
	{
		Request.IncludePlugins = { TEXT("myplugin") };
		CHECK(BuildLocalizationBatches(Request).Batches.IsEmpty());

		Request.IncludePlugins = { TEXT("MyPlugin") };
		CHECK(BuildLocalizationBatches(Request).Batches.Num() == 1);
	}

	SECTION("Excluded plugins are matched by name case-sensitively too")
	{
		Request.ExcludePlugins = { TEXT("myplugin") };
		CHECK(BuildLocalizationBatches(Request).Batches.Num() == 1);

		Request.ExcludePlugins = { TEXT("MyPlugin") };
		CHECK(BuildLocalizationBatches(Request).Batches.IsEmpty());
	}

	SECTION("A plugin in an extension directory is batched like any other")
	{
		WritePlugin(Request.ProjectRoot / Request.ProjectDirectory / TEXT("Restricted") / TEXT("NoRedist") / TEXT("Plugins"), TEXT("RestrictedPlugin"));

		const FBatchResult Result = BuildLocalizationBatches(Request);
		REQUIRE(Result.Batches.Num() == 2);
		CHECK(Result.Batches[1].RemoteFilenamePrefix == TEXT("RestrictedPlugin"));
		CHECK(Result.Batches[1].LocalizationTargetDirectory == TEXT("MyProject/Restricted/NoRedist/Plugins/RestrictedPlugin"));
	}

	SECTION("A plugin descriptor that cannot be read fails the batches")
	{
		REQUIRE(WriteTestFile(PluginsDirectory / TEXT("Broken") / TEXT("Broken.uplugin"), TEXT("{ not json")));
		CHECK_FALSE(BuildLocalizationBatches(Request).bSucceeded);
	}
}

}
