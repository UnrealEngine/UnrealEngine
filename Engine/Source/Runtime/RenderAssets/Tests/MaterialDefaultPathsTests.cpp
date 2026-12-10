// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Materials/MaterialDefaultPaths.h"
#include "Misc/ConfigCacheIni.h"
#include "TestHarness.h"

namespace UE::RenderAssets::Tests
{

namespace
{
	FConfigFile MakeConfig(const TCHAR* Contents)
	{
		FConfigFile Config;
		Config.CombineFromBuffer(Contents, TEXT("MaterialDefaultPathsTests"));
		return Config;
	}
}

TEST_CASE("RenderAssets::MaterialDefaultPaths::NoConfig", "[RenderAssets][MaterialDefaultPaths]")
{
	const FConfigFile Config = MakeConfig(TEXT(""));

	for (int32 Domain = 0; Domain < MD_MAX; ++Domain)
	{
		CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, (EMaterialDomain)Domain).IsEmpty());
	}
}

TEST_CASE("RenderAssets::MaterialDefaultPaths::NewSection", "[RenderAssets][MaterialDefaultPaths]")
{
	const FConfigFile Config = MakeConfig(TEXT(
		"[/Script/RenderAssets.MaterialInterface]\n"
		"DefaultMaterialName=/Game/Surface.Surface\n"
		"DefaultDeferredDecalMaterialName=/Game/Decal.Decal\n"
		"DefaultLightFunctionMaterialName=/Game/Light.Light\n"
		"DefaultPostProcessMaterialName=/Game/Post.Post\n"));

	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_Surface) == TEXT("/Game/Surface.Surface"));
	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_DeferredDecal) == TEXT("/Game/Decal.Decal"));
	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_LightFunction) == TEXT("/Game/Light.Light"));
	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_PostProcess) == TEXT("/Game/Post.Post"));

	SECTION("Domains without a key of their own use the surface key")
	{
		CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_Volume) == TEXT("/Game/Surface.Surface"));
		CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_UI) == TEXT("/Game/Surface.Surface"));
		CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_RuntimeVirtualTexture) == TEXT("/Game/Surface.Surface"));
	}
}

TEST_CASE("RenderAssets::MaterialDefaultPaths::LegacyFallback", "[RenderAssets][MaterialDefaultPaths]")
{
	const FConfigFile Config = MakeConfig(TEXT(
		"[/Script/Engine.Engine]\n"
		"DefaultMaterialName=/Engine/Legacy.Legacy\n"
		"DefaultDeferredDecalMaterialName=/Engine/LegacyDecal.LegacyDecal\n"));

	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_Surface) == TEXT("/Engine/Legacy.Legacy"));
	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_DeferredDecal) == TEXT("/Engine/LegacyDecal.LegacyDecal"));

	SECTION("A domain with a key of its own and no value in either section has no default, never the surface one")
	{
		CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_PostProcess).IsEmpty());
		CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_LightFunction).IsEmpty());
	}

	SECTION("The new section wins per key, the legacy section fills the rest")
	{
		const FConfigFile Mixed = MakeConfig(TEXT(
			"[/Script/Engine.Engine]\n"
			"DefaultMaterialName=/Engine/Legacy.Legacy\n"
			"DefaultDeferredDecalMaterialName=/Engine/LegacyDecal.LegacyDecal\n"
			"[/Script/RenderAssets.MaterialInterface]\n"
			"DefaultMaterialName=/Game/Surface.Surface\n"));

		CHECK(UE::Materials::ResolveDefaultMaterialPath(Mixed, MD_Surface) == TEXT("/Game/Surface.Surface"));
		CHECK(UE::Materials::ResolveDefaultMaterialPath(Mixed, MD_DeferredDecal) == TEXT("/Engine/LegacyDecal.LegacyDecal"));
	}
}

TEST_CASE("RenderAssets::MaterialDefaultPaths::EmptyValueMeansNone", "[RenderAssets][MaterialDefaultPaths]")
{
	// A game that inherits the engine's legacy defaults (all four keys, as BaseEngine.ini has them) and wants none
	// says so with an empty surface key in the new section. That clears every domain.
	const FConfigFile Config = MakeConfig(TEXT(
		"[/Script/Engine.Engine]\n"
		"DefaultMaterialName=/Engine/Legacy.Legacy\n"
		"DefaultDeferredDecalMaterialName=/Engine/LegacyDecal.LegacyDecal\n"
		"DefaultLightFunctionMaterialName=/Engine/LegacyLight.LegacyLight\n"
		"DefaultPostProcessMaterialName=/Engine/LegacyPost.LegacyPost\n"
		"[/Script/RenderAssets.MaterialInterface]\n"
		"DefaultMaterialName=\n"));

	for (int32 Domain = 0; Domain < MD_MAX; ++Domain)
	{
		CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, (EMaterialDomain)Domain).IsEmpty());
	}
}

TEST_CASE("RenderAssets::MaterialDefaultPaths::DomainKeysNeedSurface", "[RenderAssets][MaterialDefaultPaths]")
{
	// Without a surface default there is no default material, even when other domains name one.
	const FConfigFile Config = MakeConfig(TEXT(
		"[/Script/RenderAssets.MaterialInterface]\n"
		"DefaultDeferredDecalMaterialName=/Game/Decal.Decal\n"
		"DefaultPostProcessMaterialName=/Game/Post.Post\n"));

	for (int32 Domain = 0; Domain < MD_MAX; ++Domain)
	{
		CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, (EMaterialDomain)Domain).IsEmpty());
	}
}

TEST_CASE("RenderAssets::MaterialDefaultPaths::EmptyDomainKeyMeansNoneForThatDomain", "[RenderAssets][MaterialDefaultPaths]")
{
	// An empty domain key in the new section turns that domain off, even over a legacy value, and never borrows the
	// surface material: a surface material has no light function, decal or post process shaders.
	const FConfigFile Config = MakeConfig(TEXT(
		"[/Script/Engine.Engine]\n"
		"DefaultDeferredDecalMaterialName=/Engine/LegacyDecal.LegacyDecal\n"
		"[/Script/RenderAssets.MaterialInterface]\n"
		"DefaultMaterialName=/Game/Surface.Surface\n"
		"DefaultDeferredDecalMaterialName=\n"
		"DefaultLightFunctionMaterialName=\n"));

	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_DeferredDecal).IsEmpty());
	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_LightFunction).IsEmpty());
	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_PostProcess).IsEmpty());
	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_Surface) == TEXT("/Game/Surface.Surface"));
	CHECK(UE::Materials::ResolveDefaultMaterialPath(Config, MD_UI) == TEXT("/Game/Surface.Surface"));
}

}

#endif // WITH_LOW_LEVEL_TESTS
