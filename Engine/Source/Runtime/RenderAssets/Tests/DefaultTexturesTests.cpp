// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Misc/ConfigCacheIni.h"
#include "TestHarness.h"
#include "Textures/DefaultTextures.h"

namespace UE::RenderAssets::Tests
{

namespace
{
	using UE::Textures::EDefaultTexture;

	FConfigFile MakeDefaultTexturesConfig(const TCHAR* Contents)
	{
		FConfigFile Config;
		Config.CombineFromBuffer(Contents, TEXT("DefaultTexturesTests"));
		return Config;
	}
}

TEST_CASE("RenderAssets::DefaultTextures::KeysAreDistinct", "[RenderAssets][DefaultTextures]")
{
	TSet<FString> Keys;
	for (int32 Texture = 0; Texture < (int32)EDefaultTexture::Num; ++Texture)
	{
		const FString Key = UE::Textures::GetDefaultTextureConfigKey((EDefaultTexture)Texture);
		CHECK(!Key.IsEmpty());
		CHECK(!Keys.Contains(Key));
		Keys.Add(Key);
	}
	CHECK(!Keys.Contains(UE::Textures::GetDefaultTextureConfigKey(EDefaultTexture::BlueNoiseScalar, /*bMobile*/ true)));
}

TEST_CASE("RenderAssets::DefaultTextures::Resolve", "[RenderAssets][DefaultTextures]")
{
	SECTION("No config means no texture")
	{
		const FConfigFile Config = MakeDefaultTexturesConfig(TEXT(""));
		for (int32 Texture = 0; Texture < (int32)EDefaultTexture::Num; ++Texture)
		{
			CHECK(UE::Textures::ResolveDefaultTexturePath(Config, (EDefaultTexture)Texture).IsEmpty());
		}
	}

	SECTION("Paths come from [/Script/Engine.Engine]")
	{
		const FConfigFile Config = MakeDefaultTexturesConfig(TEXT(
			"[/Script/Engine.Engine]\n"
			"SMAAAreaTextureName=/Engine/SMAAArea.SMAAArea\n"
			"GlintTexture2Name=/Engine/Glint2.Glint2\n"));
		CHECK(UE::Textures::ResolveDefaultTexturePath(Config, EDefaultTexture::SMAAArea) == TEXT("/Engine/SMAAArea.SMAAArea"));
		CHECK(UE::Textures::ResolveDefaultTexturePath(Config, EDefaultTexture::Glint2) == TEXT("/Engine/Glint2.Glint2"));
		CHECK(UE::Textures::ResolveDefaultTexturePath(Config, EDefaultTexture::SMAASearch).IsEmpty());
	}

	SECTION("Values are read as UEngine's config paths are")
	{
		// The path ends at the first space, so a comment after it is ignored; "None" means no texture.
		const FConfigFile Config = MakeDefaultTexturesConfig(TEXT(
			"[/Script/Engine.Engine]\n"
			"DefaultBloomKernelTextureName=/Game/Bloom/T_Kernel.T_Kernel; not used on this project\n"
			"DefaultFilmGrainTextureName=None\n"));
		CHECK(UE::Textures::ResolveDefaultTexturePath(Config, EDefaultTexture::DefaultBloomKernel) == TEXT("/Game/Bloom/T_Kernel.T_Kernel"));
		CHECK(UE::Textures::ResolveDefaultTexturePath(Config, EDefaultTexture::DefaultFilmGrain).IsEmpty());
	}

	SECTION("The mobile shading path reads its own blue noise key")
	{
		const FConfigFile Config = MakeDefaultTexturesConfig(TEXT(
			"[/Script/Engine.Engine]\n"
			"BlueNoiseScalarTextureName=/Engine/BlueNoise64.BlueNoise64\n"
			"BlueNoiseScalarMobileTextureName=/Engine/BlueNoise8.BlueNoise8\n"
			"SMAAAreaTextureName=/Engine/SMAAArea.SMAAArea\n"));
		CHECK(UE::Textures::ResolveDefaultTexturePath(Config, EDefaultTexture::BlueNoiseScalar) == TEXT("/Engine/BlueNoise64.BlueNoise64"));
		CHECK(UE::Textures::ResolveDefaultTexturePath(Config, EDefaultTexture::BlueNoiseScalar, /*bMobile*/ true) == TEXT("/Engine/BlueNoise8.BlueNoise8"));
		CHECK(UE::Textures::ResolveDefaultTexturePath(Config, EDefaultTexture::SMAAArea, /*bMobile*/ true) == TEXT("/Engine/SMAAArea.SMAAArea"));
	}
}

}

#endif // WITH_LOW_LEVEL_TESTS
