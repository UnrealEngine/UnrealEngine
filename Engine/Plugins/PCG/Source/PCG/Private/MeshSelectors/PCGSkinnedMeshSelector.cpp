// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshSelectors/PCGSkinnedMeshSelector.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGPointData.h"
#include "Data/PCGSpatialData.h"
#include "Elements/PCGSkinnedMeshSpawner.h"
#include "Elements/PCGSkinnedMeshSpawnerContext.h"
#include "Elements/Metadata/PCGMetadataElementCommon.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "Metadata/PCGObjectPropertyOverride.h"
#include "Metadata/PCGMetadataPartitionCommon.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "StructUtils/InstancedStruct.h"

#include "Algo/AnyOf.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSkinnedMeshSelector)

#define LOCTEXT_NAMESPACE "PCGSkinnedMeshSelector"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

namespace PCGSkinnedMeshSelector
{
	// Returns variation based on mesh, material overrides and reverse culling
	FPCGMeshInstanceList& GetInstanceList(
		TArray<FPCGMeshInstanceList>& InstanceLists,
		const FPCGSoftSkinnedMeshComponentDescriptor& TemplateDescriptor,
		TSoftObjectPtr<USkinnedAsset> Asset,
		const TArray<TSoftObjectPtr<UMaterialInterface>>& MaterialOverrides,
		bool bReverseCulling,
		const UPCGBasePointData* InPointData,
		const int AttributePartitionIndex = INDEX_NONE)
	{
		for (FPCGMeshInstanceList& InstanceList : InstanceLists)
		{
			const FPCGSoftSkinnedMeshComponentDescriptor& Descriptor = InstanceList.GetDescriptor<FPCGSkinnedMeshDescriptorWrapper>();

			if (Descriptor.SkinnedAsset == Asset &&
				// TODO: Descriptor.bReverseCulling == bReverseCulling &&
				Descriptor.OverrideMaterials == MaterialOverrides &&
				InstanceList.AttributePartitionIndex == AttributePartitionIndex)
			{
				return InstanceList;
			}
		}

		FPCGMeshInstanceList& NewInstanceList = InstanceLists.Emplace_GetRef(TemplateDescriptor);

		FPCGSoftSkinnedMeshComponentDescriptor& NewDescriptor = NewInstanceList.GetMutableDescriptor<FPCGSkinnedMeshDescriptorWrapper>();
		NewDescriptor.SkinnedAsset = Asset;
		NewDescriptor.OverrideMaterials = MaterialOverrides;
		// TODO: NewDescriptor.bReverseCulling = bReverseCulling;

		NewInstanceList.AttributePartitionIndex = AttributePartitionIndex;
		NewInstanceList.PointData = InPointData;

		return NewInstanceList;
	}
}

void UPCGSkinnedMeshSelector::PostLoad()
{
	Super::PostLoad();

	// TODO: Remove if/when FBodyInstance is updated or replaced
	// Necessary to update the collision Response Container from the Response Array
	TemplateDescriptor.PostLoadFixup(this);
}

