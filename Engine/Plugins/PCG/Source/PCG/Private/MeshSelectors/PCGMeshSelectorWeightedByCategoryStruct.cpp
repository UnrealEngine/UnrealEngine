// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGMeshSelectorWeightedByCategoryStruct.h"

#include "PCGElement.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Helpers/PCGHelpers.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Utils/PCGLogErrors.h"

#include "Math/RandomStream.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSelectorWeightedByCategoryStruct)

#define LOCTEXT_NAMESPACE "PCGMeshSelectorWeightedByCategoryStruct"

void FPCGMeshSelectorWeightedByCategoryStruct::PostLoadFixup(UObject* Owner)
{
	for (FPCGWeightedByCategoryStructEntryList& EntryList : Entries)
	{
		for (FPCGMeshSelectorWeightedStructEntry& Entry : EntryList.WeightedMeshEntries)
		{
			if (FPCGMeshDescriptorWrapperBase* Wrapper = Entry.Descriptor.GetMutablePtr<FPCGMeshDescriptorWrapperBase>())
			{
				Wrapper->PostLoadFixup(Owner);
			}
		}
	}
}

void FPCGMeshSelectorWeightedByCategoryStruct::SetDescriptorTypes(const UScriptStruct* InWrapperStruct)
{
	for (FPCGWeightedByCategoryStructEntryList& EntryList : Entries)
	{
		for (FPCGMeshSelectorWeightedStructEntry& Entry : EntryList.WeightedMeshEntries)
		{
			if (InWrapperStruct && Entry.Descriptor.GetScriptStruct() != InWrapperStruct)
			{
				Entry.Descriptor.InitializeAsScriptStruct(InWrapperStruct);
			}
		}
	}
}

#if WITH_EDITOR
void FPCGMeshSelectorWeightedByCategoryStruct::RefreshDisplayNames()
{
	for (FPCGWeightedByCategoryStructEntryList& EntryList : Entries)
	{
		for (FPCGMeshSelectorWeightedStructEntry& Entry : EntryList.WeightedMeshEntries)
		{
			const FPCGMeshDescriptorWrapperBase* Wrapper = Entry.Descriptor.GetPtr<FPCGMeshDescriptorWrapperBase>();
			Entry.DisplayName = Wrapper ? Wrapper->GetMeshPath().GetAssetFName() : NAME_None;
		}
	}
}
#endif // WITH_EDITOR

