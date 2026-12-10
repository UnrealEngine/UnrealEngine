// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Textures/DefaultTextures.h"

#include "Engine/Texture.h"
#include "HAL/PlatformProperties.h"
#include "Misc/ConfigCacheIni.h"
#include "RHIGlobals.h"
#include "UObject/GCObject.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/SoftObjectPath.h"

namespace UE::Textures
{

namespace
{
	constexpr int32 NumDefaultTextures = (int32)EDefaultTexture::Num;

	struct FConfigKey
	{
		EDefaultTexture Texture;
		const TCHAR* Key;
	};

	constexpr FConfigKey ConfigKeys[] =
	{
		{ EDefaultTexture::BlueNoiseScalar,       TEXT("BlueNoiseScalarTextureName") },
		{ EDefaultTexture::BlueNoiseVec2,         TEXT("BlueNoiseVec2TextureName") },
		{ EDefaultTexture::DefaultBokeh,          TEXT("DefaultBokehTextureName") },
		{ EDefaultTexture::DefaultBloomKernel,    TEXT("DefaultBloomKernelTextureName") },
		{ EDefaultTexture::DefaultFilmGrain,      TEXT("DefaultFilmGrainTextureName") },
		{ EDefaultTexture::LightMapDensity,       TEXT("LightMapDensityTextureName") },
		{ EDefaultTexture::PreIntegratedSkinBRDF, TEXT("PreIntegratedSkinBRDFTextureName") },
		{ EDefaultTexture::GGXLTCAmp,             TEXT("GGXLTCAmpTextureName") },
		{ EDefaultTexture::GGXLTCMat,             TEXT("GGXLTCMatTextureName") },
		{ EDefaultTexture::SheenLTC,              TEXT("SheenLTCTextureName") },
		{ EDefaultTexture::GGXReflectionEnergy,   TEXT("GGXReflectionEnergyTextureName") },
		{ EDefaultTexture::GGXTransmissionEnergy, TEXT("GGXTransmissionEnergyTextureName") },
		{ EDefaultTexture::GGXMaxSpecEnergy,      TEXT("GGXMaxSpecEnergyTextureName") },
		{ EDefaultTexture::SheenEnergy,           TEXT("SheenEnergyTextureName") },
		{ EDefaultTexture::SheenLegacyEnergy,     TEXT("SheenLegacyEnergyTextureName") },
		{ EDefaultTexture::DiffuseEnergy,         TEXT("DiffuseEnergyTextureName") },
		{ EDefaultTexture::Glint,                 TEXT("GlintTextureName") },
		{ EDefaultTexture::Glint2,                TEXT("GlintTexture2Name") },
		{ EDefaultTexture::HairDualScattering,    TEXT("HairDualScatteringTextureName") },
		{ EDefaultTexture::HairDirectionalAlbedo, TEXT("HairDirectionalAlbedoTextureName") },
		{ EDefaultTexture::HairCoverage,          TEXT("HairCoverageTextureName") },
		{ EDefaultTexture::SimpleVolume,          TEXT("SimpleVolumeTextureName") },
		{ EDefaultTexture::SimpleVolumeEnv,       TEXT("SimpleVolumeEnvTextureName") },
		{ EDefaultTexture::SMAAArea,              TEXT("SMAAAreaTextureName") },
		{ EDefaultTexture::SMAASearch,            TEXT("SMAASearchTextureName") },
	};
	static_assert(UE_ARRAY_COUNT(ConfigKeys) == NumDefaultTextures, "One config key per default texture");

	constexpr bool AreConfigKeysInEnumOrder()
	{
		for (int32 Index = 0; Index < NumDefaultTextures; ++Index)
		{
			if (ConfigKeys[Index].Texture != (EDefaultTexture)Index)
			{
				return false;
			}
		}
		return true;
	}
	static_assert(AreConfigKeysInEnumOrder(), "ConfigKeys must list the textures in EDefaultTexture order");