bool UPCGSkinnedMeshSelector::SelectMeshInstances(
	FPCGSkinnedMeshSpawnerContext& Context,
	const UPCGSkinnedMeshSpawnerSettings* Settings,
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSkinnedMeshSelector::SelectMeshInstances);

	if (!InPointData)
	{
		PCGLog::InputOutput::LogInvalidInputDataError(&Context);
		return true;
	}

	if (!InPointData->Metadata)
	{
		PCGLog::Metadata::LogInvalidMetadata(&Context);
		return true;
	}

	const FPCGAttributePropertyInputSelector MeshAttributeSelector = MeshAttribute.CopyAndFixLast(InPointData);
	const FName MeshAttributeName = MeshAttributeSelector.GetAttributeName();

	// If the per-point mesh attribute is not provided, fall back to the template descriptor skinned asset.
	bool bUseMeshAttribute = false;
	if (InPointData->Metadata->HasAttribute(MeshAttributeName))
	{
		const FPCGMetadataAttributeBase* MeshAttributeBase = InPointData->Metadata->GetConstAttribute(MeshAttributeName);
		check(MeshAttributeBase);
		bUseMeshAttribute = PCG::Private::IsOfTypes<FSoftObjectPath, FString>(MeshAttributeBase->GetTypeId());
	}

	if (!bUseMeshAttribute && TemplateDescriptor.SkinnedAsset.IsNull())
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("MeshAttributeInvalidType", "Mesh Attribute '{0}' is not a valid mesh attribute (must be FString or FSoftObjectPath), and no Skinned Asset is set on the mesh selector descriptor."), FText::FromName(MeshAttributeName)));
		return true;
	}

	FPCGMeshMaterialOverrideHelper& MaterialOverrideHelper = Context.MaterialOverrideHelper;
	if (!MaterialOverrideHelper.IsInitialized())
	{
		MaterialOverrideHelper.Initialize(Context, bUseAttributeMaterialOverrides, {} /*TemplateDescriptor.OverrideMaterials*/, MaterialOverrideAttributes, InPointData->Metadata);
	}

	if (!MaterialOverrideHelper.IsValid())
	{
		return true;
	}

	// ByAttribute takes in SoftObjectPaths per point in the metadata, so we can pass those directly into the outgoing pin if it exists
	if (Context.CurrentPointIndex == 0 && OutPointData)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshSelector::SetupOutPointData);

		const int32 NumPoints = InPointData->GetNumPoints();
		OutPointData->SetNumPoints(NumPoints);
		InPointData->CopyPointsTo(OutPointData, 0, 0, NumPoints);
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSkinnedMeshSelector::SelectEntries);

	if (!Context.bPartitionDone)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSkinnedMeshSelector::SelectEntries::BuildingPartition);

		TArray<FPCGObjectPropertyOverrideDescription> PropertyOverrides = Settings->ComponentPropertyOverrides;
		const FString SkinnedAssetPropertyString = GET_MEMBER_NAME_CHECKED(FPCGSoftSkinnedMeshComponentDescriptor, SkinnedAsset).ToString();

		// Add the skinned asset override to the list only if we have a valid per-point mesh attribute and it isn't already provided.
		if (bUseMeshAttribute && !Algo::AnyOf(PropertyOverrides, [&SkinnedAssetPropertyString](const FPCGObjectPropertyOverrideDescription& PropertyOverride) { return PropertyOverride.PropertyTarget == SkinnedAssetPropertyString; }))
		{
			PropertyOverrides.Emplace(MeshAttribute, SkinnedAssetPropertyString);
		}

		static FPCGSoftSkinnedMeshComponentDescriptor DummyDescriptor{};
		
		// Dummy descriptor, to initialize the overrides and do some validation
		FPCGObjectOverrides Overrides(&DummyDescriptor);
		Overrides.Initialize(PropertyOverrides, &DummyDescriptor, InPointData, &Context);

		// Validate all the selectors are actual FPCGSoftSkinnedMeshComponentDescriptor properties
		TArray<FPCGAttributePropertySelector> ValidSelectorOverrides = Overrides.GetAllInputSelectors();

		// If there are valid overrides, partition the points on those attributes so that an instance can be created for each
		if (!ValidSelectorOverrides.IsEmpty())
		{
			Context.AttributeOverridePartition = PCGMetadataPartitionCommon::AttributeGenericPartition(InPointData, ValidSelectorOverrides, &Context, Settings->bSilenceOverrideAttributeNotFoundErrors);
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
		Context.OverriddenDescriptors.Reserve(Context.AttributeOverridePartition.Num());
		for (int I = 0; I < Context.AttributeOverridePartition.Num(); ++I)
		{
			TInstancedStruct<FPCGMeshDescriptorWrapperBase>& Holder = Context.OverriddenDescriptors.Emplace_GetRef();
			Holder.InitializeAs<FPCGSkinnedMeshDescriptorWrapper>(TemplateDescriptor);

			FPCGSoftSkinnedMeshComponentDescriptor& Descriptor = Holder.GetMutable<FPCGSkinnedMeshDescriptorWrapper>().Descriptor;

			// If partition is empty (which can happen, esp. for the default partition on the default value, we'll just skip it here.
			if (Context.AttributeOverridePartition[I].IsEmpty())
			{
				continue;
			}

			// Map the user's input selectors onto the descriptor.
			if (!ValidSelectorOverrides.IsEmpty())
			{
				// Use the Object Override to map the user's input selector and property to the descriptor
				Overrides.UpdateTemplateObject(&Descriptor);

				// Since they are already partitioned and identical, we can just use the value on the first point
				int32 AnyPointIndexOnThisPartition = Context.AttributeOverridePartition[I][0];
				Overrides.Apply(AnyPointIndexOnThisPartition);
			}
		}

		// Given partitioning is expensive, check if we're out of time for this frame
		Context.bPartitionDone = true;
		if (Context.ShouldStop())
		{
			return false;
		}
	}

	// Assign points to entries
	int32 CurrentPartitionIndex = Context.CurrentPointIndex; // misnomer but we're reusing another concept from the context

	const TConstPCGValueRange<FTransform> InTransformRange = InPointData->GetConstTransformValueRange();
	const TConstPCGValueRange<int64> InMetadataEntryRange = InPointData->GetConstMetadataEntryValueRange();

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSkinnedMeshSelector::SelectEntries::PushingPointsToInstanceLists);

		if (!Context.bAnimSelectionExtracted)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSkinnedMeshSelector::SelectEntries::ExtractAnimSelection);

			Context.bAnimSelectionExtracted = true;

			// Extract the per-point sequence index that selects which animation each instance plays.
			const FPCGAttributePropertyInputSelector SequenceSelector = SequenceIndexAttribute.CopyAndFixLast(InPointData);
			const FName SequenceAttributeName = SequenceSelector.GetAttributeName();

			if (SequenceAttributeName != NAME_None && InPointData->Metadata->HasAttribute(SequenceAttributeName))
			{
				if (!PCGAttributeAccessorHelpers::ExtractAllValues(InPointData, SequenceSelector, Context.PointAnimationValues, &Context))
				{
					Context.PointAnimationValues.Reset();
				}
			}
		}

		// TODO: Revisit this when attribute partitioning is returned in a more optimized form
		// The partition index is used to assign the point to the correct partition's instance
		while (CurrentPartitionIndex < Context.AttributeOverridePartition.Num())
		{
			const int32 PartitionIndex = CurrentPartitionIndex++;
			TArray<int32>& Partition = Context.AttributeOverridePartition[PartitionIndex];
			const FPCGSoftSkinnedMeshComponentDescriptor& CurrentPartitionDescriptor = Context.OverriddenDescriptors[PartitionIndex].Get<FPCGSkinnedMeshDescriptorWrapper>().Descriptor;
			
			if (Partition.IsEmpty() || CurrentPartitionDescriptor.SkinnedAsset.IsNull())
			{
				continue;
			}

			// Setup data for mesh bounds computation
			if (OutPointData && Settings->bApplyMeshBoundsToPoints)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSkinnedMeshSelector::SelectEntries::PushPointsToApplyMeshBounds);
				TArray<int32>& PointIndices = Context.MeshToOutPoints.FindOrAdd(CurrentPartitionDescriptor.SkinnedAsset).FindOrAdd(OutPointData);
				PointIndices.Append(Partition);
			}

			// Separate the inverse determinant instances so we can push them to a different ABM
			TArray<int32> ReverseInstances;
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSkinnedMeshSelector::SelectEntries::BuildReverseInstances);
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

			bool bHasInvalidRotations = false;

			auto AddPointsToInstanceList = [&OutMeshInstances, &CurrentPartitionDescriptor, &Context, &MaterialOverrideHelper, &InTransformRange, &InMetadataEntryRange, &bHasInvalidRotations, PartitionIndex, InPointData](const TArray<int32>& PointIndices, bool bReverseTransform)
			{
				if (MaterialOverrideHelper.OverridesMaterials())
				{
					for (int32 PointIndex : PointIndices)
					{
						const FTransform& InTransform = InTransformRange[PointIndex];

						if (!InTransform.IsRotationNormalized())
						{
							bHasInvalidRotations = true;
							continue;
						}

						const int64 InMetadataEntry = InMetadataEntryRange[PointIndex];
						FPCGMeshInstanceList& InstanceList = PCGSkinnedMeshSelector::GetInstanceList(
							OutMeshInstances,
							CurrentPartitionDescriptor,
							CurrentPartitionDescriptor.SkinnedAsset,
							MaterialOverrideHelper.GetMaterialOverrides(InMetadataEntry),
							bReverseTransform,
							InPointData,
							PartitionIndex
						);

						InstanceList.Instances.Emplace(InTransform);
						InstanceList.InstancesIndices.Emplace(PointIndex);

						// The animation index is the per-point sequence index; INDEX_NONE means no explicit selection.
						InstanceList.AnimationIndices.Emplace(Context.PointAnimationValues.IsValidIndex(PointIndex) ? Context.PointAnimationValues[PointIndex] : INDEX_NONE);
					}
				}
				else
				{
					FPCGMeshInstanceList& InstanceList = PCGSkinnedMeshSelector::GetInstanceList(
						OutMeshInstances,
						CurrentPartitionDescriptor,
						CurrentPartitionDescriptor.SkinnedAsset,
						CurrentPartitionDescriptor.OverrideMaterials,
						bReverseTransform,
						InPointData,
						PartitionIndex
					);

					check(InstanceList.Instances.Num() == InstanceList.InstancesIndices.Num());
					const int32 InstanceOffset = InstanceList.Instances.Num();
					InstanceList.Instances.Reserve(InstanceOffset + PointIndices.Num());
					InstanceList.InstancesIndices.Reserve(InstanceOffset + PointIndices.Num());
					InstanceList.AnimationIndices.Reserve(InstanceOffset + PointIndices.Num());

					for (int32 PointIndex : PointIndices)
					{
						const FTransform& InTransform = InTransformRange[PointIndex];

						if (!InTransform.IsRotationNormalized())
						{
							bHasInvalidRotations = true;
							continue;
						}

						InstanceList.Instances.Emplace(InTransform);
						InstanceList.InstancesIndices.Emplace(PointIndex);

						// The animation index is the per-point sequence index; INDEX_NONE means no explicit selection.
						InstanceList.AnimationIndices.Emplace(Context.PointAnimationValues.IsValidIndex(PointIndex) ? Context.PointAnimationValues[PointIndex] : INDEX_NONE);
					}
				}
			};

			{
				TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSkinnedMeshSelector::SelectEntries::AddPointsToInstanceList);
				AddPointsToInstanceList(Partition, false);
				AddPointsToInstanceList(ReverseInstances, true);

				// @todo_pcg: we should log this only once, not once-per-call, but this requires a change in the context.
				if (bHasInvalidRotations)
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

