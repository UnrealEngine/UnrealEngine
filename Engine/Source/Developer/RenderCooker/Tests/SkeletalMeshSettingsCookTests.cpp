// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The project settings of skeletal meshes in a cooker without Engine, whose classes own them.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && !WITH_ENGINE && WITH_EDITOR

#include "CoreGlobals.h"
#include "GPUSkinPublicDefs.h"
#include "MainLoop.h"
#include "MainLoopContext.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMisc.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "RenderCooker/SkeletalMeshCookStepIds.h"
#include "RenderCookerTestShaders.h"
#include "SkeletalMeshCookSettings.h"
#include "SkeletalMeshProjectSettings.h"
#include "TestHarness.h"
#include "UObject/PerPlatformProperties.h"

namespace UE::Cook::Tests
{

namespace
{
	// Counts the errors about skeletal mesh settings logged while it lives.
	struct FSettingErrorCounter final : public FOutputDevice
	{
		FSettingErrorCounter()
		{
			GLog->FlushThreadedLogs();
			GLog->AddOutputDevice(this);
		}

		virtual ~FSettingErrorCounter() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR*, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if ((Verbosity & ELogVerbosity::VerbosityMask) == ELogVerbosity::Error && Category == TEXT("LogSkeletalMesh"))
			{
				++Num;
			}
		}

		int32 GetNum() const
		{
			GLog->FlushThreadedLogs();
			return Num;
		}

		int32 Num = 0;
	};

	// An engine config of its own, so the settings of the test process keep their values.
	struct FScopedEngineIni
	{
		explicit FScopedEngineIni(const TCHAR* Text)
		{
			FConfigFile File;
			File.CombineFromBuffer(Text, Filename);
			GConfig->Add(Filename, File);
		}

		~FScopedEngineIni()
		{
			GConfig->Remove(Filename);
		}

		UE_NONCOPYABLE(FScopedEngineIni);

		const FString Filename = TEXT("SkeletalMeshSettingsCookTests.ini");
	};
}

// Catches: a setting read under another name, from another section, or without its platforms.
TEST_CASE("RenderCooker::SkeletalMeshSettings::Every setting is read from the config", "[RenderCooker][SkeletalMeshSettings]")
{
	FScopedEngineIni Ini(TEXT(
		"[/Script/Engine.RendererSettings]\n"
		"DefaultBoneInfluenceLimit=(Default=8,PerPlatform=((\"Mobile\", 4)))\n"
		"MaxSkinBones=(Default=1000,PerPlatform=((\"Mobile\", 75)))\n"
		"bStreamSkeletalMeshLODs=(Default=False,PerPlatform=((\"Windows\", True)))\n"
		"bDiscardSkeletalMeshOptionalLODs=(Default=True,PerPlatform=((\"Windows\", False)))\n"
		"[/Script/Engine.Engine]\n"
		"UseSkeletalMeshMinLODPerQualityLevels=True\n"));
	FSettingErrorCounter Errors;
	FSkeletalMeshCookSettings Settings;
	Settings.Read(Ini.Filename);

	CHECK(Settings.DefaultBoneInfluenceLimit.GetValueForPlatform(TEXT("Windows")) == 8);
	CHECK(Settings.DefaultBoneInfluenceLimit.GetValueForPlatform(TEXT("Android")) == 4);
	CHECK(Settings.MaxSkinBones.GetValueForPlatform(TEXT("Windows")) == 1000);
	CHECK(Settings.MaxSkinBones.GetValueForPlatform(TEXT("Android")) == 75);
	CHECK(Settings.bStreamSkeletalMeshLODs.GetValueForPlatform(TEXT("Windows")));
	CHECK_FALSE(Settings.bStreamSkeletalMeshLODs.GetValueForPlatform(TEXT("Android")));
	CHECK_FALSE(Settings.bDiscardSkeletalMeshOptionalLODs.GetValueForPlatform(TEXT("Windows")));
	CHECK(Settings.bDiscardSkeletalMeshOptionalLODs.GetValueForPlatform(TEXT("Android")));
	CHECK(Settings.bMinLODPerQualityLevels);
	CHECK(Errors.GetNum() == 0);
}

