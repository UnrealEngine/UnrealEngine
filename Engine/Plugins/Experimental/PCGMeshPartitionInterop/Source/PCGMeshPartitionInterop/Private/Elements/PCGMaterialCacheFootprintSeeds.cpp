// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMaterialCacheFootprintSeeds.h"

#include "PCGPin.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldFootprint.h"
#include "Utils/PCGLogErrors.h"
#include "Async/ParallelFor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMaterialCacheFootprintSeeds)

#define LOCTEXT_NAMESPACE "PCGMaterialCacheFootprintSeedsElement"

static constexpr int32 GPCGMaterialCacheFootprintSeedsOctants = 8;

struct FPCGMaterialCacheFootprintSeedsInputs
{
	/** Field snapshot per section */
	TArray<TSharedPtr<const FMaterialCacheFieldData>> FieldDatas;

	/** Target uv per point */
	TArray<FVector2f> UVs;

	/** Section per point */
	TArray<uint32> SectionIndices;
};

static void BuildPCGMaterialCacheFootprintSeeds(const FPCGMaterialCacheFootprintSeedsInputs& Inputs, TArray<UE::MeshPartition::FPCGMaterialCacheFootprintSeed>& OutSeeds)
{
	using namespace UE::MeshPartition;

	OutSeeds.SetNum(Inputs.UVs.Num());

	// Footprint queries are read only, so every point fills its own seeds in parallel
	TArray<TArray<FBox>> LeafContexts;
	ParallelForWithTaskContext(LeafContexts, Inputs.UVs.Num(), [&Inputs, &OutSeeds](TArray<FBox>& Leaves, int32 PointIndex)
	{
		FPCGMaterialCacheFootprintSeed& Seed = OutSeeds[PointIndex];

		const uint32                                     SectionIndex = Inputs.SectionIndices[PointIndex];
		const TSharedPtr<const FMaterialCacheFieldData>* FieldData    = Inputs.FieldDatas.IsValidIndex(SectionIndex) ? &Inputs.FieldDatas[SectionIndex] : nullptr;
		if (!FieldData || !FieldData->IsValid() || !QueryMaterialCacheFieldFootprintLeaves(**FieldData, Inputs.UVs[PointIndex], Leaves))
		{
			return;
		}

		// Leaves above the surface solve onto it outside their own box, so any root among the uv's leaves is accepted
		for (const FBox& Leaf : Leaves)
		{
			Seed.Box += Leaf;
		}

		// Most leaves a uv falls into float off the surface, so every leaf centre goes before any octant centre
		for (int32 Octant = 0; Octant <= GPCGMaterialCacheFootprintSeedsOctants; Octant++)
		{
			for (const FBox& Leaf : Leaves)
			{
				if (Seed.Count >= PCGMaterialCacheConstants::MaxSeeds)
				{
					return;
				}

				const FVector Alpha = Octant == 0 ? FVector(0.5) : FVector((Octant - 1) & 1, ((Octant - 1) >> 1) & 1, (Octant - 1) >> 2) * 0.5 + 0.25;
				Seed.Positions[Seed.Count++] = Leaf.Min + Leaf.GetSize() * Alpha;
			}
		}
	});
}

static void WritePCGMaterialCacheFootprintSeeds(UE::MeshPartition::FPCGMaterialCacheFootprintSeedsContext* Context, const TArray<FPCGTaggedData>& PointInputs)
{
	using namespace UE::MeshPartition;

	const TArray<FPCGMaterialCacheFootprintSeed>& Seeds = *Context->Seeds;
	int32 PointBase = 0;

	for (const FPCGTaggedData& Input : PointInputs)
	{
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Input);
		Output.Pin = PCGPinConstants::DefaultOutputLabel;

		const UPCGBasePointData* PointData  = Cast<UPCGBasePointData>(Input.Data.Get());
		const int32              PointCount = PointData ? PointData->GetNumPoints() : 0;
		if (PointCount == 0)
		{
			continue;
		}

		UPCGBasePointData* OutPointData = CastChecked<UPCGBasePointData>(PointData->DuplicateData(Context));
		Output.Data = OutPointData;

		UPCGMetadata* Metadata = OutPointData->MutableMetadata();
		check(Metadata);

		FPCGMetadataAttribute<int32>*   CountAttribute  = Metadata->FindOrCreateAttribute<int32>(PCGMaterialCacheConstants::SeedCountAttribute, 0, false, true);
		FPCGMetadataAttribute<FVector>* BoxMinAttribute = Metadata->FindOrCreateAttribute<FVector>(PCGMaterialCacheConstants::SeedBoxMinAttribute, FVector::ZeroVector, false, true);
		FPCGMetadataAttribute<FVector>* BoxMaxAttribute = Metadata->FindOrCreateAttribute<FVector>(PCGMaterialCacheConstants::SeedBoxMaxAttribute, FVector::ZeroVector, false, true);

		TPCGValueRange<int64> Entries = OutPointData->GetMetadataEntryValueRange();

		// One entry per point, set in bulk
		AddPCGMaterialCacheEntries(Metadata, Entries);

		TArray<int32>   Counts;
		TArray<FVector> Values;
		Counts.SetNumUninitialized(PointCount);
		Values.SetNumUninitialized(PointCount);

		for (int32 PointIndex = 0; PointIndex < PointCount; PointIndex++)
		{
			Counts[PointIndex] = Seeds[PointBase + PointIndex].Count;
		}

		CountAttribute->SetValues(Entries, Counts);

		for (int32 SeedIndex = 0; SeedIndex < PCGMaterialCacheConstants::MaxSeeds; SeedIndex++)
		{
			for (int32 PointIndex = 0; PointIndex < PointCount; PointIndex++)
			{
				const FPCGMaterialCacheFootprintSeed& Seed = Seeds[PointBase + PointIndex];
				Values[PointIndex] = SeedIndex < Seed.Count ? Seed.Positions[SeedIndex] : FVector::ZeroVector;
			}

			Metadata->FindOrCreateAttribute<FVector>(PCGMaterialCacheConstants::SeedAttributes[SeedIndex], FVector::ZeroVector, false, true)->SetValues(Entries, Values);
		}

		for (int32 PointIndex = 0; PointIndex < PointCount; PointIndex++)
		{
			const FBox& Box = Seeds[PointBase + PointIndex].Box;
			Values[PointIndex] = Box.IsValid ? Box.Min : FVector::ZeroVector;
		}

		BoxMinAttribute->SetValues(Entries, Values);

		for (int32 PointIndex = 0; PointIndex < PointCount; PointIndex++)
		{
			const FBox& Box = Seeds[PointBase + PointIndex].Box;
			Values[PointIndex] = Box.IsValid ? Box.Max : FVector::ZeroVector;
		}

		BoxMaxAttribute->SetValues(Entries, Values);

		PointBase += PointCount;
	}
}

