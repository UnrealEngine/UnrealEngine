// Copyright Epic Games, Inc. All Rights Reserved.

// Texture source data and the derived data keys built from it, in a process without Engine.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "Engine/TextureSourceBlock.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Interfaces/ITextureFormat.h"
#include "RenderCooker/TextureBuildData.h"
#include "RenderCooker/TextureCookHost.h"
#include "RenderCookerTestShaders.h"
#include "RenderCookerTestTexture.h"
#include "Serialization/CompactBinary.h"
#include "TestHarness.h"
#include "TextureCompressorModule.h"
#include "TextureDerivedDataBuildUtils.h"
#include "TextureDerivedDataTask.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Package.h"

namespace UE::Cook::Tests
{

static TArray<uint8> MakeTestPixels(int32 NumBytes, uint8 Seed)
{
	TArray<uint8> Pixels;
	Pixels.SetNumUninitialized(NumBytes);
	for (int32 Index = 0; Index < NumBytes; ++Index)
	{
		Pixels[Index] = uint8(Index * 31 + Seed);
	}
	return Pixels;
}

static URenderCookerTestTexture* MakeTestTexture(uint8 Seed = 0)
{
	URenderCookerTestTexture* Texture = NewObject<URenderCookerTestTexture>(GetTransientPackage());
	Texture->GetPartial<FTextureBuildData>().Source.Init(8, 4, 1, 1, TSF_BGRA8, MakeTestPixels(8 * 4 * 4, Seed).GetData());
	return Texture;
}

static FTextureBuildSettings MakeTestBuildSettings()
{
	FTextureBuildSettings Settings;
	Settings.TextureFormatName = "BGRA8";
	return Settings;
}

static FString GetTestKey(const UTexture& Texture, const FTextureBuildSettings& Settings)
{
	FString Key;
	GetTextureDerivedDataKeySuffix(Texture, &Settings, Key);
	return Key;
}

TEST_CASE("RenderCooker::TextureSource::Init keeps the layout and the pixels", "[RenderCooker]")
{
	const TArray<uint8> Pixels = MakeTestPixels(8 * 4 * 4, 1);
	FTextureSource& Source = NewObject<URenderCookerTestTexture>(GetTransientPackage())->GetPartial<FTextureBuildData>().Source;
	CHECK_FALSE(Source.IsValid());
	Source.Init(8, 4, 1, 1, TSF_BGRA8, Pixels.GetData());

	REQUIRE(Source.IsValid());
	CHECK(Source.GetSizeX() == 8);
	CHECK(Source.GetSizeY() == 4);
	CHECK(Source.GetNumSlices() == 1);
	CHECK(Source.GetNumMips() == 1);
	CHECK(Source.GetNumLayers() == 1);
	CHECK(Source.GetNumBlocks() == 1);
	CHECK(Source.GetFormat() == TSF_BGRA8);
	CHECK(Source.CalcMipSize(0) == Pixels.Num());

	TArray64<uint8> Mip;
	REQUIRE(Source.GetMipData(Mip, 0, 0, 0));
	REQUIRE(Mip.Num() == Pixels.Num());
	CHECK(FMemory::Memcmp(Mip.GetData(), Pixels.GetData(), Pixels.Num()) == 0);
}

TEST_CASE("RenderCooker::TextureSource::Layers and blocks keep their own formats and sizes", "[RenderCooker]")
{
	const ETextureSourceFormat Formats[] = { TSF_G8, TSF_BGRA8 };

	FTextureSource& Layered = NewObject<URenderCookerTestTexture>(GetTransientPackage())->GetPartial<FTextureBuildData>().Source;
	Layered.InitLayered(8, 4, 1, 2, 1, Formats);
	REQUIRE(Layered.IsValid());
	CHECK(Layered.GetNumLayers() == 2);
	CHECK(Layered.GetFormat(0) == TSF_G8);
	CHECK(Layered.GetFormat(1) == TSF_BGRA8);
	CHECK(Layered.CalcMipSize(0, 0, 0) == 8 * 4);
	CHECK(Layered.CalcMipSize(0, 1, 0) == 8 * 4 * 4);

	FTextureSourceBlock Blocks[2];
	Blocks[0].SizeX = 8;
	Blocks[0].SizeY = 8;
	Blocks[1].BlockX = 1;
	Blocks[1].SizeX = 4;
	Blocks[1].SizeY = 4;
	Blocks[0].NumSlices = Blocks[1].NumSlices = 1;
	Blocks[0].NumMips = Blocks[1].NumMips = 1;
	const TArray<uint8> Pixels = MakeTestPixels(8 * 8 * 4, 2);
	const uint8* PixelsPerBlock[] = { Pixels.GetData(), Pixels.GetData() };

	FTextureSource& Blocked = NewObject<URenderCookerTestTexture>(GetTransientPackage())->GetPartial<FTextureBuildData>().Source;
	Blocked.InitBlocked(&Formats[1], Blocks, 1, 2, PixelsPerBlock);
	REQUIRE(Blocked.IsValid());
	CHECK(Blocked.GetNumBlocks() == 2);
	CHECK(Blocked.CalcMipSize(0, 0, 0) == 8 * 8 * 4);
	CHECK(Blocked.CalcMipSize(1, 0, 0) == 4 * 4 * 4);
}

TEST_CASE("RenderCooker::TextureSource::The id is a hash of the content", "[RenderCooker]")
{
	const FTextureSource& Source = MakeTestTexture(1)->GetPartial<FTextureBuildData>().Source;
	CHECK(Source.GetId().IsValid());
	CHECK(Source.GetId() == MakeTestTexture(1)->GetPartial<FTextureBuildData>().Source.GetId());
	CHECK(Source.GetId() != MakeTestTexture(2)->GetPartial<FTextureBuildData>().Source.GetId());

	FTextureSource& OtherSize = NewObject<URenderCookerTestTexture>(GetTransientPackage())->GetPartial<FTextureBuildData>().Source;
	OtherSize.Init(4, 8, 1, 1, TSF_BGRA8, MakeTestPixels(8 * 4 * 4, 1).GetData());
	CHECK(Source.GetId() != OtherSize.GetId());
}

TEST_CASE("RenderCooker::TextureDerivedData::The key follows the source and the build settings", "[RenderCooker]")
{
	REQUIRE(GetTargetPlatformManager()->FindTextureFormat("BGRA8"));

	const URenderCookerTestTexture* Texture = MakeTestTexture(1);
	const FTextureBuildSettings Settings = MakeTestBuildSettings();
	const FString Key = GetTestKey(*Texture, Settings);
	CHECK(Key.Contains(Texture->GetPartial<FTextureBuildData>().Source.GetIdString()));

	SECTION("Equal inputs give the same key")
	{
		CHECK(Key == GetTestKey(*Texture, Settings));
		CHECK(Key == GetTestKey(*MakeTestTexture(1), MakeTestBuildSettings()));
	}

	SECTION("Other pixels give another key")
	{
		CHECK(Key != GetTestKey(*MakeTestTexture(2), Settings));
	}

	SECTION("Another build setting gives another key")
	{
		FTextureBuildSettings Other = Settings;
		Other.bSRGB = !Other.bSRGB;
		CHECK(Key != GetTestKey(*Texture, Other));
	}

	SECTION("Another composite texture gives another key")
	{
		URenderCookerTestTexture* WithComposite = MakeTestTexture(1);
		FTextureBuildData& Build = WithComposite->GetPartial<FTextureBuildData>();
		Build.SetCompositeTexture(MakeTestTexture(2));
		Build.CompositeTextureMode = CTM_NormalRoughnessToAlpha;
		const FString CompositeKey = GetTestKey(*WithComposite, Settings);
		CHECK(Key != CompositeKey);

		Build.SetCompositeTexture(MakeTestTexture(3));
		CHECK(CompositeKey != GetTestKey(*WithComposite, Settings));

		Build.CompositeTextureMode = CTM_Disabled;
		CHECK(Key == GetTestKey(*WithComposite, Settings));
	}
}

TEST_CASE("RenderCooker::TextureDerivedData::The build definition follows the texture and the build settings", "[RenderCooker]")
{
	URenderCookerTestTexture* Texture = MakeTestTexture(1);
	const FTextureBuildSettings Settings = MakeTestBuildSettings();
	const FCbObject Definition = SaveTextureBuildSettings(*Texture, Settings, 0, false);
	REQUIRE(Definition);
	CHECK(Definition.GetHash() == SaveTextureBuildSettings(*MakeTestTexture(1), MakeTestBuildSettings(), 0, false).GetHash());

	FTextureBuildSettings Other = Settings;
	Other.bSRGB = !Other.bSRGB;
	CHECK(Definition.GetHash() != SaveTextureBuildSettings(*Texture, Other, 0, false).GetHash());

	Texture->GetPartial<FTextureBuildData>().CompressionCacheId = FGuid(1, 2, 3, 4);
	CHECK(Definition.GetHash() != SaveTextureBuildSettings(*Texture, Settings, 0, false).GetHash());
}

TEST_CASE("RenderCooker::TextureCookHost::A process without a host cooks textures as not streamable", "[RenderCooker]")
{
	ITextureCookHost& Host = GetTextureCookHost();
	CHECK_FALSE(Host.SupportsStreaming(ETextureClass::TwoD));
	CHECK_FALSE(Host.IsStreamable(*MakeTestTexture(), *GetTestTargetPlatform()));
	CHECK(Host.GetThreadPool());
}

TEST_CASE("RenderCooker::Texture::Types saved under Engine redirect to the modules they moved to", "[RenderCooker]")
{
	struct FMovedType
	{
		ECoreRedirectFlags Type;
		const TCHAR* Name;
		const TCHAR* Package;
	};
	const FMovedType MovedTypes[] =
	{
		{ ECoreRedirectFlags::Type_Class, TEXT("Texture"), TEXT("/Script/EngineCore") },
		{ ECoreRedirectFlags::Type_Class, TEXT("TextureLODSettings"), TEXT("/Script/EngineCore") },
		{ ECoreRedirectFlags::Type_Struct, TEXT("TexturePlatformData"), TEXT("/Script/EngineCore") },
		{ ECoreRedirectFlags::Type_Struct, TEXT("TextureSourceBlock"), TEXT("/Script/EngineCore") },
		{ ECoreRedirectFlags::Type_Struct, TEXT("TextureSourceColorSettings"), TEXT("/Script/EngineCore") },
		{ ECoreRedirectFlags::Type_Struct, TEXT("TextureSource"), TEXT("/Script/RenderCooker") },
		{ ECoreRedirectFlags::Type_Struct, TEXT("TextureSourceLayerColorInfo"), TEXT("/Script/RenderCooker") },
		{ ECoreRedirectFlags::Type_Struct, TEXT("TextureFormatSettings"), TEXT("/Script/RenderCooker") },
		{ ECoreRedirectFlags::Type_Class, TEXT("TextureEncodingProjectSettings"), TEXT("/Script/RenderCooker") },
		{ ECoreRedirectFlags::Type_Enum, TEXT("ETextureEncodeEffort"), TEXT("/Script/RenderCooker") },
	};

	for (const FMovedType& Moved : MovedTypes)
	{
		INFO(Moved.Name);
		const FCoreRedirectObjectName NewName = FCoreRedirects::GetRedirectedName(Moved.Type, FCoreRedirectObjectName(FName(Moved.Name), NAME_None, "/Script/Engine"));
		CHECK(NewName.PackageName == FName(Moved.Package));
		CHECK(NewName.ObjectName == FName(Moved.Name));
		CHECK(FindObject<UField>(FindPackage(nullptr, Moved.Package), Moved.Name));
	}
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