// deprecated
bool UPCGSkinnedMeshSelector::SelectInstances(
	FPCGSkinnedMeshSpawnerContext& Context,
	const UPCGSkinnedMeshSpawnerSettings* Settings,
	const UPCGPointData* InPointData,
	TArray<FPCGSkinnedMeshInstanceList>& OutMeshInstances,
	UPCGPointData* OutPointData) const
{
	TArray<FPCGMeshInstanceList> MeshInstances;
	const bool bIsDone = SelectMeshInstances(Context, Settings, InPointData, MeshInstances, OutPointData);

	OutMeshInstances.Reserve(OutMeshInstances.Num() + MeshInstances.Num());

	for (const FPCGMeshInstanceList& MeshInstanceList : MeshInstances)
	{
		FPCGSkinnedMeshInstanceList& ConvertedInstanceList = OutMeshInstances.Emplace_GetRef(MeshInstanceList.GetDescriptor<FPCGSkinnedMeshDescriptorWrapper>());
		ConvertedInstanceList.AttributePartitionIndex = MeshInstanceList.AttributePartitionIndex;
		ConvertedInstanceList.PointData = MeshInstanceList.PointData;
		ConvertedInstanceList.InstancePointIndices = MeshInstanceList.InstancesIndices;

		ConvertedInstanceList.Instances.Reserve(MeshInstanceList.Instances.Num());

		for (int32 InstanceIndex = 0; InstanceIndex < MeshInstanceList.Instances.Num(); ++InstanceIndex)
		{
			FPCGSkinnedMeshInstance& Instance = ConvertedInstanceList.Instances.Emplace_GetRef();
			Instance.Transform = MeshInstanceList.Instances[InstanceIndex];
			Instance.AnimationIndex = MeshInstanceList.AnimationIndices.IsValidIndex(InstanceIndex) ? MeshInstanceList.AnimationIndices[InstanceIndex] : INDEX_NONE;
		}
	}

	return bIsDone;
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE
