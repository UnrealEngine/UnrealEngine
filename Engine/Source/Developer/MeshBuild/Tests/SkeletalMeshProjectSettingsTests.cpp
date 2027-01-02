// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The project settings of the skeletal mesh build. Their values are part of every skeletal mesh key.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "GPUSkinPublicDefs.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreMisc.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "SkeletalMeshProjectSettings.h"
#include "TestHarness.h"
#include "UObject/PerPlatformProperties.h"

namespace UE::MeshBuild::Tests
{

namespace
{
	// Supplies settings of its own while it lives.
	struct FScopedSettings
	{
		FScopedSettings()
		{
			Current = this;
			FSkeletalMeshProjectSettings::SetProjectSettings([]() -> FSkeletalMeshProjectSettings::FValues
			{
				return { Current->DefaultBoneInfluenceLimit, Current->MaxSkinBones, Current->bStreamLODs, Current->bDiscardOptionalLODs };
			});
		}

		~FScopedSettings()
		{
			FSkeletalMeshProjectSettings::SetProjectSettings(nullptr);
			Current = nullptr;
		}

		UE_NONCOPYABLE(FScopedSettings);

		static inline const FScopedSettings* Current = nullptr;

		FPerPlatformInt DefaultBoneInfluenceLimit = 0;
		FPerPlatformInt MaxSkinBones = 65536;
		FPerPlatformBool bStreamLODs = false;
		FPerPlatformBool bDiscardOptionalLODs = false;
	};

	struct FScopedVariable
	{
		FScopedVariable(const TCHAR* Name, int32 Value)
			: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
		{
			REQUIRE(Variable);
			Variable->Set(Value, ECVF_SetByConsole);
		}

		~FScopedVariable()
		{
			Variable->Unset(ECVF_SetByConsole);
		}

		UE_NONCOPYABLE(FScopedVariable);

		IConsoleVariable* Variable;
	};
}

// Catches: a changed clamp, default or variable name, which gives every skeletal mesh another key.
TEST_CASE("MeshBuild::SkeletalMeshProjectSettings::The bone count in the key", "[MeshBuild][SkeletalMeshProjectSettings]")
{
	FScopedSettings Settings;
	Settings.MaxSkinBones.PerPlatform.Add(TEXT("Mobile"), 75);

	SECTION("An 8-bit bone index limits it")
	{
		CHECK(FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(TEXT("Windows")) == 256);
		CHECK(FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(TEXT("Android")) == 75);
	}

	SECTION("A 16-bit bone index doesn't")
	{
		FScopedVariable Use16Bit(TEXT("r.GPUSkin.Support16BitBoneIndex"), 1);
		CHECK(FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(TEXT("Windows")) == 65536);

		FScopedVariable Compat(TEXT("Compat.MAX_GPUSKIN_BONES"), 1000);
		CHECK(FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(TEXT("Windows")) == 1000);
		CHECK(FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(TEXT("Android")) == 75);
	}

	SECTION("It is never below the influences of one vertex")
	{
		Settings.MaxSkinBones.Default = 1;
		CHECK(FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(TEXT("Windows")) == 12);
	}
}

TEST_CASE("MeshBuild::SkeletalMeshProjectSettings::The bone influence limit in the key", "[MeshBuild][SkeletalMeshProjectSettings]")
{
	FScopedSettings Settings;
	Settings.DefaultBoneInfluenceLimit = FPerPlatformInt(8);
	Settings.DefaultBoneInfluenceLimit.PerPlatform.Add(TEXT("Mobile"), 4);
	Settings.DefaultBoneInfluenceLimit.PerPlatform.Add(TEXT("IOS"), 2);

	// Catches: the platform or its group ignored, which gives the meshes of the platform another key
	CHECK(FSkeletalMeshProjectSettings::GetDefaultBoneInfluenceLimitForKey(TEXT("Windows")) == 8);
	CHECK(FSkeletalMeshProjectSettings::GetDefaultBoneInfluenceLimitForKey(TEXT("Android")) == 4);
	CHECK(FSkeletalMeshProjectSettings::GetDefaultBoneInfluenceLimitForKey(TEXT("IOS")) == 2);

	// Catches: a copy of the value, which misses an edit or a hotfix, and no limit turned into the highest one, which changes keys
	Settings.DefaultBoneInfluenceLimit.Default = 0;
	CHECK(FSkeletalMeshProjectSettings::GetDefaultBoneInfluenceLimitForKey(TEXT("Windows")) == 0);
}

// Catches: the project's default applied as a cap, or read before the mesh's own limit. The RenderCooker tests have the limits of a
// target platform.
TEST_CASE("MeshBuild::SkeletalMeshProjectSettings::A mesh's own bone influence limit wins over the project's", "[MeshBuild][SkeletalMeshProjectSettings]")
{
	FScopedSettings Settings;
	Settings.DefaultBoneInfluenceLimit = FPerPlatformInt(8);
	CHECK(FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(4) == 4);
	CHECK(FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(12) == 12);
}

// Catches: the two settings swapped, or the platform ignored.
TEST_CASE("MeshBuild::SkeletalMeshProjectSettings::LOD streaming is read per platform", "[MeshBuild][SkeletalMeshProjectSettings]")
{
	FScopedSettings Settings;
	Settings.bStreamLODs.PerPlatform.Add(TEXT("Windows"), true);
	Settings.bDiscardOptionalLODs.PerPlatform.Add(TEXT("Mobile"), true);

	CHECK(FSkeletalMeshProjectSettings::StreamsLODs(TEXT("Windows")));
	CHECK_FALSE(FSkeletalMeshProjectSettings::StreamsLODs(TEXT("Android")));
	CHECK_FALSE(FSkeletalMeshProjectSettings::DiscardsOptionalLODs(TEXT("Windows")));
	CHECK(FSkeletalMeshProjectSettings::DiscardsOptionalLODs(TEXT("Android")));
}

// Catches: a cooker that forgot to supply the settings and builds with defaults without telling anyone.
TEST_CASE("MeshBuild::SkeletalMeshProjectSettings::Reading settings nobody supplied logs an error", "[MeshBuild][SkeletalMeshProjectSettings]")
{
	struct FErrorCounter final : public FOutputDevice
	{
		FErrorCounter()
		{
			GLog->FlushThreadedLogs();
			GLog->AddOutputDevice(this);
		}

		virtual ~FErrorCounter() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName&) override
		{
			if ((Verbosity & ELogVerbosity::VerbosityMask) == ELogVerbosity::Error && FCString::Strstr(Text, TEXT("skeletal mesh build settings")))
			{
				++Num;
			}
		}

		int32 Num = 0;
	};

	FErrorCounter Errors;
	{
		FScopedSettings Settings;
		FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(TEXT("Windows"));
		GLog->FlushThreadedLogs();
		CHECK(Errors.Num == 0);
	}

	CHECK(FSkeletalMeshProjectSettings::GetMaxSkinBonesForKey(TEXT("Windows")) == 256);
	CHECK_FALSE(FSkeletalMeshProjectSettings::StreamsLODs(TEXT("Windows")));
	CHECK_FALSE(FSkeletalMeshProjectSettings::DiscardsOptionalLODs(TEXT("Windows")));
	CHECK(FSkeletalMeshProjectSettings::GetDefaultBoneInfluenceLimitForKey(TEXT("Windows")) == 0);
	GLog->FlushThreadedLogs();
	CHECK(Errors.Num == 4);

	CHECK(FSkeletalMeshProjectSettings::GetBoneInfluenceLimit(0) == MAX_TOTAL_INFLUENCES);
	GLog->FlushThreadedLogs();
	CHECK(Errors.Num == 5);
}

} // namespace UE::MeshBuild::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
