// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshSelectors/PCGAnimBankMeshSelectorByAttribute.h"

#include "Data/PCGPointData.h"
#include "Data/PCGSpatialData.h"
#include "Elements/PCGAnimBankMeshSpawner.h"
#include "Elements/PCGAnimBankMeshSpawnerContext.h"
#include "Elements/Metadata/PCGMetadataElementCommon.h"
#include "MeshSelectors/PCGAnimBankMeshSelectorBase.h"
#include "Metadata/PCGObjectPropertyOverride.h"
#include "Metadata/PCGMetadataPartitionCommon.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include "Algo/AnyOf.h"
#include "Animation/AnimBank.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGAnimBankMeshSelectorByAttribute)

#define LOCTEXT_NAMESPACE "PCGAnimBankMeshSelectorByAttribute"

namespace PCGAnimBankMeshSelectorAttribute
{
	// Returns variation based on mesh, material overrides and reverse culling
	FPCGAnimBankMeshInstanceList& GetInstanceList(
		TArray<FPCGAnimBankMeshInstanceList>& InstanceLists,
		const FPCGSoftAnimBankMeshComponentDescriptor& TemplateDescriptor,
		TSoftObjectPtr<USkinnedAsset> Asset,
		const TArray<FSoftAnimBankItem>& Items,
		const TArray<TSoftObjectPtr<UMaterialInterface>>& MaterialOverrides,
		bool bReverseCulling,
		const UPCGPointData* InPointData,
		const int AttributePartitionIndex = INDEX_NONE)
	{
		for (FPCGAnimBankMeshInstanceList& InstanceList : InstanceLists)
		{
			if (InstanceList.Descriptor.SkinnedAsset == Asset &&
				InstanceList.Descriptor.BankItems == Items &&
				// GW-TODO: InstanceList.Descriptor.bReverseCulling == bReverseCulling &&
				// GW-TODO: InstanceList.Descriptor.OverrideMaterials == MaterialOverrides &&
				InstanceList.AttributePartitionIndex == AttributePartitionIndex)
			{
				return InstanceList;
			}
		}

		FPCGAnimBankMeshInstanceList& NewInstanceList = InstanceLists.Emplace_GetRef(TemplateDescriptor);
		NewInstanceList.Descriptor.SkinnedAsset = Asset;
		NewInstanceList.Descriptor.BankItems = Items;
		// GW-TODO: NewInstanceList.Descriptor.OverrideMaterials = MaterialOverrides;
		// GW-TODO: NewInstanceList.Descriptor.bReverseCulling = bReverseCulling;
		NewInstanceList.AttributePartitionIndex = AttributePartitionIndex;
		NewInstanceList.PointData = InPointData;

		return NewInstanceList;
	}
}

void UPCGAnimBankMeshSelectorByAttribute::PostLoad()
{
	Super::PostLoad();

	// TODO: Remove if/when FBodyInstance is updated or replaced
	// Necessary to update the collision Response Container from the Response Array
	TemplateDescriptor.PostLoadFixup(this);
}

