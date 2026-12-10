// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMaterialCacheCommon.h"

#include "PCGContext.h"
#include "Data/PCGBasePointData.h"
#include "Metadata/PCGMetadata.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Utils/PCGLogErrors.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheVirtualTexture.h"
#include "MaterialCache/MaterialCacheVirtualTextureTag.h"
#include "MeshPartitionCompiledSection.h"
#include "GameFramework/Actor.h"

#if WITH_EDITOR
#include "MeshPartitionPreviewSection.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "PCGMaterialCacheCommon"

static constexpr double GPCGMaterialCacheMissUV = -1.0;

static int32 FindPCGMaterialCacheTaggedTexture(const TArray<TObjectPtr<UMaterialCacheVirtualTexture>>& Textures, const UMaterialCacheVirtualTextureTag* Tag)
{
	for (int32 TextureIndex = 0; TextureIndex < Textures.Num(); TextureIndex++)
	{
		if (Textures[TextureIndex] && (!Tag || Textures[TextureIndex]->Tag == Tag))
		{
			return TextureIndex;
		}
	}

	return INDEX_NONE;
}

UE::MeshPartition::FPCGMaterialCacheSection UE::MeshPartition::GetPCGMaterialCacheSection(AActor* SectionActor)
{
	FPCGMaterialCacheSection Section;
	Section.Actor = SectionActor;

	if (ACompiledSection* Compiled = Cast<ACompiledSection>(SectionActor))
	{
		Section.Field    = Compiled->GetMaterialCacheField();
		Section.Textures = Compiled->GetMaterialCacheTextures();
	}

#if WITH_EDITOR
	if (APreviewSection* Preview = Cast<APreviewSection>(SectionActor))
	{
		Section.Field    = Preview->GetMaterialCacheField();
		Section.Textures = Preview->GetMaterialCacheTextures();
	}
#endif // WITH_EDITOR

	return Section;
}

TArray<UE::MeshPartition::FPCGMaterialCacheSection> UE::MeshPartition::GetPCGMaterialCacheSections(FPCGContext* Context)
{
	TArray<FPCGMaterialCacheSection> Sections;

	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGMaterialCacheConstants::SectionLabel))
	{
		const UPCGMeshTerrainSectionData* SectionData = Cast<UPCGMeshTerrainSectionData>(Input.Data.Get());
		Sections.Add(GetPCGMaterialCacheSection(SectionData ? SectionData->GetSectionActor() : nullptr));
	}

	return Sections;
}

bool UE::MeshPartition::ResolvePCGMaterialCacheTag(
	FPCGContext* Context,
	TConstArrayView<FPCGMaterialCacheSection> Sections,
	const UMaterialCacheVirtualTextureTag* Tag,
	const FPCGMaterialCacheResolution& Resolution,
	FPCGMaterialCacheTag& OutTag
)
{
	bool bLayoutResolved = false;

	for (const FPCGMaterialCacheSection& Section : Sections)
	{
		// Slots follow the section inputs, so the section indices on points stay meaningful
		uint32& TagOffset = OutTag.TagOffsets.Add_GetRef(MATERIAL_CACHE_FIELD_INVALID_TAG);
		float&  MipLevel  = OutTag.MipLevels.Add_GetRef(0.0f);

		if (!Section.Actor)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("InvalidActor", "Input section actor is not valid."), Context);
			continue;
		}

		const FText SectionName = FText::FromString(Section.Actor->GetName());

		if (!Section.Field || Section.Textures.IsEmpty() || Section.Field->GetPrimitiveTagOffset() == MATERIAL_CACHE_FIELD_INVALID_TAG)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoMaterialCache", "Section '{0}' has no registered material cache field."), SectionName), Context);
			continue;
		}

		const int32 TextureIndex = FindPCGMaterialCacheTaggedTexture(Section.Textures, Tag);
		if (TextureIndex == INDEX_NONE)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoTaggedTexture", "Section '{0}' has no material cache texture for the selected tag."), SectionName), Context);
			continue;
		}

		const FMaterialCacheTagLayout TextureLayout = Section.Textures[TextureIndex]->GetRuntimeLayout();

		// Every section has to share the first section's layout
		if (!bLayoutResolved)
		{
			OutTag.Layout   = TextureLayout;
			bLayoutResolved = true;
		}
		else if (TextureLayout.Guid != OutTag.Layout.Guid)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("TagMismatch", "Section '{0}' uses a different material cache tag than the first section, skipped."), SectionName), Context);
			continue;
		}

		TagOffset = Section.Field->GetPrimitiveTagOffset();
		MipLevel  = static_cast<float>(ResolvePCGMaterialCacheMipLevel(Resolution, Section.Textures[TextureIndex]));
	}

	if (!bLayoutResolved)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoSections", "No input section carries a material cache."), Context);
	}

	return bLayoutResolved;
}

bool UE::MeshPartition::ReadPCGMaterialCacheUVs(
	const UPCGBasePointData* PointData,
	const FPCGAttributePropertyInputSelector& UVSelector,
	const FPCGAttributePropertyInputSelector& SectionSelector,
	TArray<FVector2f>& OutUVs,
	TArray<uint32>& OutSectionIndices
)
{
	const int32 PointCount = PointData->GetNumPoints();

	TArray<FVector2D> UVs;
	TArray<int32>     SectionIndices;
	UVs.SetNumUninitialized(PointCount);
	SectionIndices.SetNumZeroed(PointCount);

	const FPCGAttributePropertyInputSelector FixedUV = UVSelector.CopyAndFixLast(PointData);
	TUniquePtr<const IPCGAttributeAccessor>     UVAccessor = PCGAttributeAccessorHelpers::CreateConstAccessor(PointData, FixedUV);
	TUniquePtr<const IPCGAttributeAccessorKeys> UVKeys     = PCGAttributeAccessorHelpers::CreateConstKeys(PointData, FixedUV);

	// Unreadable? Every point misses
	const bool bReadUVs = UVAccessor && UVKeys && UVAccessor->GetRange<FVector2D>(UVs, 0, *UVKeys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible);
	if (!bReadUVs)
	{
		UVs.Init(FVector2D(GPCGMaterialCacheMissUV), PointCount);
	}

	// Missing section index means the first section
	const FPCGAttributePropertyInputSelector FixedSection = SectionSelector.CopyAndFixLast(PointData);
	TUniquePtr<const IPCGAttributeAccessor>     SectionAccessor = PCGAttributeAccessorHelpers::CreateConstAccessor(PointData, FixedSection, true);
	TUniquePtr<const IPCGAttributeAccessorKeys> SectionKeys     = PCGAttributeAccessorHelpers::CreateConstKeys(PointData, FixedSection);

	if (SectionAccessor && SectionKeys)
	{
		SectionAccessor->GetRange<int32>(SectionIndices, 0, *SectionKeys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible);
	}

	for (int32 PointIndex = 0; PointIndex < PointCount; PointIndex++)
	{
		OutUVs.Add(FVector2f(UVs[PointIndex]));
		OutSectionIndices.Add(static_cast<uint32>(SectionIndices[PointIndex]));
	}

	return bReadUVs;
}

void UE::MeshPartition::AddPCGMaterialCacheEntries(UPCGMetadata* Metadata, TPCGValueRange<int64> Entries)
{
	TArray<int64*> EntryPointers;
	EntryPointers.SetNumUninitialized(Entries.Num());

	for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); EntryIndex++)
	{
		EntryPointers[EntryIndex] = &Entries[EntryIndex];
	}

	Metadata->AddEntriesInPlace(EntryPointers);
}

#undef LOCTEXT_NAMESPACE
