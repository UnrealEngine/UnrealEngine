// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"

#include "PCGElement.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "MeshSelectors/PCGMeshDescriptorOverrides.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTraits.h"
#include "Metadata/PCGMetadataPartitionCommon.h"
#include "Metadata/PCGObjectPropertyOverride.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Utils/PCGLogErrors.h"

#include "Algo/AnyOf.h"
#include "StructUtils/InstancedStruct.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSelectorByAttributeStruct)

#define LOCTEXT_NAMESPACE "PCGMeshSelectorByAttributeStruct"

namespace PCGMeshSelectorByAttributeStruct
{
	/**
	 * Partitions InPointData on the attributes feeding the descriptor's overridable properties, then fills
	 * Context.OverriddenDescriptors with one copy of the template per partition, with the overrides applied.
	 */
	void BuildOverriddenDescriptors(
		FPCGMeshSpawnerContextBase& Context,
		const TInstancedStruct<FPCGMeshDescriptorWrapperBase>& InTemplateDescriptor,
		const TArray<FPCGObjectPropertyOverrideDescription>& InPropertyOverrides,
		const FPCGAttributePropertyInputSelector& InMeshAttributeSelector,
		const UPCGBasePointData* InPointData,
		bool bInSilenceOverrideAttributeNotFoundErrors)
	{
		const FPCGMeshDescriptorWrapperBase& TemplateWrapper = InTemplateDescriptor.Get<FPCGMeshDescriptorWrapperBase>();

		TArray<FPCGObjectPropertyOverrideDescription> PropertyOverrides = InPropertyOverrides;
		const FString MeshPropertyString = TemplateWrapper.GetMeshPropertyName().ToString();

		// Add the mesh override to the list only if it isn't already provided.
		if (!Algo::AnyOf(PropertyOverrides, [&MeshPropertyString](const FPCGObjectPropertyOverrideDescription& PropertyOverride) { return PropertyOverride.PropertyTarget == MeshPropertyString; }))
		{
			PropertyOverrides.Emplace(InMeshAttributeSelector, MeshPropertyString);
		}

		FPCGMeshDescriptorOverrides Overrides;
		Overrides.Initialize(TemplateWrapper, PropertyOverrides, InPointData, &Context);

		// Validate all the selectors are actual descriptor properties
		TArray<FPCGAttributePropertySelector> ValidSelectorOverrides = Overrides.GetInputSelectors();

		// Remove all overrides that target data-level specifically
		// @todo_pcg: warning - there`s an assumption that the override attributes aren't global attributes, which we really need to change.
		for (int32 SelectorIndex = ValidSelectorOverrides.Num() - 1; SelectorIndex >= 0; --SelectorIndex)
		{
			if (InPointData->GetMetadataDomainIDFromSelector(ValidSelectorOverrides[SelectorIndex]) == PCGMetadataDomainID::Data)
			{
				ValidSelectorOverrides.RemoveAt(SelectorIndex, EAllowShrinking::No);
			}
		}

		// If there are valid overrides, partition the points on those attributes so that an instance can be created for each
		if (!ValidSelectorOverrides.IsEmpty())
		{
			Context.AttributeOverridePartition = PCGMetadataPartitionCommon::AttributeGenericPartition(InPointData, ValidSelectorOverrides, &Context, bInSilenceOverrideAttributeNotFoundErrors);
		}

		// When there is nothing to partition on, create a single partition containing all points so the template descriptor is used for every instance.
		if (Context.AttributeOverridePartition.IsEmpty())
		{
			const int32 NumPoints = InPointData->GetNumPoints();

			TArray<int32>& SinglePartition = Context.AttributeOverridePartition.Emplace_GetRef();
			SinglePartition.Reserve(NumPoints);
			for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
			{
				SinglePartition.Add(PointIndex);
			}
		}

		// Set the descriptors to match the partition count, each seeded from the template.
		Context.OverriddenDescriptors.Reset();
		Context.OverriddenDescriptors.Reserve(Context.AttributeOverridePartition.Num());
		for (int32 PartitionIndex = 0; PartitionIndex < Context.AttributeOverridePartition.Num(); ++PartitionIndex)
		{
			TInstancedStruct<FPCGMeshDescriptorWrapperBase>& Holder = Context.OverriddenDescriptors.Emplace_GetRef(InTemplateDescriptor);

			// If partition is empty (which can happen, esp. for the default partition on the default value), we'll just skip it here.
			if (Context.AttributeOverridePartition[PartitionIndex].IsEmpty() || ValidSelectorOverrides.IsEmpty())
			{
				continue;
			}

			// Since they are already partitioned and identical, we can just use the value on the first point
			const int32 AnyPointIndexOnThisPartition = Context.AttributeOverridePartition[PartitionIndex][0];
			Overrides.Apply(Holder.GetMutable<FPCGMeshDescriptorWrapperBase>(), AnyPointIndexOnThisPartition);
		}
	}
}