bool UPCGAnimBankMeshSelectorByAttribute::SelectInstances(
	FPCGAnimBankMeshSpawnerContext& Context,
	const UPCGAnimBankMeshSpawnerSettings* Settings,
	const UPCGPointData* InPointData,
	TArray<FPCGAnimBankMeshInstanceList>& OutMeshInstances,
	UPCGPointData* OutPointData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshSelectorByAttribute::SelectInstances);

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

	if (!InPointData->Metadata->HasAttribute(AttributeName))
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("AttributeNotInMetadata", "Attribute '{0}' is not in the metadata"), FText::FromName(AttributeName)));
		return true;
	}

	const FPCGMetadataAttributeBase* AttributeBase = InPointData->Metadata->GetConstAttribute(AttributeName);
	check(AttributeBase);

	// Validate that the "mesh" attribute is of the right type
	if (!PCG::Private::IsOfTypes<FSoftObjectPath, FString>(AttributeBase->GetTypeId()))
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("AttributeInvalidType", "Attribute '{0}' is not of valid type (must be FString or FSoftObjectPath)"), FText::FromName(AttributeName)));
		return true;
	}

	FPCGMeshMaterialOverrideHelper& MaterialOverrideHelper = Context.MaterialOverrideHelper;
	if (!MaterialOverrideHelper.IsInitialized())
	{
		// GW-TODO: 		MaterialOverrideHelper.Initialize(Context, bUseAttributeMaterialOverrides, TemplateDescriptor.OverrideMaterials, MaterialOverrideAttributes, InPointData->Metadata);
	}

	if (!MaterialOverrideHelper.IsValid())
	{
		return true;
	}

	// ByAttribute takes in SoftObjectPaths per point in the metadata, so we can pass those directly into the outgoing pin if it exists
	if (Context.CurrentPointIndex == 0 && OutPointData)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMeshSelectorByAttribute::SetupOutPointData);
		OutPointData->SetPoints(InPointData->GetPoints());
		OutPointData->Metadata->DeleteAttribute(Settings->OutAttributeName);
		OutPointData->Metadata->CopyAttribute(InPointData->Metadata, AttributeName, Settings->OutAttributeName);
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGAnimBankMeshSelectorByAttribute::SelectEntries);

	if (!Context.bPartitionDone)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UPCGAnimBankMeshSelectorByAttribute::SelectEntries::BuildingPartition);

		TArray<FPCGObjectPropertyOverrideDescription> PropertyOverrides = Settings->AnimBankMeshComponentPropertyOverrides;
		const FString SkinnedAssetPropertyString = GET_MEMBER_NAME_CHECKED(FPCGSoftAnimBankMeshComponentDescriptor, SkinnedAsset).ToString();

		// Add the skinned asset override to the list only if not already provided
		if (!Algo::AnyOf(PropertyOverrides, [&SkinnedAssetPropertyString](const FPCGObjectPropertyOverrideDescription& PropertyOverride) { return PropertyOverride.PropertyTarget == SkinnedAssetPropertyString; }))
		{
			FPCGAttributePropertyInputSelector MeshSelector;
			MeshSelector.SetAttributeName(AttributeName);
			PropertyOverrides.Emplace(MeshSelector, SkinnedAssetPropertyString);
		}

		// Validate all the selectors are actual FPCGSoftAnimBankMeshComponentDescriptor properties
		TArray<FPCGAttributePropertySelector> ValidSelectorOverrides;

		for (const FPCGObjectPropertyOverrideDescription& PropertyOverride : PropertyOverrides)
		{
			if (FPCGSoftAnimBankMeshComponentDescriptor::StaticStruct()->FindPropertyByName(FName(PropertyOverride.PropertyTarget)))
			{
				ValidSelectorOverrides.Emplace_GetRef() = FPCGAttributePropertySelector::CreateFromOtherSelector<FPCGAttributePropertySelector>(PropertyOverride.InputSource);
			}
			else
			{
				PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("OverriddenPropertyNotFound", "Property '{0}' not a valid property with an ISM Descriptor. It will be ignored."), FText::FromString(PropertyOverride.PropertyTarget)));
			}
		}

		// If there are valid overrides, partition the points on those attributes so that an instance can be created for each
		if (!ValidSelectorOverrides.IsEmpty())
		{
			Context.AttributeOverridePartition = PCGMetadataPartitionCommon::AttributeGenericPartition(InPointData, ValidSelectorOverrides, &Context, Settings->bSilenceOverrideAttributeNotFoundErrors);
		}

		// Set the descriptors to match the partition count. Uninitialized, because it will be copied from the template below
		Context.OverriddenDescriptors.Reserve(Context.AttributeOverridePartition.Num());
		for (int I = 0; I < Context.AttributeOverridePartition.Num(); ++I)
		{
			FPCGSoftAnimBankMeshComponentDescriptor& Descriptor = Context.OverriddenDescriptors.Add_GetRef(TemplateDescriptor);

			// If partition is empty (which can happen, esp. for the default partition on the default value, we'll just skip it here.
			if (Context.AttributeOverridePartition[I].IsEmpty())
			{
				continue;
			}

			// Use the Object Override to map the user's input selector and property to the descriptor
			FPCGObjectOverrides Overrides(&Descriptor);
			Overrides.Initialize(PropertyOverrides, &Descriptor, InPointData, &Context);

			// Since they are already partitioned and identical, we can just use the value on the first point
			check(!Context.AttributeOverridePartition[I].IsEmpty());
			int32 AnyPointIndexOnThisPartition = Context.AttributeOverridePartition[I][0];
			Overrides.Apply(AnyPointIndexOnThisPartition);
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
	const TArray<FPCGPoint>& Points = InPointData->GetPoints();
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UPCGAnimBankMeshSelectorByAttribute::SelectEntries::PushingPointsToInstanceLists);

		// TODO: Revisit this when attribute partitioning is returned in a more optimized form
		// The partition index is used to assign the point to the correct partition's instance
		while(CurrentPartitionIndex < Context.AttributeOverridePartition.Num())
		{
			const int32 PartitionIndex = CurrentPartitionIndex++;
			TArray<int32>& Partition = Context.AttributeOverridePartition[PartitionIndex];
			const FPCGSoftAnimBankMeshComponentDescriptor& CurrentPartitionDescriptor = Context.OverriddenDescriptors[PartitionIndex];
			
			if (Partition.IsEmpty() || CurrentPartitionDescriptor.SkinnedAsset.IsNull())
			{
				continue;
			}

			bool bSkip = false;

			for (const FSoftAnimBankItem& BankItem : CurrentPartitionDescriptor.BankItems)
			{
				if (BankItem.BankAsset.IsNull())
				{
					bSkip = true;
					break;
				}
			}

			if (bSkip)
			{
				continue;
			}

			// Setup data for mesh bounds computation
			if (OutPointData && Settings->bApplyMeshBoundsToPoints)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(UPCGAnimBankMeshSelectorByAttribute::SelectEntries::PushPointsToApplyMeshBounds);
				TArray<int32>& PointIndices = Context.MeshToOutPoints.FindOrAdd(CurrentPartitionDescriptor.SkinnedAsset).FindOrAdd(OutPointData);
				PointIndices.Append(Partition);
			}

			// Separate the inverse determinant instances so we can push them to a different ABM
			TArray<int32> ReverseInstances;
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(UPCGAnimBankMeshSelectorByAttribute::SelectEntries::BuildReverseInstances);
				int32 WriteIndex = 0;
				for (int32 ReadIndex = 0; ReadIndex < Partition.Num(); ++ReadIndex)
				{
					const FPCGPoint& Point = Points[Partition[ReadIndex]];
					if (Point.Transform.GetDeterminant() < 0)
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

			auto AddPointsToInstanceList = [&OutMeshInstances, &CurrentPartitionDescriptor, &MaterialOverrideHelper, &Points, PartitionIndex, InPointData](const TArray<int32>& PointIndices, bool bReverseTransform)
			{
				if (MaterialOverrideHelper.OverridesMaterials())
				{
					for (int32 PointIndex = 0; PointIndex < PointIndices.Num(); ++PointIndex)
					{
						const FPCGPoint& Point = Points[PointIndices[PointIndex]];
						FPCGAnimBankMeshInstanceList& InstanceList = PCGAnimBankMeshSelectorAttribute::GetInstanceList(
							OutMeshInstances,
							CurrentPartitionDescriptor,
							CurrentPartitionDescriptor.SkinnedAsset,
							CurrentPartitionDescriptor.BankItems,
							MaterialOverrideHelper.GetMaterialOverrides(Point.MetadataEntry),
							bReverseTransform,
							InPointData,
							PartitionIndex
						);
						InstanceList.Instances.Emplace(Point.Transform);
						InstanceList.InstancesIndices.Emplace(PointIndex);
					}
				}
				else
				{
					TArray<TSoftObjectPtr<UMaterialInterface>> DummyMaterialList;
					FPCGAnimBankMeshInstanceList& InstanceList = PCGAnimBankMeshSelectorAttribute::GetInstanceList(
						OutMeshInstances,
						CurrentPartitionDescriptor,
						CurrentPartitionDescriptor.SkinnedAsset,
						CurrentPartitionDescriptor.BankItems,
						DummyMaterialList,
						bReverseTransform,
						InPointData,
						PartitionIndex
					);

					check(InstanceList.Instances.Num() == InstanceList.InstancesIndices.Num());
					const int32 InstanceOffset = InstanceList.Instances.Num();
					InstanceList.Instances.SetNum(InstanceOffset + PointIndices.Num());
					InstanceList.InstancesIndices.Append(PointIndices);

					for(int32 PointIndex = 0; PointIndex < PointIndices.Num(); ++PointIndex)
					{
						const FPCGPoint& Point = Points[PointIndices[PointIndex]];
						InstanceList.Instances[InstanceOffset + PointIndex] = Point.Transform;
					}
				}
			};

			{
				TRACE_CPUPROFILER_EVENT_SCOPE(UPCGAnimBankMeshSelectorByAttribute::SelectEntries::AddPointsToInstanceList);
				AddPointsToInstanceList(Partition, false);
				AddPointsToInstanceList(ReverseInstances, true);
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