bool FPCGMeshSelectorWeightedByCategoryStruct::SelectMeshInstances(
	FPCGMeshSpawnerContextBase& Context,
	const UPCGMeshSpawnerSettingsBase* Settings,
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorWeightedByCategoryStruct::SelectMeshInstances);

	if (!Settings)
	{
		return true;
	}

	if (!InPointData)
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("InputMissingData", "Missing input data"));
		return true;
	}

	if (!InPointData->Metadata)
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("InputMissingMetadata", "Unable to get metadata from input"));
		return true;
	}

	if (!InPointData->Metadata->HasAttribute(CategoryAttribute))
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("InputMissingAttribute", "Attribute '{0}' is not in the metadata"), FText::FromName(CategoryAttribute)));
		return true;
	}

	const FPCGMetadataAttributeBase* AttributeBase = InPointData->Metadata->GetConstAttribute(CategoryAttribute);
	check(AttributeBase);

	// TODO: support enum type as well
	if (AttributeBase->GetTypeId() != PCG::Private::MetadataTypes<FString>::Id)
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("AttributeInvalidType", "Attribute '{0}' is not of valid type FString"), FText::FromName(CategoryAttribute)));
		return true;
	}

	const FPCGMetadataAttribute<FString>* Attribute = static_cast<const FPCGMetadataAttribute<FString>*>(AttributeBase);

	// @todo_pcg: lift this restriction once weighted selection can partition on the override attributes.
	if (!Settings->ComponentPropertyOverrides.IsEmpty())
	{
		PCGE_LOG_C(Log, LogOnly, &Context, LOCTEXT("AttributeToPropertyOverrideUnavailable", "Attribute to Property Overrides are only currently available with the 'By Attribute' Selector"));
	}

	// Maps a category entry's value key to the descriptors and precomputed weights picked from for that category.
	TMap<PCGMetadataValueKey, FPCGInstancesAndWeights>& CategoryEntryToInstancesAndWeights = Context.CategoryEntryToInstancesAndWeights;

	// Points whose category matches nothing fall back to the entry list flagged as default.
	PCGMetadataValueKey& DefaultValueKey = Context.CategoryDefaultValueKey;
	bool& bHasDefaultValueKey = Context.bHasCategoryDefaultValueKey;

	// Setup
	if (Context.CurrentPointIndex == 0)
	{
		for (const FPCGWeightedByCategoryStructEntryList& EntryList : Entries)
		{
			if (EntryList.WeightedMeshEntries.IsEmpty())
			{
				PCGE_LOG_C(Verbose, LogOnly, &Context, FText::Format(LOCTEXT("EmptyEntryInCategory", "Empty entry found in category '{0}'"), FText::FromString(EntryList.CategoryEntry)));
				continue;
			}

			const PCGMetadataValueKey ValueKey = Attribute->FindValue(EntryList.CategoryEntry);

			if (ValueKey == PCGNotFoundValueKey)
			{
				PCGE_LOG_C(Verbose, LogOnly, &Context, FText::Format(LOCTEXT("UnusedCategory", "Unused category '{0}'. Not a valid value for attribute '{1}'."),
					FText::FromString(EntryList.CategoryEntry), FText::FromName(CategoryAttribute)));
				continue;
			}

			if (CategoryEntryToInstancesAndWeights.Contains(ValueKey))
			{
				PCGE_LOG_C(Warning, GraphAndLog, &Context, FText::Format(LOCTEXT("DuplicateEntry", "Duplicate entry found in category '{0}'. Subsequent entries are ignored."), FText::FromString(EntryList.CategoryEntry)));
				continue;
			}

			if (EntryList.IsDefault)
			{
				if (!bHasDefaultValueKey)
				{
					DefaultValueKey = ValueKey;
					bHasDefaultValueKey = true;
				}
				else
				{
					PCGE_LOG_C(Warning, GraphAndLog, &Context, LOCTEXT("DuplicateDefaultEntry", "Duplicate default entry found. Subsequent default entries are ignored."));
				}
			}

			FPCGInstancesAndWeights& InstancesAndWeights = CategoryEntryToInstancesAndWeights.Add(ValueKey);

			int32 TotalWeight = 0;

			for (const FPCGMeshSelectorWeightedStructEntry& Entry : EntryList.WeightedMeshEntries)
			{
				if (Entry.Weight <= 0 || !Entry.Descriptor.GetScriptStruct())
				{
					PCGE_LOG_C(Verbose, LogOnly, &Context, FText::Format(LOCTEXT("ZeroOrNegativeWeight", "Entry found with weight <= 0 in category '{0}'"), FText::FromString(EntryList.CategoryEntry)));
					continue;
				}

				TArray<FPCGMeshInstanceList>& PickEntry = InstancesAndWeights.MeshInstances.Emplace_GetRef();
				FPCGMeshInstanceList& MeshInstanceList = PickEntry.Emplace_GetRef(Entry.Descriptor);
				MeshInstanceList.PointData = InPointData;

				// precompute the weights
				TotalWeight += Entry.Weight;
				InstancesAndWeights.CumulativeWeights.Add(TotalWeight);
			}

			// If no weighted entries were usable, discard this category so points fall through to the default.
			if (TotalWeight <= 0)
			{
				PCGE_LOG_C(Verbose, LogOnly, &Context, FText::Format(LOCTEXT("NoUsableEntryInCategory", "No entry with a descriptor and a weight above zero in category '{0}'"), FText::FromString(EntryList.CategoryEntry)));
				CategoryEntryToInstancesAndWeights.Remove(ValueKey);

				// A discarded list has nothing to spawn, so it cannot serve as the fallback either.
				if (EntryList.IsDefault && bHasDefaultValueKey && DefaultValueKey == ValueKey)
				{
					DefaultValueKey = PCGDefaultValueKey;
					bHasDefaultValueKey = false;
				}
			}
		}
	}

	FPCGMeshMaterialOverrideHelper& MaterialOverrideHelper = Context.MaterialOverrideHelper;
	if (!MaterialOverrideHelper.IsInitialized())
	{
		MaterialOverrideHelper.Initialize(Context, bUseAttributeMaterialOverrides, MaterialOverrideAttributes, InPointData->Metadata);
	}

	if (!MaterialOverrideHelper.IsValid())
	{
		return true;
	}

	FPCGMetadataAttribute<FString>* OutAttribute = nullptr;

	FPCGPointValueRanges OutRanges;
	if (OutPointData)
	{
		OutRanges = FPCGPointValueRanges(OutPointData);

		check(OutPointData->Metadata);

		if (!OutPointData->Metadata->HasAttribute(Settings->OutAttributeName))
		{
			PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("AttributeNotInMetadata", "Out attribute '{0}' is not in the metadata"), FText::FromName(Settings->OutAttributeName)));
		}

		FPCGMetadataAttributeBase* OutAttributeBase = OutPointData->Metadata->GetMutableAttribute(Settings->OutAttributeName);

		if (OutAttributeBase)
		{
			if (OutAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<FString>::Id)
			{
				OutAttribute = static_cast<FPCGMetadataAttribute<FString>*>(OutAttributeBase);
			}
			else
			{
				PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("AttributeNotFString", "Out attribute is not of valid type FString"));
			}
		}
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorWeightedByCategoryStruct::SelectEntries);

	int32 CurrentPointIndex = Context.CurrentPointIndex;
	int32 LastCheckpointIndex = CurrentPointIndex;
	constexpr int32 TimeSlicingCheckFrequency = 1024;
	bool bHasInvalidRotations = false;

	// Assign points to entries
	const FConstPCGPointValueRanges InRanges(InPointData);

	while (CurrentPointIndex < InPointData->GetNumPoints())
	{
		const int32 InPointIndex = CurrentPointIndex++;

		const FTransform& InTransform = InRanges.TransformRange[InPointIndex];

		if (!InTransform.IsRotationNormalized())
		{
			bHasInvalidRotations = true;
			continue;
		}

		const int64& InMetadataEntry = InRanges.MetadataEntryRange[InPointIndex];
		const int32& InSeed = InRanges.SeedRange[InPointIndex];

		const PCGMetadataValueKey ValueKey = Attribute->GetValueKey(InMetadataEntry);

		FPCGInstancesAndWeights* InstancesAndWeights = CategoryEntryToInstancesAndWeights.Find(ValueKey);
		if (!InstancesAndWeights)
		{
			if (!bHasDefaultValueKey)
			{
				continue;
			}

			InstancesAndWeights = CategoryEntryToInstancesAndWeights.Find(DefaultValueKey);
			check(InstancesAndWeights);
		}

		const int32 TotalWeight = InstancesAndWeights->CumulativeWeights.Last();

		FRandomStream RandomSource = PCGHelpers::GetRandomStreamFromSeed(InSeed, Settings, Context.ExecutionSource.Get());
		const int32 RandomWeightedPick = RandomSource.RandRange(0, TotalWeight - 1);

		const TArray<int32>& CumulativeWeights = InstancesAndWeights->CumulativeWeights;

		int32 RandomPick = 0;
		while (RandomPick < CumulativeWeights.Num() && CumulativeWeights[RandomPick] <= RandomWeightedPick)
		{
			++RandomPick;
		}

		if (RandomPick < CumulativeWeights.Num())
		{
			TArray<FPCGMeshInstanceList>& PickInstances = InstancesAndWeights->MeshInstances[RandomPick];
			const TInstancedStruct<FPCGMeshDescriptorWrapperBase>& PickTemplate = PickInstances[0].DescriptorWrapper;

			const FPCGMeshDescriptorWrapperBase& PickWrapper = PickTemplate.Get<FPCGMeshDescriptorWrapperBase>();

			// Only the by-attribute path produces materials outside the descriptor, so otherwise reuse the pick's own.
			const TArray<TSoftObjectPtr<UMaterialInterface>>& MaterialOverrides = bUseAttributeMaterialOverrides
				? MaterialOverrideHelper.GetMaterialOverrides(InMetadataEntry)
				: PickWrapper.GetOverrideMaterials();

			// Families that do not split mirrored instances keep every instance on the forward list.
			const bool bNeedsReverseCulling = PickWrapper.NeedsSeparateComponentForMirroredInstances() && (InTransform.GetDeterminant() < 0);

			FMeshInstanceVariation Variation;
			Variation.MaterialOverrides = MaterialOverrides;
			Variation.bReverseCulling = bNeedsReverseCulling;

			FPCGMeshInstanceList& InstanceList = GetOrCreateInstanceList(PickInstances, PickTemplate, Variation, InPointData);
			InstanceList.Instances.Emplace(InTransform);
			InstanceList.InstancesIndices.Emplace(InPointIndex);

			if (OutPointData && OutAttribute)
			{
				OutRanges.SetFromValueRanges(Context.CurrentWriteIndex, InRanges, InPointIndex);

				const FSoftObjectPath MeshPath = InstanceList.DescriptorWrapper.Get<FPCGMeshDescriptorWrapperBase>().GetMeshPath();
				const TSoftObjectPtr<UObject> MeshKey(MeshPath);

				PCGMetadataValueKey* OutValueKey = Context.MeshToValueKey.Find(MeshKey);
				if (!OutValueKey)
				{
					const PCGMetadataValueKey TempValueKey = OutAttribute->AddValue(MeshPath.ToString());
					OutValueKey = &Context.MeshToValueKey.Add(MeshKey, TempValueKey);
				}

				check(OutValueKey);

				OutPointData->Metadata->InitializeOnSet(OutRanges.MetadataEntryRange[Context.CurrentWriteIndex]);
				OutAttribute->SetValueFromValueKey(OutRanges.MetadataEntryRange[Context.CurrentWriteIndex], *OutValueKey);

				if (Settings->bApplyMeshBoundsToPoints)
				{
					// Skipped points are not in the output, so a point is not at its input index there.
					Context.MeshToOutPoints.FindOrAdd(MeshKey).FindOrAdd(OutPointData).Emplace(Context.CurrentWriteIndex);
				}

				++Context.CurrentWriteIndex;
			}
		}

		// Check if we should stop here and continue in a subsequent call
		if (CurrentPointIndex - LastCheckpointIndex >= TimeSlicingCheckFrequency)
		{
			if (Context.ShouldStop())
			{
				break;
			}
			else
			{
				LastCheckpointIndex = CurrentPointIndex;
			}
		}
	}

	// @todo_pcg: we should log this only once, not once-per-call, but this requires a change in the context.
	if (bHasInvalidRotations)
	{
		PCGLog::Validation::LogInvalidRotationsSkipped();
	}

	Context.CurrentPointIndex = CurrentPointIndex;

	if (CurrentPointIndex < InPointData->GetNumPoints())
	{
		return false;
	}

	if (OutPointData)
	{
		OutPointData->SetNumPoints(Context.CurrentWriteIndex);
	}

	// Collapse to OutMeshInstances
	for (TPair<PCGMetadataValueKey, FPCGInstancesAndWeights>& Entry : CategoryEntryToInstancesAndWeights)
	{
		for (TArray<FPCGMeshInstanceList>& PickedMeshInstances : Entry.Value.MeshInstances)
		{
			for (FPCGMeshInstanceList& PickedMeshInstanceEntry : PickedMeshInstances)
			{
				OutMeshInstances.Emplace(MoveTemp(PickedMeshInstanceEntry));
			}
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
