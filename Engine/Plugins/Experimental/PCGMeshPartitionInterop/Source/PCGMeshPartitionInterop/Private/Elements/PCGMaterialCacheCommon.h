// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCommon.h"
#include "PCGData.h"
#include "Utils/PCGValueRange.h"
#include "Elements/PCGMaterialCacheResidency.h"
#include "MaterialCache/MaterialCacheAttribute.h"

class AActor;
class UMaterialCacheField;
class UMaterialCacheVirtualTexture;
class UMaterialCacheVirtualTextureTag;
struct FPCGAttributePropertyInputSelector;
struct FPCGContext;
class UPCGBasePointData;
class UPCGMetadata;

namespace UE::MeshPartition
{
	namespace PCGMaterialCacheConstants
	{
		inline const FName SectionLabel = TEXT("Section");
		inline const FName UVAttribute = TEXT("UV");
		inline const FName SectionIndexAttribute = TEXT("SectionIndex");
		inline constexpr int32 MaxSeeds = 4;
		inline const FName SeedCountAttribute = TEXT("MaterialCacheSeedCount");
		inline const FName SeedAttributes[MaxSeeds] = { TEXT("MaterialCacheSeed0"), TEXT("MaterialCacheSeed1"), TEXT("MaterialCacheSeed2"), TEXT("MaterialCacheSeed3") };
		inline const FName SeedBoxMinAttribute = TEXT("MaterialCacheSeedBoxMin");
		inline const FName SeedBoxMaxAttribute = TEXT("MaterialCacheSeedBoxMax");
	}

	struct FPCGMaterialCacheSection
	{
		/** Section actor */
		AActor* Actor = nullptr;

		/** Field placing the section's cache in the world */
		UMaterialCacheField* Field = nullptr;

		/** One cache texture per tag of the section */
		TArray<TObjectPtr<UMaterialCacheVirtualTexture>> Textures;
	};

	struct FPCGMaterialCacheTag
	{
		/** Layout of the sampled tag */
		FMaterialCacheTagLayout Layout;

		/** Tag offset per section input, invalid where the section has no cache */
		TArray<uint32> TagOffsets;

		/** Level per section input */
		TArray<float> MipLevels;
	};

	FPCGMaterialCacheSection GetPCGMaterialCacheSection(AActor* SectionActor);

	TArray<FPCGMaterialCacheSection> GetPCGMaterialCacheSections(FPCGContext* Context);

	bool ResolvePCGMaterialCacheTag(
		FPCGContext* Context,
		TConstArrayView<FPCGMaterialCacheSection> Sections,
		const UMaterialCacheVirtualTextureTag* Tag,
		const FPCGMaterialCacheResolution& Resolution,
		FPCGMaterialCacheTag& OutTag
	);

	bool ReadPCGMaterialCacheUVs(const UPCGBasePointData* PointData, const FPCGAttributePropertyInputSelector& UVSelector, const FPCGAttributePropertyInputSelector& SectionSelector, TArray<FVector2f>& OutUVs, TArray<uint32>& OutSectionIndices);

	void AddPCGMaterialCacheEntries(UPCGMetadata* Metadata, TPCGValueRange<int64> Entries);
}