void FPCGMeshSelectorByAttributeStruct::PostLoadFixup(UObject* Owner)
{
	if (FPCGMeshDescriptorWrapperBase* Wrapper = TemplateDescriptor.GetMutablePtr<FPCGMeshDescriptorWrapperBase>())
	{
		Wrapper->PostLoadFixup(Owner);
	}
}

void FPCGMeshSelectorByAttributeStruct::SetDescriptorTypes(const UScriptStruct* InWrapperStruct)
{
	if (InWrapperStruct && TemplateDescriptor.GetScriptStruct() != InWrapperStruct)
	{
		TemplateDescriptor.InitializeAsScriptStruct(InWrapperStruct);
	}
}

bool FPCGMeshSelectorByAttributeStruct::SelectMeshInstances(
	FPCGMeshSpawnerContextBase& Context,
	const UPCGMeshSpawnerSettingsBase* Settings,
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorByAttributeStruct::SelectMeshInstances);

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

	const FPCGAttributePropertyInputSelector MeshAttributeSelector = MeshAttribute.CopyAndFixLast(InPointData);
	const FName MeshAttributeName = MeshAttributeSelector.GetAttributeName();

	if (!InPointData->Metadata->HasAttribute(MeshAttributeName))
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("AttributeNotInMetadata", "Attribute '{0}' is not in the metadata"), FText::FromName(MeshAttributeName)));
		return true;
	}

	const FPCGMetadataAttributeBase* AttributeBase = InPointData->Metadata->GetConstAttribute(MeshAttributeName);
	check(AttributeBase);

	// Validate that the "mesh" attribute is of the right type
	if (!PCG::Private::IsOfTypes<FSoftObjectPath, FString>(AttributeBase->GetTypeId()))
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("AttributeInvalidType", "Attribute '{0}' is not of valid type (must be FString or FSoftObjectPath)"), FText::FromName(MeshAttributeName)));
		return true;
	}

	if (!TemplateDescriptor.GetScriptStruct())
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("NoTemplateDescriptor", "The mesh selector has no template descriptor set."));
		return true;
	}

	const FPCGMeshDescriptorWrapperBase& TemplateWrapper = TemplateDescriptor.Get<FPCGMeshDescriptorWrapperBase>();

	FPCGMeshMaterialOverrideHelper& MaterialOverrideHelper = Context.MaterialOverrideHelper;
	if (!MaterialOverrideHelper.IsInitialized())
	{
		MaterialOverrideHelper.Initialize(Context, bUseAttributeMaterialOverrides, TemplateWrapper.GetOverrideMaterials(), MaterialOverrideAttributes, InPointData->Metadata);
	}

	if (!MaterialOverrideHelper.IsValid())
	{
		return true;
	}

	// The attribute already holds one mesh path per point, so it can go straight to the output pin.
	if (OutPointData && OutPointData->GetNumPoints() == 0)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorByAttributeStruct::SetupOutPointData);

		const int32 NumPoints = InPointData->GetNumPoints();
		OutPointData->SetNumPoints(NumPoints);
		InPointData->CopyPointsTo(OutPointData, 0, 0, NumPoints);

		OutPointData->Metadata->DeleteAttribute(Settings->OutAttributeName);
		OutPointData->Metadata->CopyAttribute(InPointData->Metadata, MeshAttributeName, Settings->OutAttributeName);
	}

	if (!Context.bAnimSelectionExtracted)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorByAttributeStruct::ExtractAnimSelection);

		Context.bAnimSelectionExtracted = true;

		const FPCGAttributePropertyInputSelector SequenceSelector = SequenceIndexAttribute.CopyAndFixLast(InPointData);
		const FName SequenceAttributeName = SequenceSelector.GetAttributeName();

		if (SequenceAttributeName != NAME_None && InPointData->Metadata->HasAttribute(SequenceAttributeName))
		{
			if (!PCGAttributeAccessorHelpers::ExtractAllValues(InPointData, SequenceSelector, Context.PointAnimationValues, &Context))
			{
				Context.PointAnimationValues.Reset();
			}
		}

		// Check if we're out of time this frame.
		if (Context.ShouldStop())
		{
			return false;
		}
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorByAttributeStruct::SelectEntries);

	if (!Context.bPartitionDone)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorByAttributeStruct::SelectEntries::BuildingPartition);

		PCGMeshSelectorByAttributeStruct::BuildOverriddenDescriptors(Context, TemplateDescriptor, Settings->ComponentPropertyOverrides, MeshAttributeSelector, InPointData, Settings->bSilenceOverrideAttributeNotFoundErrors);

		// Given partitioning is expensive, check if we're out of time for this frame
		Context.bPartitionDone = true;
		if (Context.ShouldStop())
		{
			return false;
		}
	}

	// Assign points to entries
	int32 CurrentPartitionIndex = Context.CurrentPointIndex; // misnomer but we're reusing another concept from the context
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorByAttributeStruct::SelectEntries::PushingPointsToInstanceLists);

		const TConstPCGValueRange<FTransform> InTransformRange = InPointData->GetConstTransformValueRange();
		const TConstPCGValueRange<int64> InMetadataEntryRange = InPointData->GetConstMetadataEntryValueRange();

		// Splitting mirrored instances off only pays for itself when the family can put them on their own component.
		const bool bSplitMirroredInstances = TemplateWrapper.NeedsSeparateComponentForMirroredInstances();

		// TODO: Revisit this when attribute partitioning is returned in a more optimized form
		// The partition index is used to assign the point to the correct partition's instance
		while (CurrentPartitionIndex < Context.AttributeOverridePartition.Num())
		{
			const int32 PartitionIndex = CurrentPartitionIndex++;
			TArray<int32>& Partition = Context.AttributeOverridePartition[PartitionIndex];

			// Template for this partition's instance lists.
			const TInstancedStruct<FPCGMeshDescriptorWrapperBase>& PartitionTemplate = Context.OverriddenDescriptors[PartitionIndex];
			const FPCGMeshDescriptorWrapperBase& PartitionWrapper = PartitionTemplate.Get<FPCGMeshDescriptorWrapperBase>();
			const FSoftObjectPath MeshPath = PartitionWrapper.GetMeshPath();

			if (Partition.IsEmpty() || MeshPath.IsNull())
			{
				continue;
			}

			// Setup data for mesh bounds computation
			if (OutPointData && Settings->bApplyMeshBoundsToPoints)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorByAttributeStruct::SelectEntries::PushPointsToApplyMeshBounds);
				TArray<int32>& PointIndices = Context.MeshToOutPoints.FindOrAdd(TSoftObjectPtr<UObject>(MeshPath)).FindOrAdd(OutPointData);
				PointIndices.Append(Partition);
			}

			// Separate the inverse determinant instances so we can push them to a different component.
			TArray<int32> ReverseInstances;
			if (bSplitMirroredInstances)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorByAttributeStruct::SelectEntries::BuildReverseInstances);
				int32 WriteIndex = 0;
				for (int32 ReadIndex = 0; ReadIndex < Partition.Num(); ++ReadIndex)
				{
					const FTransform& InTransform = InTransformRange[Partition[ReadIndex]];
					if (InTransform.GetDeterminant() < 0)
					{
						ReverseInstances.Add(Partition[ReadIndex]);
					}
					else
					{
						if (WriteIndex != ReadIndex)
						{
							Partition[WriteIndex] = Partition[ReadIndex];
						}
						++WriteIndex;
					}
				}

				Partition.SetNum(WriteIndex);
			}

			bool bHasInvalidRotation = false;

			auto AddPointsToInstanceList = [&](const TArray<int32>& PointIndices, bool bReverseTransform)
			{
				auto AddAnimationIndex = [&Context](FPCGMeshInstanceList& InInstanceList, int32 InPointIndex)
				{
					if (!Context.PointAnimationValues.IsEmpty())
					{
						InInstanceList.AnimationIndices.Emplace(Context.PointAnimationValues.IsValidIndex(InPointIndex) ? Context.PointAnimationValues[InPointIndex] : INDEX_NONE);
					}
				};

				if (MaterialOverrideHelper.OverridesMaterials())
				{
					for (int32 PointIndex : PointIndices)
					{
						const FTransform& InTransform = InTransformRange[PointIndex];

						if (!InTransform.IsRotationNormalized())
						{
							bHasInvalidRotation = true;
							continue;
						}

						const int64& InMetadataEntry = InMetadataEntryRange[PointIndex];

						FMeshInstanceVariation Variation;
						Variation.MaterialOverrides = MaterialOverrideHelper.GetMaterialOverrides(InMetadataEntry);
						Variation.DescriptorIndex = PartitionIndex;
						Variation.bReverseCulling = bReverseTransform;

						FPCGMeshInstanceList& InstanceList = GetOrCreateInstanceList(OutMeshInstances, PartitionTemplate, Variation, InPointData);
						InstanceList.Instances.Emplace(InTransform);
						InstanceList.InstancesIndices.Emplace(PointIndex);
						AddAnimationIndex(InstanceList, PointIndex);
					}
				}
				else
				{
					FMeshInstanceVariation Variation;
					Variation.MaterialOverrides = PartitionWrapper.GetOverrideMaterials();
					Variation.DescriptorIndex = PartitionIndex;
					Variation.bReverseCulling = bReverseTransform;

					FPCGMeshInstanceList& InstanceList = GetOrCreateInstanceList(OutMeshInstances, PartitionTemplate, Variation, InPointData);

					check(InstanceList.Instances.Num() == InstanceList.InstancesIndices.Num());
					const int32 InstanceOffset = InstanceList.Instances.Num();
					InstanceList.Instances.Reserve(InstanceOffset + PointIndices.Num());
					InstanceList.InstancesIndices.Reserve(InstanceOffset + PointIndices.Num());

					if (!Context.PointAnimationValues.IsEmpty())
					{
						InstanceList.AnimationIndices.Reserve(InstanceOffset + PointIndices.Num());
					}

					for (int32 PointIndex : PointIndices)
					{
						const FTransform& InTransform = InTransformRange[PointIndex];

						if (!InTransform.IsRotationNormalized())
						{
							bHasInvalidRotation = true;
							continue;
						}

						InstanceList.Instances.Emplace(InTransform);
						InstanceList.InstancesIndices.Emplace(PointIndex);
						AddAnimationIndex(InstanceList, PointIndex);
					}
				}
			};

			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorByAttributeStruct::SelectEntries::AddPointsToInstanceList);
				AddPointsToInstanceList(Partition, /*bReverseTransform=*/false);

				// Skipped when empty, since the no-override branch would otherwise create an instance list holding nothing.
				if (!ReverseInstances.IsEmpty())
				{
					AddPointsToInstanceList(ReverseInstances, /*bReverseTransform=*/true);
				}

				// @todo_pcg: we should log this only once, not once-per-call, but this requires a change in the context.
				if (bHasInvalidRotation)
				{
					PCGLog::Validation::LogInvalidRotationsSkipped();
				}
			}

			if (Context.ShouldStop())
			{
				break;
			}
		}
	}

	Context.CurrentPointIndex = CurrentPartitionIndex; // misnomer, but we're using the same context
	return CurrentPartitionIndex == Context.AttributeOverridePartition.Num();
}

#undef LOCTEXT_NAMESPACE
