// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshSelectors/PCGAnimBankMeshSelectorWeighted.h"

#include "Data/PCGPointData.h"
#include "Data/PCGSpatialData.h"
#include "Elements/PCGAnimBankMeshSpawner.h"
#include "Elements/PCGAnimBankMeshSpawnerContext.h"
#include "Helpers/PCGBlueprintHelpers.h"
#include "MeshSelectors/PCGAnimBankMeshSelectorBase.h"

#include "Animation/AnimBank.h"
#include "Math/RandomStream.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGAnimBankMeshSelectorWeighted)

#define LOCTEXT_NAMESPACE "PCGAnimBankMeshSelectorWeighted"

namespace PCGAnimBankMeshSelectorWeighted
{
	FPCGAnimBankMeshInstanceList& GetInstanceList(
		TArray<FPCGAnimBankMeshInstanceList>& InstanceLists,
		bool bUseMaterialOverrides,
		const TArray<TSoftObjectPtr<UMaterialInterface>>& InMaterialOverrides,
		bool bInReverseCulling,
		const UPCGPointData* InPointData)
	{
		check(InstanceLists.Num() > 0);

#if 0 // AB-TODO
		// First look through previously existing values - note that we scope this to prevent issues with the 0 index access which might become invalid below
		{
			const TArray<TSoftObjectPtr<UMaterialInterface>>& MaterialOverrides = (bUseMaterialOverrides ? InMaterialOverrides : InstanceLists[0].Descriptor.OverrideMaterials);
			for (FPCGAnimBankMeshInstanceList& InstanceList : InstanceLists)
			{
				if (InstanceList.Descriptor.bReverseCulling == bInReverseCulling &&
					InstanceList.Descriptor.OverrideMaterials == MaterialOverrides)
				{
					return InstanceList;
				}
			}
		}
#endif

		FPCGAnimBankMeshInstanceList& NewInstanceList = InstanceLists.Emplace_GetRef();
		NewInstanceList.Descriptor = InstanceLists[0].Descriptor;
		// AB-TODO: NewInstanceList.Descriptor.bReverseCulling = bInReverseCulling;
		NewInstanceList.PointData = InPointData;

		if (bUseMaterialOverrides)
		{
			// AB-TODO: NewInstanceList.Descriptor.OverrideMaterials = InMaterialOverrides;
		}

		return NewInstanceList;
	}
}

FPCGAnimBankMeshSelectorWeightedEntry::FPCGAnimBankMeshSelectorWeightedEntry(TSoftObjectPtr<USkinnedAsset> InMesh, const TArray<FSoftAnimBankItem>& InBankItems, int32 InWeight)
	: Weight(InWeight)
{
	Descriptor.SkinnedAsset = InMesh;
#if WITH_EDITOR
	DisplayName = InMesh.ToSoftObjectPath().GetAssetFName();
#endif // WITH_EDITOR
}

