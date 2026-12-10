// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DataDrivenShaderPlatformInfo.h"
#include "Misc/AutomationTest.h"
#include "Misc/StringBuilder.h"
#include "RenderUtils.h"
#include "Serialization/ShaderKeyGenerator.h"
#include "ShaderPlatformCaps.h"

namespace UE::ShaderPlatformCapsTests
{
	// The legacy shader defines, as GlobalBeginCompileShader sets them (desktop FORWARD_SHADING taken as IsForwardShadingEnabled).
	struct FLegacyDefines
	{
		bool bShadingPathDeferred = false;
		bool bShadingPathMobile = false;
		bool bMobileDeferredShading = false;
		bool bForwardShading = false;
		bool bAllowFramebufferFetch = false;
	};

	static FLegacyDefines GetLegacyDefines(EShaderPlatform Platform)
	{
		FLegacyDefines Defines;
		// FSceneInterface::GetShadingPath of the max feature level.
		Defines.bShadingPathDeferred = GetMaxSupportedFeatureLevel(Platform) >= ERHIFeatureLevel::SM5;
		Defines.bShadingPathMobile = !Defines.bShadingPathDeferred;
		Defines.bMobileDeferredShading = Defines.bShadingPathMobile && IsMobileDeferredShadingEnabled(Platform);
		Defines.bForwardShading = Defines.bShadingPathMobile ? !IsMobileDeferredShadingEnabled(Platform) : IsForwardShadingEnabled(Platform);
		Defines.bAllowFramebufferFetch = Defines.bShadingPathMobile && MobileAllowFramebufferFetch(Platform);
		return Defines;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShaderPlatformCapsMatchLegacyHelpersTest,
	"System.RenderCore.ShaderPlatformCaps.MatchLegacyHelpers",
	// Editor only: the platform loops read other platforms' cached ini values, which client builds may disallow.
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Compares each field with the helper it mirrors, and bSurfaceNormalSampleable with the Platform.ush fallback expression, on all valid shader platforms.
bool FShaderPlatformCapsMatchLegacyHelpersTest::RunTest(const FString& Parameters)
{
	using namespace UE::ShaderPlatformCapsTests;

	int32 NumPlatforms = 0;
	int32 NumMismatches = 0;

	for (int32 PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
	{
		const EShaderPlatform Platform = EShaderPlatform(PlatformIndex);
		if (!FDataDrivenShaderPlatformInfo::IsValid(Platform))
		{
			continue;
		}
		++NumPlatforms;

		const FShaderPlatformCaps Caps = GetShaderPlatformCaps(Platform);
		const FString PlatformName = FDataDrivenShaderPlatformInfo::GetName(Platform).ToString();

		auto CheckField = [this, &PlatformName, &NumMismatches](const TCHAR* FieldName, bool bCapsValue, bool bLegacyValue)
		{
			if (bCapsValue != bLegacyValue)
			{
				AddError(FString::Printf(TEXT("%s: FShaderPlatformCaps::%s is %d, legacy helper returns %d"), *PlatformName, FieldName, int32(bCapsValue), int32(bLegacyValue)));
				++NumMismatches;
			}
		};

		CheckField(TEXT("bMobileRenderer"), Caps.bMobileRenderer, IsMobilePlatform(Platform));
		CheckField(TEXT("bMobileDeferredShading"), Caps.bMobileDeferredShading, IsMobilePlatform(Platform) && IsMobileDeferredShadingEnabled(Platform));
		CheckField(TEXT("bMobileGBufferCustomData"), Caps.bMobileGBufferCustomData, IsMobilePlatform(Platform) && MobileUsesGBufferCustomData(Platform));
		CheckField(TEXT("bTileLocalAccess"), Caps.bTileLocalAccess, RHISupportsTileLocalAccess(Platform));

		const FLegacyDefines Legacy = GetLegacyDefines(Platform);
		const bool bLegacyNotSampleable = Legacy.bForwardShading || (Legacy.bShadingPathMobile && (!Legacy.bMobileDeferredShading || Legacy.bAllowFramebufferFetch));
		CheckField(TEXT("bSurfaceNormalSampleable"), Caps.bSurfaceNormalSampleable, !bLegacyNotSampleable);

		if (!(Caps == GetShaderPlatformCaps(Platform)))
		{
			AddError(FString::Printf(TEXT("%s: two GetShaderPlatformCaps() calls returned different values"), *PlatformName));
			++NumMismatches;
		}
	}

	AddInfo(FString::Printf(TEXT("Checked %d valid shader platforms, %d mismatches."), NumPlatforms, NumMismatches));
	return NumMismatches == 0 && TestTrue(TEXT("At least one valid shader platform"), NumPlatforms > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShaderPlatformCapsDefinesMatchFallbacksTest,
	"System.RenderCore.ShaderPlatformCaps.DefinesMatchFallbacks",
	// Editor only: the platform loops read other platforms' cached ini values, which client builds may disallow.
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Each define SetDefines emits must equal its Platform.ush fallback (evaluated with the legacy defines), so setting it doesn't change compiled output.
bool FShaderPlatformCapsDefinesMatchFallbacksTest::RunTest(const FString& Parameters)
{
	using namespace UE::ShaderPlatformCapsTests;

	int32 NumPlatforms = 0;
	int32 NumMismatches = 0;

	for (int32 PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
	{
		const EShaderPlatform Platform = EShaderPlatform(PlatformIndex);
		if (!FDataDrivenShaderPlatformInfo::IsValid(Platform))
		{
			continue;
		}
		++NumPlatforms;

		const FShaderPlatformCaps Caps = GetShaderPlatformCaps(Platform);
		const FString PlatformName = FDataDrivenShaderPlatformInfo::GetName(Platform).ToString();
		const FLegacyDefines Legacy = GetLegacyDefines(Platform);

		TMap<FString, bool> Fallbacks;
		Fallbacks.Add(TEXT("PLATFORM_CAPS_SURFACE_NORMAL_SAMPLEABLE"), !(Legacy.bForwardShading || (Legacy.bShadingPathMobile && (!Legacy.bMobileDeferredShading || Legacy.bAllowFramebufferFetch))));
		Fallbacks.Add(TEXT("PLATFORM_CAPS_REDUCED_INTERPOLATORS"), Legacy.bShadingPathMobile);
		Fallbacks.Add(TEXT("SURFACE_GBUFFER_LAYOUT_DESKTOP"), Legacy.bShadingPathDeferred);
		Fallbacks.Add(TEXT("SURFACE_GBUFFER_LAYOUT_MOBILE"), Legacy.bShadingPathMobile);

		const TArray<FShaderPlatformCaps::FDefine, TInlineAllocator<4>> Defines = Caps.GetDefines();
		for (const FShaderPlatformCaps::FDefine& Define : Defines)
		{
			const bool* bFallback = Fallbacks.Find(Define.Name);
			if (!bFallback)
			{
				AddError(FString::Printf(TEXT("%s: %s has no Platform.ush fallback in this test"), *PlatformName, Define.Name));
				++NumMismatches;
			}
			else if (*bFallback != Define.bValue)
			{
				AddError(FString::Printf(TEXT("%s: %s is %d, the Platform.ush fallback is %d"), *PlatformName, Define.Name, int32(Define.bValue), int32(*bFallback)));
				++NumMismatches;
			}
		}
		if (Defines.Num() != Fallbacks.Num())
		{
			AddError(FString::Printf(TEXT("%s: %d defines emitted, %d expected"), *PlatformName, Defines.Num(), Fallbacks.Num()));
			++NumMismatches;
		}
	}

	AddInfo(FString::Printf(TEXT("Checked %d valid shader platforms, %d mismatches."), NumPlatforms, NumMismatches));
	return NumMismatches == 0 && TestTrue(TEXT("At least one valid shader platform"), NumPlatforms > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShaderPlatformCapsKeyCoversFieldsTest,
	"System.RenderCore.ShaderPlatformCaps.KeyCoversFields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// Flipping any field must change the key text, so a project setting that changes a define also re-keys the shader maps.
bool FShaderPlatformCapsKeyCoversFieldsTest::RunTest(const FString& Parameters)
{
	auto KeyOf = [](const FShaderPlatformCaps& Caps)
	{
		TUtf8StringBuilder<256> KeyString;
		FShaderKeyGenerator KeyGen(KeyString);
		Caps.AppendKey(KeyGen);
		return FString(KeyString.ToView());
	};

	bool FShaderPlatformCaps::* const Fields[] =
	{
		&FShaderPlatformCaps::bMobileRenderer,
		&FShaderPlatformCaps::bMobileDeferredShading,
		&FShaderPlatformCaps::bMobileGBufferCustomData,
		&FShaderPlatformCaps::bTileLocalAccess,
		&FShaderPlatformCaps::bSurfaceNormalSampleable,
	};
	static_assert(sizeof(FShaderPlatformCaps) == UE_ARRAY_COUNT(Fields) * sizeof(bool), "Add new fields to AppendKey and to this test");

	const FString DefaultKey = KeyOf(FShaderPlatformCaps());
	TSet<FString> Keys = { DefaultKey };
	for (bool FShaderPlatformCaps::* Field : Fields)
	{
		FShaderPlatformCaps Caps;
		Caps.*Field = true;
		Keys.Add(KeyOf(Caps));
	}
	return TestEqual(TEXT("Distinct keys for the default and each single-field caps"), Keys.Num(), int32(UE_ARRAY_COUNT(Fields)) + 1);
}

#endif // WITH_DEV_AUTOMATION_TESTS