	// Written on the game thread when a texture first loads and cleared on the render thread on release, read from any
	// thread, as UEngine's members were.
	TObjectPtr<UTexture> Textures[NumDefaultTextures];
	bool bLoadAttempted[NumDefaultTextures] = {};

	class FDefaultTextureReferences : public FGCObject
	{
	public:
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			for (TObjectPtr<UTexture>& Texture : Textures)
			{
				Collector.AddReferencedObject(Texture);
			}
		}

		virtual FString GetReferencerName() const override
		{
			return TEXT("UE::Textures::FDefaultTextureReferences");
		}
	};
}

const TCHAR* GetDefaultTextureConfigKey(EDefaultTexture Texture, bool bMobile)
{
	check((int32)Texture < NumDefaultTextures);
	return bMobile && Texture == EDefaultTexture::BlueNoiseScalar ? TEXT("BlueNoiseScalarMobileTextureName") : ConfigKeys[(int32)Texture].Key;
}

FString ResolveDefaultTexturePath(const FConfigFile& EngineConfig, EDefaultTexture Texture, bool bMobile)
{
	const TCHAR* Key = GetDefaultTextureConfigKey(Texture, bMobile);
	FString Value;
	EngineConfig.GetString(TEXT("/Script/Engine.Engine"), Key, Value);

	// Parsed as UEngine's config FSoftObjectPath properties are: the path ends at the first space (so a trailing comment is
	// ignored), "None" means no texture, and the import registers the path so the cook includes it.
	FSoftObjectPath Path;
	const TCHAR* Buffer = *Value;
	if (Value.IsEmpty() || !Path.ImportTextItem(Buffer, PPF_None, nullptr, nullptr))
	{
		return FString();
	}
	return Path.ToString();
}

#if WITH_EDITOR
void RegisterDefaultTexturePathsForCook()
{
	if (const FConfigFile* EngineConfig = GConfig ? GConfig->FindConfigFile(GEngineIni) : nullptr)
	{
		for (int32 Index = 0; Index < NumDefaultTextures; ++Index)
		{
			ResolveDefaultTexturePath(*EngineConfig, (EDefaultTexture)Index, /*bMobile*/ false);
		}
		ResolveDefaultTexturePath(*EngineConfig, EDefaultTexture::BlueNoiseScalar, /*bMobile*/ true);
	}
}
#endif

UTexture* LoadDefaultTexture(EDefaultTexture Texture)
{
	check(IsInGameThread());
	const int32 Index = (int32)Texture;
	if (!bLoadAttempted[Index])
	{
		bLoadAttempted[Index] = true;

		const FConfigFile* EngineConfig = GConfig ? GConfig->FindConfigFile(GEngineIni) : nullptr;
		// The mobile shading path, the rule GetFeatureLevelShadingPath uses; that helper is in RenderScene, above this module.
		const bool bMobile = GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5;
		const FSoftObjectPath Path(EngineConfig ? ResolveDefaultTexturePath(*EngineConfig, Texture, bMobile) : FString());
		if (Path.IsValid())
		{
			static FDefaultTextureReferences References;
			Textures[Index] = Cast<UTexture>(Path.TryLoad());
			// Root set objects are not put in GC clusters, which these always-referenced textures would keep alive.
			if (FPlatformProperties::RequiresCookedData() && Textures[Index])
			{
				Textures[Index]->AddToRoot();
			}
		}
	}
	return Textures[Index];
}

UTexture* GetDefaultTexture(EDefaultTexture Texture)
{
	check((int32)Texture < NumDefaultTextures);
	return Textures[(int32)Texture];
}

void ReleaseDefaultTexture(EDefaultTexture Texture)
{
	check((int32)Texture < NumDefaultTextures);
	if (UTexture* Released = Textures[(int32)Texture])
	{
		Released->RemoveFromRoot();
		Textures[(int32)Texture] = nullptr;
	}
}

}
