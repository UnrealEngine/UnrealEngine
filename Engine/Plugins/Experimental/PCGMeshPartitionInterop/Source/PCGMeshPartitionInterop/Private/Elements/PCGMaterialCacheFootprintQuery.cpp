// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMaterialCacheFootprintQuery.h"

#include "PCGGraphExecutionStateInterface.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "Elements/PCGMaterialCacheCommon.h"
#include "Elements/PCGMaterialCacheResidency.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Data/PCGSpatialData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Utils/PCGLogErrors.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldFootprint.h"
#include "MaterialCache/MaterialCacheVirtualTexture.h"
#include "GameFramework/Actor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMaterialCacheFootprintQuery)

#define LOCTEXT_NAMESPACE "PCGMaterialCacheFootprintQueryElement"

static const FName GPCGMaterialCacheFootprintCutAttribute = TEXT("bCut");
static const FName GPCGMaterialCacheFootprintWorldAreaAttribute = TEXT("WorldArea");

static float GetPCGMaterialCacheWorldUnitsPerUV(const UE::MeshPartition::FPCGMaterialCacheSection& Section)
{
	for (const UMaterialCacheVirtualTexture* Texture : Section.Textures)
	{
		if (Texture && Texture->WorldUnitsPerUV > 0.0f)
		{
			return Texture->WorldUnitsPerUV;
		}
	}

	return 0.0f;
}

static FBox GetPCGMaterialCacheFootprintBounds(FPCGContext* Context)
{
	FBox Bounds(ForceInit);

	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(UE::MeshPartition::PCGMaterialCacheFootprintQueryConstants::BoundsLabel))
	{
		if (const UPCGSpatialData* SpatialData = Cast<UPCGSpatialData>(Input.Data.Get()))
		{
			Bounds += SpatialData->GetBounds();
		}
	}

	// Nothing connected? The generation volume
	IPCGGraphExecutionSource* ExecutionSource = Context->ExecutionSource.Get();
	if (!Bounds.IsValid && ExecutionSource)
	{
		Bounds = ExecutionSource->GetExecutionState().GetBounds();
	}

	return Bounds;
}

#if WITH_EDITOR
FText UE::MeshPartition::UPCGMaterialCacheFootprintQuerySettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Material Cache Footprint Query");
}

FText UE::MeshPartition::UPCGMaterialCacheFootprintQuerySettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Conservative cache UV regions of the input sections within the bounds, or the generation volume when no bounds are connected. One row per region with its section index.");
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UE::MeshPartition::UPCGMaterialCacheFootprintQuerySettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;

	FPCGPinProperties& SectionPin = PinProperties.Emplace_GetRef(PCGMaterialCacheConstants::SectionLabel, FPCGDataTypeInfoMeshTerrainSection::AsId());
	SectionPin.SetRequiredPin();

	PinProperties.Emplace(PCGMaterialCacheFootprintQueryConstants::BoundsLabel, EPCGDataType::Spatial);

	return PinProperties;
}

TArray<FPCGPinProperties> UE::MeshPartition::UPCGMaterialCacheFootprintQuerySettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;

	FPCGPinProperties& RegionsPin = PinProperties.Emplace_GetRef(PCGMaterialCacheResidencyConstants::RegionsLabel, FPCGDataTypeInfoParam::AsId());
	RegionsPin.bAllowMultipleData = false;

	return PinProperties;
}

FPCGElementPtr UE::MeshPartition::UPCGMaterialCacheFootprintQuerySettings::CreateElement() const
{
	return MakeShared<FPCGMaterialCacheFootprintQueryElement>();
}

bool UE::MeshPartition::FPCGMaterialCacheFootprintQueryElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMaterialCacheFootprintQueryElement::ExecuteInternal);

	const UPCGMaterialCacheFootprintQuerySettings* Settings = Context->GetInputSettings<UPCGMaterialCacheFootprintQuerySettings>();
	check(Settings);

	UPCGParamData* RegionData = FPCGContext::NewObject_AnyThread<UPCGParamData>(Context);
	UPCGMetadata*  Metadata   = RegionData->MutableMetadata();

	FPCGMetadataAttribute<int32>*     SectionAttribute = Metadata->CreateAttribute<int32>(PCGMaterialCacheConstants::SectionIndexAttribute, 0, false, false);
	FPCGMetadataAttribute<FVector2D>* UVMinAttribute   = Metadata->CreateAttribute<FVector2D>(PCGMaterialCacheResidencyConstants::UVMinAttribute, FVector2D::ZeroVector, false, false);
	FPCGMetadataAttribute<FVector2D>* UVMaxAttribute   = Metadata->CreateAttribute<FVector2D>(PCGMaterialCacheResidencyConstants::UVMaxAttribute, FVector2D::ZeroVector, false, false);
	FPCGMetadataAttribute<bool>*      CutAttribute     = Metadata->CreateAttribute<bool>(GPCGMaterialCacheFootprintCutAttribute, false, false, false);
	FPCGMetadataAttribute<double>*    AreaAttribute    = Metadata->CreateAttribute<double>(GPCGMaterialCacheFootprintWorldAreaAttribute, 0.0, false, false);

	FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef();
	Output.Pin  = PCGMaterialCacheResidencyConstants::RegionsLabel;
	Output.Data = RegionData;

	const FBox Bounds = GetPCGMaterialCacheFootprintBounds(Context);
	if (!Bounds.IsValid || !SectionAttribute || !UVMinAttribute || !UVMaxAttribute || !CutAttribute || !AreaAttribute)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoBounds", "No bounds to query the footprint with."), Context);
		return true;
	}

	const TArray<FPCGMaterialCacheSection> Sections = GetPCGMaterialCacheSections(Context);
	TArray<FMaterialCacheFieldFootprintRegion> Regions;

	for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); SectionIndex++)
	{
		UMaterialCacheField* Field = Sections[SectionIndex].Field;
		if (!Field)
		{
			continue;
		}

		const TSharedPtr<const FMaterialCacheFieldData> FieldData = Field->CreateRenderData();
		if (!FieldData || !QueryMaterialCacheFieldFootprintRegions(*FieldData, Bounds, Settings->bSplitRegions, Regions))
		{
			continue;
		}

		// Uniform UV scale assumed, the area is what the region's UV covers in the world
		const double WorldUnitsPerUV = GetPCGMaterialCacheWorldUnitsPerUV(Sections[SectionIndex]);
		if (WorldUnitsPerUV <= 0.0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoWorldScale", "Section '{0}' has no material cache world scale, rebuild it. Its regions report no world area."), FText::FromString(GetNameSafe(Sections[SectionIndex].Actor))), Context);
		}

		for (const FMaterialCacheFieldFootprintRegion& Region : Regions)
		{
			const PCGMetadataEntryKey Entry = Metadata->AddEntry();
			SectionAttribute->SetValue(Entry, SectionIndex);
			UVMinAttribute->SetValue(Entry, FVector2D(Region.UVRect.Min));
			UVMaxAttribute->SetValue(Entry, FVector2D(Region.UVRect.Max));
			CutAttribute->SetValue(Entry, Region.bCut);
			AreaAttribute->SetValue(Entry, static_cast<double>(Region.UVRect.GetArea()) * FMath::Square(WorldUnitsPerUV));
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
