// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The morph target build in MeshBuild: what it makes of imported deltas and what it decides for a cook target. MeshBuild's own tests have
// no editor code.

#if WITH_LOW_LEVEL_TESTS && WITH_EDITOR

#include "Common/TargetPlatformBase.h"
#include "Common/TargetPlatformControlsBase.h"
#include "Common/TargetPlatformSettingsBase.h"
#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Interfaces/ITargetDevice.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Misc/ScopeExit.h"
#include "PlatformInfo.h"
#include "Rendering/MorphTargetBuild.h"
#include "Rendering/MorphTargetData.h"
#include "Rendering/MorphTargetVertexInfoBuffers.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "RHIStrings.h"
#include "Windows/WindowsPlatformProperties.h"

#include "TestHarness.h"

namespace UE::MeshBuilder::Tests
{

class FMorphPlatformSettings final : public TTargetPlatformSettingsBase<FWindowsPlatformProperties<false, false, false>>
{
public:
	explicit FMorphPlatformSettings(const TCHAR* IniPlatformName)
		: TTargetPlatformSettingsBase(nullptr, IniPlatformName)
	{
	}

	bool bMobileRendering = false;
	TArray<FName> ShaderFormats;

	virtual FConfigCacheIni* GetConfigSystem() const override { return GConfig; }
	virtual void GetAllPossibleShaderFormats(TArray<FName>& OutFormats) const override { OutFormats = ShaderFormats; }
	virtual void GetAllTargetedShaderFormats(TArray<FName>& OutFormats) const override { OutFormats = ShaderFormats; }
	virtual bool SupportsFeature(ETargetPlatformFeatures Feature) const override
	{
		return Feature == ETargetPlatformFeatures::MobileRendering ? bMobileRendering : TTargetPlatformSettingsBase::SupportsFeature(Feature);
	}
};

class FMorphPlatformControls final : public TTargetPlatformControlsBase<FWindowsPlatformProperties<false, false, false>>
{
public:
	FMorphPlatformControls(const PlatformInfo::FTargetPlatformInfo& InPlatformInfo, ITargetPlatformSettings* InSettings)
		: TTargetPlatformControlsBase(&InPlatformInfo, InSettings)
	{
	}

	virtual void EnableDeviceCheck(bool) override {}
	virtual void GetAllDevices(TArray<ITargetDevicePtr>&) const override {}
	virtual bool GenerateStreamingInstallManifest(const TMultiMap<FString, int32>&, const TSet<int32>&) const override { return true; }
	virtual ITargetDevicePtr GetDefaultDevice() const override { return nullptr; }
	virtual ITargetDevicePtr GetDevice(const FTargetDeviceId&) override { return nullptr; }
};

static const PlatformInfo::FTargetPlatformInfo& GetWindowsPlatformInfo()
{
	const ITargetPlatform* WindowsPlatform = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
	REQUIRE(WindowsPlatform != nullptr);
	return WindowsPlatform->GetTargetPlatformInfo();
}

/**
 * A Windows platform with its own config name. The answer for a cook target is cached by that name, so each case needs a new one.
 * No such platform has config files, so its config is this program's.
 */
struct FMorphPlatform
{
	explicit FMorphPlatform(const TCHAR* IniPlatformName)
		: Info(GetWindowsPlatformInfo())
		, DataDrivenInfo(*Info.DataDrivenPlatformInfo)
		, Settings(IniPlatformName)
		, Controls(Info, &Settings)
		, Platform(&Settings, &Controls)
	{
		Info.IniPlatformName = FName(IniPlatformName);
		Info.DataDrivenPlatformInfo = &DataDrivenInfo;
		DataDrivenInfo.IniPlatformName = Info.IniPlatformName;
	}