// Catches: a value that can't be read and silently becomes the default, with which the cook then builds every mesh.
TEST_CASE("RenderCooker::SkeletalMeshSettings::A setting that can't be read logs an error", "[RenderCooker][SkeletalMeshSettings]")
{
	FScopedEngineIni Ini(TEXT(
		"[/Script/Engine.RendererSettings]\n"
		"DefaultBoneInfluenceLimit=8\n"
		"MaxSkinBones=(Default=1000)\n"));
	FSettingErrorCounter Errors;
	FSkeletalMeshCookSettings Settings;
	Settings.Read(Ini.Filename);

	CHECK(Errors.GetNum() == 1);
	CHECK(Settings.DefaultBoneInfluenceLimit.Default == 0);
	CHECK(Settings.MaxSkinBones.Default == 1000);
}

// Catches: the engine's own config not being read. It gives mobile platforms fewer bones than the class default.
TEST_CASE("RenderCooker::SkeletalMeshSettings::The engine's config is read", "[RenderCooker][SkeletalMeshSettings]")
{
	FSkeletalMeshCookSettings Settings;
	Settings.Read(GEngineIni);
	CHECK(Settings.MaxSkinBones.GetValueForPlatform(TEXT("Android")) == 256);
	CHECK(Settings.MaxSkinBones.GetValueForPlatform(TEXT("Windows")) == 65536);
}

// How many errors reading the settings logged right after the cooker started. Tests may supply settings of their own later.
static int32 GNumErrorsAtStart = INDEX_NONE;

static MainLoop::FAutoStep GReadSkeletalMeshSettings({
	.Id = "RenderCookerTests.ReadSkeletalMeshSettings",
	.Function = [](MainLoop::FContext&)
	{
		FSettingErrorCounter Errors;
		FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(TEXT("Windows"));
		GNumErrorsAtStart = Errors.GetNum();
	},
	.After = { Steps::SkeletalMeshSettings },
}, nullptr);

// Catches: a cooker that links RenderCooker and never supplies the settings.
TEST_CASE("RenderCooker::SkeletalMeshSettings::The cooker supplies the settings when it starts", "[RenderCooker][SkeletalMeshSettings]")
{
	CHECK(GNumErrorsAtStart == 0);
}

// Catches: a mesh without a limit of its own that is built without one, although the project has a default for the platform.
TEST_CASE("RenderCooker::SkeletalMeshSettings::A mesh without a bone influence limit gets the target platform's", "[RenderCooker][SkeletalMeshSettings]")
{
	const ITargetPlatform* TargetPlatform = GetTestTargetPlatform();
	REQUIRE(TargetPlatform);

	// The test supplies settings of its own. They get the cooker's values at the end, for the tests that run after this one, because
	// nothing gives out the cooker's own settings.
	static FSkeletalMeshCookSettings Settings;
	Settings.Read(GEngineIni);
	const FPerPlatformInt CookerLimit = Settings.DefaultBoneInfluenceLimit;
	FSkeletalMeshProjectSettings::SetProjectSettings([]() -> FSkeletalMeshProjectSettings::FValues
	{
		return { Settings.DefaultBoneInfluenceLimit, Settings.MaxSkinBones, Settings.bStreamSkeletalMeshLODs, Settings.bDiscardSkeletalMeshOptionalLODs };
	});
	ON_SCOPE_EXIT { Settings.DefaultBoneInfluenceLimit = CookerLimit; };

	FPerPlatformInt& Limit = Settings.DefaultBoneInfluenceLimit;
	Limit = FPerPlatformInt(6);
	Limit.PerPlatform.Add(TEXT("Windows"), 5);
	CHECK(FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(0, TargetPlatform) == 5);
	CHECK(FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(3, TargetPlatform) == 3);
#if PLATFORM_WINDOWS
	// Without a platform, the running one is used
	CHECK(FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(0) == 5);
#endif

	Limit.PerPlatform.Empty();
	CHECK(FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(0, TargetPlatform) == 6);
	Limit.Default = 0;
	CHECK(FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(0, TargetPlatform) == MAX_TOTAL_INFLUENCES);
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && !WITH_ENGINE && WITH_EDITOR
