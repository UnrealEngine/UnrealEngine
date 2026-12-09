// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDAssetOptions.h"

#include "AnalyticsEventAttribute.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInterface.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(USDAssetOptions)

void UsdUtils::AddAnalyticsAttributes(const FUsdMaterialBakingOptions& Options, TArray<FAnalyticsEventAttribute>& InOutAttributes)
{
	FString BakedPropertiesString;
	{
		const UEnum* PropertyEnum = StaticEnum<EMaterialProperty>();
		for (const FPropertyEntry& PropertyEntry : Options.Properties)
		{
			FString PropertyString = PropertyEnum->GetNameByValue(PropertyEntry.Property).ToString();
			PropertyString.RemoveFromStart(TEXT("MP_"));
			BakedPropertiesString += PropertyString + TEXT(", ");
		}

		BakedPropertiesString.RemoveFromEnd(TEXT(", "));
	}

	InOutAttributes.Emplace(TEXT("BakedProperties"), BakedPropertiesString);
	InOutAttributes.Emplace(TEXT("AutomaticTextureSize"), Options.bAutomaticTextureSize);
	InOutAttributes.Emplace(TEXT("MinAutomaticTextureSize"), Options.MinAutomaticTextureSize.ToString());
	InOutAttributes.Emplace(TEXT("MaxAutomaticTextureSize"), Options.MaxAutomaticTextureSize.ToString());
	InOutAttributes.Emplace(TEXT("DefaultTextureSize"), Options.DefaultTextureSize.ToString());
	InOutAttributes.Emplace(TEXT("ConstantColorAsSingleValue"), Options.bConstantColorAsSingleValue);
}

void UsdUtils::AddAnalyticsAttributes(const FUsdMeshAssetOptions& Options, TArray<FAnalyticsEventAttribute>& InOutAttributes)
{
	InOutAttributes.Emplace(TEXT("UsePayload"), LexToString(Options.bUsePayload));
	if (Options.bUsePayload)
	{
		InOutAttributes.Emplace(TEXT("PayloadFormat"), Options.PayloadFormat);
	}
	InOutAttributes.Emplace(TEXT("BakeMaterials"), Options.bBakeMaterials);
	if (Options.bBakeMaterials)
	{
		UsdUtils::AddAnalyticsAttributes(Options.MaterialBakingOptions, InOutAttributes);
	}
	InOutAttributes.Emplace(TEXT("LowestMeshLOD"), LexToString(Options.LowestMeshLOD));
	InOutAttributes.Emplace(TEXT("HighestMeshLOD"), LexToString(Options.HighestMeshLOD));
	InOutAttributes.Emplace(TEXT("ExportStaticMeshSourceData"), Options.bExportStaticMeshSourceData);
}

void UsdUtils::HashForMaterialExport(const FUsdMaterialBakingOptions& Options, FSHA1& HashToUpdate)
{
	HashToUpdate.Update(reinterpret_cast<const uint8*>(Options.Properties.GetData()), Options.Properties.Num() * Options.Properties.GetTypeSize());

	HashToUpdate.Update(reinterpret_cast<const uint8*>(&Options.bAutomaticTextureSize), sizeof(Options.bAutomaticTextureSize));

	HashToUpdate.Update(reinterpret_cast<const uint8*>(&Options.DefaultTextureSize), sizeof(Options.DefaultTextureSize));

	HashToUpdate.Update(reinterpret_cast<const uint8*>(&Options.MinAutomaticTextureSize), sizeof(Options.MinAutomaticTextureSize));

	HashToUpdate.Update(reinterpret_cast<const uint8*>(&Options.MaxAutomaticTextureSize), sizeof(Options.MaxAutomaticTextureSize));

	HashToUpdate.Update(reinterpret_cast<const uint8*>(&Options.bConstantColorAsSingleValue), sizeof(Options.bConstantColorAsSingleValue));

	// If we changed where we want the textures exported we need to re-export them and update the texture paths on the
	// material
	HashToUpdate.UpdateWithString(*Options.TexturesDir.Path, Options.TexturesDir.Path.Len());
}