	PlatformInfo::FTargetPlatformInfo Info;
	FDataDrivenPlatformInfo DataDrivenInfo;
	FMorphPlatformSettings Settings;
	FMorphPlatformControls Controls;
	FTargetPlatformMerged Platform;
};

// Catches: deltas in the wrong order, which the CPU blend and the packing need sorted, and a wrong or stale list of sections, whose
// vertices then don't move.
TEST_CASE("MeshBuild::MorphTargetBuild::Imported deltas are filtered, sorted and assigned to sections", "[MeshBuild]")
{
	TArray<FSkelMeshSection> Sections;
	for (int32 SectionIndex = 0; SectionIndex < 2; ++SectionIndex)
	{
		FSkelMeshSection& Section = Sections.AddDefaulted_GetRef();
		Section.BaseVertexIndex = SectionIndex * 4;
		Section.NumVertices = 4;
	}

	FMorphTargetLODModel LODModel;
	LODModel.SectionIndices = { 0, 1 };

	const FMorphTargetDelta UnsortedDeltas[] =
	{
		{ FVector3f(0.0f, 0.0f, 5.0f), FVector3f::ZeroVector, 6u },
		{ FVector3f::ZeroVector, FVector3f::ZeroVector, 1u },
		{ FVector3f(2.0f, 0.0f, 0.0f), FVector3f::ZeroVector, 4u },
	};
	UE::MorphTargetBuild::PopulateDeltas(LODModel, UnsortedDeltas, Sections, false, true);

	REQUIRE(LODModel.Vertices.Num() == 2);
	CHECK(LODModel.NumVertices == 2);
	CHECK(LODModel.NumBaseMeshVerts == 3);
	CHECK(LODModel.bGeneratedByEngine);
	CHECK(LODModel.Vertices[0].SourceIdx == 4);
	CHECK(LODModel.Vertices[1].SourceIdx == 6);
	REQUIRE(LODModel.SectionIndices.Num() == 1);
	CHECK(LODModel.SectionIndices[0] == 1);

	// The deltas may be the model's own, which then keeps its vertex count
	UE::MorphTargetBuild::PopulateDeltas(LODModel, LODModel.Vertices, Sections, false, false);
	REQUIRE(LODModel.Vertices.Num() == 2);
	CHECK(LODModel.NumBaseMeshVerts == 3);
	CHECK_FALSE(LODModel.bGeneratedByEngine);
	CHECK(LODModel.Vertices[0].SourceIdx == 4);
	CHECK(LODModel.Vertices[1].SourceIdx == 6);
}

// Catches: a cook that drops the morph tangents a platform needs because it evaluates morph targets on the CPU, and one that
// keeps them for every platform, which makes the cooked meshes larger.
TEST_CASE("MeshBuild::MorphTargetBuild::A cook target that evaluates morph targets on the CPU keeps their tangents", "[MeshBuild]")
{
	using UE::MorphTargetBuild::DoesCookTargetRequireCPUMorphTangents;

	SECTION("GPU morph targets are the default")
	{
		CHECK_FALSE(DoesCookTargetRequireCPUMorphTangents(FMorphPlatform(TEXT("MorphTestDefault")).Platform));
	}

	SECTION("Mobile rendering")
	{
		FMorphPlatform Mobile(TEXT("MorphTestMobile"));
		Mobile.Settings.bMobileRendering = true;
		CHECK(DoesCookTargetRequireCPUMorphTangents(Mobile.Platform));
	}

	SECTION("Project and engine config")
	{
		struct FCase
		{
			const TCHAR* PlatformName;
			const TCHAR* Section;
			const TCHAR* Key;
			const TCHAR* Value;
			bool bExpected;
		};
		const FCase Cases[] = {
			{ TEXT("MorphTestRenderer0"), TEXT("/Script/Engine.RendererSettings"), TEXT("r.MorphTarget.Mode"), TEXT("0"), true },
			{ TEXT("MorphTestRenderer1"), TEXT("/Script/Engine.RendererSettings"), TEXT("r.MorphTarget.Mode"), TEXT("1"), false },
			{ TEXT("MorphTestSystem0"), TEXT("SystemSettings"), TEXT("r.MorphTarget.Mode"), TEXT("0"), true },
			{ TEXT("MorphTestConsole0"), TEXT("ConsoleVariables"), TEXT("r.MorphTarget.Mode"), TEXT("0"), true },
			{ TEXT("MorphTestUseGPUFalse"), TEXT("/Script/Engine.RendererSettings"), TEXT("bUseGPUMorphTargets"), TEXT("False"), true },
			{ TEXT("MorphTestUseGPUTrue"), TEXT("/Script/Engine.RendererSettings"), TEXT("bUseGPUMorphTargets"), TEXT("True"), false },
		};
		for (const FCase& Case : Cases)
		{
			INFO(Case.PlatformName);
			FString Previous;
			const bool bHadValue = GConfig->GetString(Case.Section, Case.Key, Previous, GEngineIni);
			GConfig->SetString(Case.Section, Case.Key, Case.Value, GEngineIni);
			ON_SCOPE_EXIT
			{
				if (bHadValue)
				{
					GConfig->SetString(Case.Section, Case.Key, *Previous, GEngineIni);
				}
				else
				{
					GConfig->RemoveKey(Case.Section, Case.Key, GEngineIni);
				}
			};
			CHECK(DoesCookTargetRequireCPUMorphTangents(FMorphPlatform(Case.PlatformName).Platform) == Case.bExpected);
		}
	}

	SECTION("A device profile of the platform, but not one of another platform")
	{
		const TCHAR* ProfileName = TEXT("MorphTestProfile");
		const TCHAR* ProfileSection = TEXT("MorphTestProfile DeviceProfile");
		const TCHAR* ProfileType = TEXT("MorphTestDevice");
		GConfig->SetArray(ProfileSection, TEXT("CVars"), { TEXT("r.MorphTarget.Mode=0") }, GDeviceProfilesIni);
		UDeviceProfileManager& Manager = UDeviceProfileManager::Get();
		UDeviceProfile* Profile = Manager.CreateProfile(ProfileName, ProfileType);
		ON_SCOPE_EXIT
		{
			if (Profile)
			{
				Manager.Profiles.Remove(Profile);
				Profile->RemoveFromRoot();
			}
			// EmptySection would write or delete the config file
			GConfig->RemoveKey(ProfileSection, TEXT("CVars"), GDeviceProfilesIni);
		};
		REQUIRE(Profile != nullptr);
		REQUIRE(Profile->DeviceType == ProfileType);

		CHECK(DoesCookTargetRequireCPUMorphTangents(FMorphPlatform(ProfileType).Platform));
		CHECK_FALSE(DoesCookTargetRequireCPUMorphTangents(FMorphPlatform(TEXT("MorphTestOtherDevice")).Platform));
	}
}

// Catches: a cook that packs morph targets for the first shader format of a platform, so its GPU morph shaders get no data.
TEST_CASE("MeshBuild::MorphTargetBuild::Morph targets are packed for the shader format that has GPU morphs", "[MeshBuild]")
{
	using UE::MorphTargetBuild::GetCookTargetMorphShaderPlatform;

	const FName MobileFormat(TEXT("PCD3D_ES31"));
	const FName DesktopFormat(TEXT("PCD3D_SM6"));
	const EShaderPlatform MobilePlatform = ShaderFormatToLegacyShaderPlatform(MobileFormat);
	const EShaderPlatform DesktopPlatform = ShaderFormatToLegacyShaderPlatform(DesktopFormat);
	REQUIRE_FALSE(FMorphTargetVertexInfoBuffers::IsPlatformShaderSupported(MobilePlatform));
	REQUIRE(FMorphTargetVertexInfoBuffers::IsPlatformShaderSupported(DesktopPlatform));

	FMorphPlatform Target(TEXT("MorphTestFormats"));
	Target.Settings.ShaderFormats = { MobileFormat, DesktopFormat };
	CHECK(GetCookTargetMorphShaderPlatform(Target.Platform) == DesktopPlatform);

	// Without one, the first format
	Target.Settings.ShaderFormats = { MobileFormat };
	CHECK(GetCookTargetMorphShaderPlatform(Target.Platform) == MobilePlatform);

	// A server targets no shader format
	Target.Settings.ShaderFormats.Reset();
	CHECK(GetCookTargetMorphShaderPlatform(Target.Platform) == GMaxRHIShaderPlatform);
}

} // namespace UE::MeshBuilder::Tests

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITOR
