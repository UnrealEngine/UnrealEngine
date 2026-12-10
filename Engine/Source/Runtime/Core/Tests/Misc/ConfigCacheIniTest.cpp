// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include "Tests/TestHarnessAdapter.h"

// Android low level tests can't write the scratch ini files; see ConfigUtilitiesTest.cpp
#if !PLATFORM_ANDROID

namespace UE::ConfigCacheIniTest::Private
{

constexpr FStringView BaseIniName = TEXTVIEW("ConfigBranchReloadTest");
constexpr FStringView LayerTag = TEXTVIEW("ConfigBranchReloadTest");
const TCHAR* const Section = TEXT("ConfigBranchReloadTest");

/**
 * A GConfig branch whose static, PluginOverride and saved files all live in a scratch directory, with a file-based
 * dynamic layer and then a string-based dynamic layer of the same priority added on top. Both set SharedKey, so the
 * string layer's value is the one in effect.
 */
struct FTestBranch
{
	FString RootDir;
	FString ProjectConfigDir;
	FString GeneratedConfigDir;
	FString FileLayerPath;
	FString BranchFilename;
	bool bLoaded = false;

	FTestBranch()
	{
		RootDir = FPaths::Combine(FPlatformProcess::UserTempDir(), FString::Printf(TEXT("ConfigBranchReloadTest-%s"), *FGuid::NewGuid().ToString()));
		FPaths::NormalizeFilename(RootDir);
		// FConfigContext requires both directories to end in "Config/"
		ProjectConfigDir = FPaths::Combine(RootDir, TEXT("Config")) + TEXT("/");
		GeneratedConfigDir = FPaths::Combine(RootDir, TEXT("Saved"), TEXT("Config")) + TEXT("/");
		FileLayerPath = FPaths::Combine(RootDir, TEXT("FileLayer.ini"));

		const FString IniName(BaseIniName);
		if (!WriteIni(FPaths::Combine(ProjectConfigDir, FString::Printf(TEXT("Default%s.ini"), *IniName)), TEXT("StaticKey=FromStatic")) ||
			!WriteIni(FPaths::Combine(ProjectConfigDir, FString::Printf(TEXT("PluginOverride%s.ini"), *IniName)), TEXT("OverrideKey=FromOverride")) ||
			!WriteFileLayer(TEXT("FromFile")))
		{
			return;
		}

		FConfigContext Context = FConfigContext::ReadIntoGConfig();
		SetDirectories(Context);
		if (!Context.Load(*IniName, BranchFilename))
		{
			return;
		}
		bLoaded = true;

		FConfigBranch* Branch = Find();
		if (Branch == nullptr)
		{
			return;
		}
		Branch->AddDynamicLayersToHierarchy({ { FileLayerPath, FName(LayerTag), (uint16)DynamicLayerPriority::EnginePlugin } });
		Branch->AddDynamicLayerStringToHierarchy(TEXT("StringLayer"),
			FString::Printf(TEXT("[%s]\r\nStringKey=FromString\r\nSharedKey=FromString\r\n"), Section),
			FName(LayerTag), DynamicLayerPriority::EnginePlugin);
	}

	~FTestBranch()
	{
		if (bLoaded)
		{
			GConfig->Remove(BranchFilename);
		}
		IFileManager::Get().DeleteDirectory(*RootDir, false /* RequireExists */, true /* Tree */);
	}

	static bool WriteIni(const FString& Path, const TCHAR* Lines)
	{
		return FFileHelper::SaveStringToFile(FString::Printf(TEXT("[%s]\r\n%s\r\n"), Section, Lines), *Path);
	}

	bool WriteFileLayer(const TCHAR* FileKeyValue) const
	{
		return WriteIni(FileLayerPath, *FString::Printf(TEXT("FileKey=%s\r\nSharedKey=FromFile"), FileKeyValue));
	}

	void SetDirectories(FConfigContext& Context) const
	{
		Context.ProjectConfigDir = ProjectConfigDir;
		Context.GeneratedConfigDir = GeneratedConfigDir;
	}