UE::MeshPartition::UPCGMaterialCacheFootprintSeedsSettings::UPCGMaterialCacheFootprintSeedsSettings()
{
	UVAttribute.SetAttributeName(PCGMaterialCacheConstants::UVAttribute);
	SectionIndexAttribute.SetAttributeName(PCGMaterialCacheConstants::SectionIndexAttribute);
}

#if WITH_EDITOR
FText UE::MeshPartition::UPCGMaterialCacheFootprintSeedsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Material Cache Footprint Seeds");
}

FText UE::MeshPartition::UPCGMaterialCacheFootprintSeedsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Finds where each point's UV lies in its section's field footprint and writes up to four solve seeds and their acceptance box, for Material Cache UV To Surface to start from.");
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UE::MeshPartition::UPCGMaterialCacheFootprintSeedsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;

	FPCGPinProperties& PointPin = PinProperties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);
	PointPin.SetRequiredPin();

	FPCGPinProperties& SectionPin = PinProperties.Emplace_GetRef(PCGMaterialCacheConstants::SectionLabel, FPCGDataTypeInfoMeshTerrainSection::AsId());
	SectionPin.SetRequiredPin();

	return PinProperties;
}

FPCGElementPtr UE::MeshPartition::UPCGMaterialCacheFootprintSeedsSettings::CreateElement() const
{
	return MakeShared<FPCGMaterialCacheFootprintSeedsElement>();
}

bool UE::MeshPartition::FPCGMaterialCacheFootprintSeedsElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMaterialCacheFootprintSeedsElement::ExecuteInternal);

	FPCGMaterialCacheFootprintSeedsContext* Context = static_cast<FPCGMaterialCacheFootprintSeedsContext*>(InContext);
	const UPCGMaterialCacheFootprintSeedsSettings* Settings = Context->GetInputSettings<UPCGMaterialCacheFootprintSeedsSettings>();
	check(Settings);

	const TArray<FPCGTaggedData> PointInputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);

	// Snapshot on the game thread, query off it
	if (!Context->Seeds)
	{
		FPCGMaterialCacheFootprintSeedsInputs Inputs;

		for (const FPCGMaterialCacheSection& Section : GetPCGMaterialCacheSections(Context))
		{
			Inputs.FieldDatas.Add(Section.Field ? Section.Field->CreateRenderData() : nullptr);
		}

		for (const FPCGTaggedData& Input : PointInputs)
		{
			const UPCGBasePointData* PointData = Cast<UPCGBasePointData>(Input.Data.Get());
			if (PointData && !ReadPCGMaterialCacheUVs(PointData, Settings->UVAttribute, Settings->SectionIndexAttribute, Inputs.UVs, Inputs.SectionIndices))
			{
				PCGLog::LogWarningOnGraph(LOCTEXT("NoUVs", "Points have no readable UV attribute, they get no seeds."), Context);
			}
		}

		Context->Seeds    = MakeShared<TArray<FPCGMaterialCacheFootprintSeed>, ESPMode::ThreadSafe>();
		Context->SeedTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Seeds = Context->Seeds, Inputs = MoveTemp(Inputs)]()
		{
			BuildPCGMaterialCacheFootprintSeeds(Inputs, *Seeds);
		});
	}

	// Seeds still building?
	if (!Context->SeedTask.IsCompleted())
	{
		Context->PauseUntilNextFrame();
		return false;
	}

	WritePCGMaterialCacheFootprintSeeds(Context, PointInputs);

	return true;
}

#undef LOCTEXT_NAMESPACE