bool UPCGAnimBankMeshSelectorWeighted::SelectInstances(
	FPCGAnimBankMeshSpawnerContext& Context,
	const UPCGAnimBankMeshSpawnerSettings* Settings, 
	const UPCGPointData* InPointData,
	TArray<FPCGAnimBankMeshInstanceList>& OutMeshInstances,
	UPCGPointData* OutPointData) const
{
	if (!InPointData)
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("MissingInputData", "Missing input data"));
		return true;
	}

	TArray<TArray<FPCGAnimBankMeshInstanceList>>& MeshInstances = Context.WeightedMeshInstances;
	TArray<int>& CumulativeWeights = Context.CumulativeWeights;

	// TODO: Remove this log once the other selection modes are available
	if (!Settings->AnimBankMeshComponentPropertyOverrides.IsEmpty())
	{
		PCGE_LOG_C(Log, LogOnly, &Context, LOCTEXT("AttributeToPropertyOverrideUnavailable", "Attribute to Property Overrides are only currently available with the 'By Attribute' Selector"));
	}

	// Setup
	if (Context.CurrentPointIndex == 0)
	{
		int TotalWeight = 0;

		// Prepare common mesh setups which we will use as a kind of map
		for (const FPCGAnimBankMeshSelectorWeightedEntry& Entry : MeshEntries)
		{
			if (Entry.Weight <= 0)
			{
				PCGE_LOG_C(Verbose, LogOnly, &Context, LOCTEXT("EntryWithNegativeWeight", "Entry found with weight <= 0"));
				continue;
			}

			TArray<FPCGAnimBankMeshInstanceList>& PickEntry = MeshInstances.Emplace_GetRef();
			FPCGAnimBankMeshInstanceList& MeshInstanceList = PickEntry.Emplace_GetRef(Entry.Descriptor);
			MeshInstanceList.PointData = InPointData;

			TotalWeight += Entry.Weight;
			CumulativeWeights.Add(TotalWeight);
		}

		if (TotalWeight <= 0)
		{
			return true;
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

	TArray<FPCGPoint>* OutPoints = nullptr;
	FPCGMetadataAttribute<FString>* OutAttribute = nullptr;

	if (OutPointData)
	{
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
				OutPoints = &OutPointData->GetMutablePoints();
			}
			else
			{
				PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("AttributeNotFString", "Out attribute is not of valid type FString"));
			}
		}
	}

	// Assign points to entries
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAnimBankMeshSpawnerElement::Execute::SelectEntries);

		int32 CurrentPointIndex = Context.CurrentPointIndex;
		int32 LastCheckpointIndex = CurrentPointIndex;
		constexpr int32 TimeSlicingCheckFrequency = 1024;
		TMap<TSoftObjectPtr<USkinnedAsset>, PCGMetadataValueKey>& MeshToValueKey = Context.MeshToValueKey;
		const int32 TotalWeight = CumulativeWeights.Last();

		const TArray<FPCGPoint>& Points = InPointData->GetPoints();
		while (CurrentPointIndex < Points.Num())
		{
			const FPCGPoint& Point = Points[CurrentPointIndex++];

			FRandomStream RandomSource = UPCGBlueprintHelpers::GetRandomStreamFromPoint(Point, Settings, Context.SourceComponent.Get());
			const int RandomWeightedPick = RandomSource.RandRange(0, TotalWeight - 1);

			int RandomPick = 0;
			while(RandomPick < MeshInstances.Num() && CumulativeWeights[RandomPick] <= RandomWeightedPick)
			{
				++RandomPick;
			}

			if(RandomPick < MeshInstances.Num())
			{
				const bool bNeedsReverseCulling = (Point.Transform.GetDeterminant() < 0);
				FPCGAnimBankMeshInstanceList& InstanceList = PCGAnimBankMeshSelectorWeighted::GetInstanceList(MeshInstances[RandomPick], bUseAttributeMaterialOverrides, MaterialOverrideHelper.GetMaterialOverrides(Point.MetadataEntry), bNeedsReverseCulling, InPointData);
				InstanceList.Instances.Emplace(Point.Transform);
				InstanceList.InstancesIndices.Emplace(CurrentPointIndex - 1); // - 1 because it is already incremented.


				const TSoftObjectPtr<USkinnedAsset>& Mesh = InstanceList.Descriptor.SkinnedAsset;

				if (OutPointData && OutAttribute)
				{
					FPCGPoint& OutPoint = OutPoints->Add_GetRef(Point);
					PCGMetadataValueKey* OutValueKey = MeshToValueKey.Find(Mesh);
					if (!OutValueKey)
					{
						PCGMetadataValueKey ValueKey = OutAttribute->AddValue(Mesh.ToSoftObjectPath().ToString());
						OutValueKey = &MeshToValueKey.Add(Mesh, ValueKey);
					}

					check(OutValueKey);

					OutPointData->Metadata->InitializeOnSet(OutPoint.MetadataEntry);
					OutAttribute->SetValueFromValueKey(OutPoint.MetadataEntry, *OutValueKey);

					if (Settings->bApplyMeshBoundsToPoints)
					{
						TArray<int32>& PointIndices = Context.MeshToOutPoints.FindOrAdd(Mesh).FindOrAdd(OutPointData);
						// CurrentPointIndex - 1, because CurrentPointIndex is incremented at the beginning of the loop
						PointIndices.Emplace(CurrentPointIndex - 1);
					}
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

		Context.CurrentPointIndex = CurrentPointIndex;
	}

	if (Context.CurrentPointIndex == InPointData->GetPoints().Num())
	{
		// Finally, collapse to OutMeshInstances
		for (TArray<FPCGAnimBankMeshInstanceList>& PickedMeshInstances : MeshInstances)
		{
			for (FPCGAnimBankMeshInstanceList& PickedMeshInstanceEntry : PickedMeshInstances)
			{
				OutMeshInstances.Emplace(MoveTemp(PickedMeshInstanceEntry));
			}
		}

		return true;
	}
	else
	{
		return false;
	}
}

void UPCGAnimBankMeshSelectorWeighted::PostLoad()
{
	Super::PostLoad();

	for (FPCGAnimBankMeshSelectorWeightedEntry& Entry : MeshEntries)
	{
		// TODO: Remove if/when FBodyInstance is updated or replaced
		// Necessary to update the collision Response Container from the Response Array
		Entry.Descriptor.PostLoadFixup(this);
	}

#if WITH_EDITOR
	RefreshDisplayNames();
#endif // WITH_EDITOR
}

void UPCGAnimBankMeshSelectorWeighted::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

#if WITH_EDITOR
	RefreshDisplayNames();
#endif // WITH_EDITOR
}

void UPCGAnimBankMeshSelectorWeighted::PostEditImport()
{
	Super::PostEditImport();

#if WITH_EDITOR
	RefreshDisplayNames();
#endif // WITH_EDITOR
}

#if WITH_EDITOR
void UPCGAnimBankMeshSelectorWeighted::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FPCGSoftAnimBankMeshComponentDescriptor, SkinnedAsset))
	{
		RefreshDisplayNames();
	}
}

void UPCGAnimBankMeshSelectorWeighted::RefreshDisplayNames()
{
	for (FPCGAnimBankMeshSelectorWeightedEntry& Entry : MeshEntries)
	{
		Entry.DisplayName = Entry.Descriptor.SkinnedAsset.ToSoftObjectPath().GetAssetFName();
	}
}
#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