	FConfigBranch* Find() const
	{
		return GConfig->FindBranch(FName(BaseIniName), BranchFilename);
	}
};

FString GetValue(const FConfigBranch& Branch, const TCHAR* Key)
{
	FString Value;
	Branch.InMemoryFile.GetString(Section, Key, Value);
	return Value;
}

int32 CountLayers(FConfigBranch& Branch, DynamicLayerPriority Priority)
{
	int32 Count = 0;
	for (FConfigBranch::DynamicLayerList::TIterator Node(Branch.DynamicLayers.GetHead()); Node; ++Node)
	{
		Count += Node->Priority == (uint16)Priority ? 1 : 0;
	}
	return Count;
}

void CheckLayersAfterReload(FConfigBranch& Branch)
{
	CHECK(GetValue(Branch, TEXT("StaticKey")) == TEXT("FromStatic"));
	CHECK(GetValue(Branch, TEXT("FileKey")) == TEXT("FromFileAgain"));
	CHECK(GetValue(Branch, TEXT("StringKey")) == TEXT("FromString"));
	CHECK(GetValue(Branch, TEXT("OverrideKey")) == TEXT("FromOverride"));
	// the string layer was added after the file layer with the same priority, so it has to still win
	CHECK(GetValue(Branch, TEXT("SharedKey")) == TEXT("FromString"));
	CHECK(CountLayers(Branch, DynamicLayerPriority::ProjectPluginOverrides) == 1);
	CHECK(CountLayers(Branch, DynamicLayerPriority::EnginePlugin) == 2);
}

} // namespace UE::ConfigCacheIniTest::Private

TEST_CASE_NAMED(FConfigBranchForceReloadKeepsDynamicLayersTest, "System::Core::Misc::ConfigBranch::ForceReloadKeepsDynamicLayers", "[Core][Config]")
{
	using namespace UE::ConfigCacheIniTest::Private;

	FTestBranch TestBranch;
	REQUIRE(TestBranch.bLoaded);
	FConfigBranch* Branch = TestBranch.Find();
	REQUIRE(Branch != nullptr);
	// with -ConfigReplayMethod=0 the branch keeps no dynamic layers, so there is nothing to reload
	if (Branch->ReplayMethod == EBranchReplayMethod::NoReplay)
	{
		return;
	}
	REQUIRE(GetValue(*Branch, TEXT("SharedKey")) == TEXT("FromString"));

	// changed on disk so the reload has to read the file layer again to pass
	REQUIRE(TestBranch.WriteFileLayer(TEXT("FromFileAgain")));

	FConfigContext Context = FConfigContext::ForceReloadIntoGConfig();
	TestBranch.SetDirectories(Context);
	CHECK(Context.Load(*FString(BaseIniName)));

	Branch = TestBranch.Find();
	REQUIRE(Branch != nullptr);
	CheckLayersAfterReload(*Branch);
}

TEST_CASE_NAMED(FConfigBranchSafeReloadKeepsDynamicLayersTest, "System::Core::Misc::ConfigBranch::SafeReloadKeepsDynamicLayers", "[Core][Config]")
{
	using namespace UE::ConfigCacheIniTest::Private;

	FTestBranch TestBranch;
	REQUIRE(TestBranch.bLoaded);
	FConfigBranch* Branch = TestBranch.Find();
	REQUIRE(Branch != nullptr);
	// with -ConfigReplayMethod=0 the branch keeps no dynamic layers, so there is nothing to reload
	if (Branch->ReplayMethod == EBranchReplayMethod::NoReplay)
	{
		return;
	}
	REQUIRE(GetValue(*Branch, TEXT("SharedKey")) == TEXT("FromString"));

	REQUIRE(TestBranch.WriteFileLayer(TEXT("FromFileAgain")));

	Branch->SafeUnload();
	Branch->SafeReload();

	CheckLayersAfterReload(*Branch);
}

#endif // !PLATFORM_ANDROID

#endif // WITH_TESTS