FIntPoint UsdUtils::GetAutomaticTextureSize(const UMaterialInterface& Material, const FIntPoint& MinSize, const FIntPoint& MaxSize)
{
	TArray<UTexture*> UsedTextures;
	Material.GetUsedTextures(UsedTextures);

	FIntPoint LargestUsedSize{0, 0};
	for (UTexture* Texture : UsedTextures)
	{
		if (!Texture)
		{
			continue;
		}

#if WITH_EDITOR
		// A texture that is still being built stands in for the default texture, and so would report the wrong size here
		Texture->BlockOnAnyAsyncBuild();
#endif	  // WITH_EDITOR

		FIntPoint TextureSize{static_cast<int32>(Texture->GetSurfaceWidth()), static_cast<int32>(Texture->GetSurfaceHeight())};

#if WITH_EDITORONLY_DATA
		// The surface size describes the built texture, which we may still not have for some texture types.
		// Fall back to the size of the source data it was imported with in that case
		if (TextureSize.X < 1 || TextureSize.Y < 1)
		{
			TextureSize = Texture->GetPartial<FTextureBuildData>().Source.GetLogicalSize();
		}
#endif	  // WITH_EDITORONLY_DATA

		LargestUsedSize.X = FMath::Max(LargestUsedSize.X, TextureSize.X);
		LargestUsedSize.Y = FMath::Max(LargestUsedSize.Y, TextureSize.Y);
	}

	// A material that doesn't use any texture gives us nothing to go by, so err on the side of caution and use the
	// maximum size: The user can always downscale the exported textures afterwards, but they can't recover detail
	// that we never baked in the first place
	if (LargestUsedSize.X < 1)
	{
		LargestUsedSize.X = MaxSize.X;
	}
	if (LargestUsedSize.Y < 1)
	{
		LargestUsedSize.Y = MaxSize.Y;
	}

	FIntPoint Result{
		static_cast<int32>(FMath::RoundUpToPowerOfTwo(static_cast<uint32>(FMath::Max(LargestUsedSize.X, 0)))),
		static_cast<int32>(FMath::RoundUpToPowerOfTwo(static_cast<uint32>(FMath::Max(LargestUsedSize.Y, 0))))
	};

	// Clamp only after rounding up, so that the user is free to pick e.g. an exact 100x100 maximum if they want to.
	// Note how the maximum is applied last, so that it always behaves as a hard ceiling even if the user provided an
	// inverted range
	Result.X = FMath::Min(FMath::Max(Result.X, MinSize.X), MaxSize.X);
	Result.Y = FMath::Min(FMath::Max(Result.Y, MinSize.Y), MaxSize.Y);

	// We can never bake anything smaller than a single pixel
	Result.X = FMath::Max(Result.X, 1);
	Result.Y = FMath::Max(Result.Y, 1);

	return Result;
}

FUsdMaterialBakingOptions UsdUtils::ResolveMaterialBakingOptions(const UMaterialInterface& Material, const FUsdMaterialBakingOptions& Options)
{
	FUsdMaterialBakingOptions Result = Options;
	if (!Options.bAutomaticTextureSize)
	{
		return Result;
	}

	Result.DefaultTextureSize = UsdUtils::GetAutomaticTextureSize(Material, Options.MinAutomaticTextureSize, Options.MaxAutomaticTextureSize);

	// The automatic size overrides the per-property sizes as well, so that the user doesn't have to clear those
	// to be able to try this out
	for (FPropertyEntry& Property : Result.Properties)
	{
		Property.bUseCustomSize = false;
	}

	// Flag these options as fully resolved, so that we don't ever try picking a size for them again
	Result.bAutomaticTextureSize = false;

	return Result;
}

void UsdUtils::HashForMeshExport(const FUsdMeshAssetOptions& Options, FSHA1& HashToUpdate)
{
	HashToUpdate.Update(reinterpret_cast<const uint8*>(&Options.bUsePayload), sizeof(Options.bUsePayload));
	if (Options.bUsePayload)
	{
		HashToUpdate.UpdateWithString(*Options.PayloadFormat, Options.PayloadFormat.Len());
	}

	// These can affect the material bindings we'll write on the exported layer with the mesh
	HashToUpdate.Update(reinterpret_cast<const uint8*>(&Options.bBakeMaterials), sizeof(Options.bBakeMaterials));

	HashToUpdate.Update(reinterpret_cast<const uint8*>(&Options.LowestMeshLOD), sizeof(Options.LowestMeshLOD));
	HashToUpdate.Update(reinterpret_cast<const uint8*>(&Options.HighestMeshLOD), sizeof(Options.HighestMeshLOD));
	HashToUpdate.Update(reinterpret_cast<const uint8*>(&Options.bExportStaticMeshSourceData), sizeof(Options.bExportStaticMeshSourceData));
}
