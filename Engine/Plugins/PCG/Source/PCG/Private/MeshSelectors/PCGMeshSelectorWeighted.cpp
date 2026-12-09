// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGMeshSelectorWeighted.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGSpatialData.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Helpers/PCGHelpers.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"

#include "Engine/StaticMesh.h"
#include "Math/RandomStream.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSelectorWeighted)

#define LOCTEXT_NAMESPACE "PCGMeshSelectorWeighted"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

namespace PCGMeshSelectorWeighted
{
	FPCGMeshInstanceList& GetInstanceList(
		TArray<FPCGMeshInstanceList>& InstanceLists,
		bool bUseMaterialOverrides,
		const TArray<TSoftObjectPtr<UMaterialInterface>>& InMaterialOverrides,
		bool bInReverseCulling,
		const UPCGBasePointData* InPointData)
	{
		check(InstanceLists.Num() > 0);

		// First look through previously existing values - note that we scope this to prevent issues with the 0 index access which might become invalid below
		{
			const TArray<TSoftObjectPtr<UMaterialInterface>>& MaterialOverrides = (bUseMaterialOverrides ? InMaterialOverrides : InstanceLists[0].GetDescriptor<FPCGStaticMeshDescriptorWrapper>().OverrideMaterials);
			for (FPCGMeshInstanceList& InstanceList : InstanceLists)
			{
				const FPCGSoftISMComponentDescriptor& ExistingDescriptor = InstanceList.GetDescriptor<FPCGStaticMeshDescriptorWrapper>();
				if (ExistingDescriptor.bReverseCulling == bInReverseCulling &&
					ExistingDescriptor.OverrideMaterials == MaterialOverrides)
				{
					return InstanceList;
				}
			}
		}

		const FPCGSoftISMComponentDescriptor TemplateDescriptor = InstanceLists[0].GetDescriptor<FPCGStaticMeshDescriptorWrapper>();
		FPCGMeshInstanceList& NewInstanceList = InstanceLists.Emplace_GetRef(TemplateDescriptor);
		FPCGSoftISMComponentDescriptor& NewDescriptor = NewInstanceList.GetMutableDescriptor<FPCGStaticMeshDescriptorWrapper>();
		NewDescriptor.bReverseCulling = bInReverseCulling;
		NewInstanceList.PointData = InPointData;

		if (bUseMaterialOverrides)
		{
			NewDescriptor.OverrideMaterials = InMaterialOverrides;
		}

		return NewInstanceList;
	}
}

FPCGMeshSelectorWeightedEntry::FPCGMeshSelectorWeightedEntry(TSoftObjectPtr<UStaticMesh> InMesh, int InWeight)
	: Weight(InWeight)
{
	Descriptor.StaticMesh = InMesh;
#if WITH_EDITOR
	DisplayName = InMesh.ToSoftObjectPath().GetAssetFName();
#endif // WITH_EDITOR
}

#if WITH_EDITOR
void FPCGMeshSelectorWeightedEntry::ApplyDeprecation()
{
	if (!Mesh_DEPRECATED.IsNull() ||
		bOverrideCollisionProfile_DEPRECATED ||
		CollisionProfile_DEPRECATED.Name != UCollisionProfile::NoCollision_ProfileName ||
		bOverrideMaterials_DEPRECATED ||
		MaterialOverrides_DEPRECATED.Num() > 0 ||
		CullStartDistance_DEPRECATED != 0 ||
		CullEndDistance_DEPRECATED != 0 ||
		WorldPositionOffsetDisableDistance_DEPRECATED != 0)
	{
		Descriptor.StaticMesh = Mesh_DEPRECATED;
		
		if (bOverrideCollisionProfile_DEPRECATED)
		{
			Descriptor.bUseDefaultCollision = false;
			Descriptor.BodyInstance.SetCollisionProfileName(CollisionProfile_DEPRECATED.Name);
		}
		else
		{
			Descriptor.bUseDefaultCollision = true;
		}

		Descriptor.InstanceStartCullDistance = CullStartDistance_DEPRECATED;
		Descriptor.InstanceEndCullDistance = CullEndDistance_DEPRECATED;
		Descriptor.WorldPositionOffsetDisableDistance = WorldPositionOffsetDisableDistance_DEPRECATED;

		if (bOverrideMaterials_DEPRECATED)
		{
			Descriptor.OverrideMaterials = MaterialOverrides_DEPRECATED;
		}

		Mesh_DEPRECATED.Reset();
		bOverrideCollisionProfile_DEPRECATED = false;
		CollisionProfile_DEPRECATED = UCollisionProfile::NoCollision_ProfileName;
		bOverrideMaterials_DEPRECATED = false;
		MaterialOverrides_DEPRECATED.Reset();
		CullStartDistance_DEPRECATED = 0;
		CullEndDistance_DEPRECATED = 0;		
		WorldPositionOffsetDisableDistance_DEPRECATED = 0;
	}
}
#endif

bool UPCGMeshSelectorWeighted::SelectMeshInstances(
	FPCGStaticMeshSpawnerContext& Context,
	const UPCGStaticMeshSpawnerSettings* Settings, 
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData) const
{
	if (!InPointData)
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("MissingInputData", "Missing input data"));
		return true;
	}

	TArray<TArray<FPCGMeshInstanceList>>& MeshInstances = Context.WeightedMeshInstances;
	TArray<int32>& CumulativeWeights = Context.CumulativeWeights;

	// TODO: Remove this log once the other selection modes are available
	if (!Settings->ComponentPropertyOverrides.IsEmpty())
	{
		PCGE_LOG_C(Log, LogOnly, &Context, LOCTEXT("AttributeToPropertyOverrideUnavailable", "Attribute to Property Overrides are only currently available with the 'By Attribute' Selector"));
	}

	// Setup
	if (Context.CurrentPointIndex == 0)
	{
		int TotalWeight = 0;

		// Prepare common mesh setups which we will use as a kind of map
		for (const FPCGMeshSelectorWeightedEntry& Entry : MeshEntries)
		{
			if (Entry.Weight <= 0)
			{
				PCGE_LOG_C(Verbose, LogOnly, &Context, LOCTEXT("EntryWithNegativeWeight", "Entry found with weight <= 0"));
				continue;
			}

			TArray<FPCGMeshInstanceList>& PickEntry = MeshInstances.Emplace_GetRef();
			FPCGMeshInstanceList& MeshInstanceList = PickEntry.Emplace_GetRef(Entry.Descriptor);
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

	// Assign points to entries
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGStaticMeshSpawnerElement::Execute::SelectEntries);
		
		const FConstPCGPointValueRanges InRanges(InPointData);

		int32 CurrentPointIndex = Context.CurrentPointIndex;
		int32 LastCheckpointIndex = CurrentPointIndex;
		constexpr int32 TimeSlicingCheckFrequency = 1024;
		TMap<TSoftObjectPtr<UObject>, PCGMetadataValueKey>& MeshToValueKey = Context.MeshToValueKey;
		const int32 TotalWeight = CumulativeWeights.Last();
		bool bHasInvalidRotations = false;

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
			
			FRandomStream RandomSource = PCGHelpers::GetRandomStreamFromSeed(InSeed, Settings, Context.ExecutionSource.Get());
			const int RandomWeightedPick = RandomSource.RandRange(0, TotalWeight - 1);

			int RandomPick = 0;
			while(RandomPick < MeshInstances.Num() && CumulativeWeights[RandomPick] <= RandomWeightedPick)
			{
				++RandomPick;
			}

			if(RandomPick < MeshInstances.Num())
			{
				const bool bNeedsReverseCulling = (InTransform.GetDeterminant() < 0);
				FPCGMeshInstanceList& InstanceList = PCGMeshSelectorWeighted::GetInstanceList(MeshInstances[RandomPick], bUseAttributeMaterialOverrides, MaterialOverrideHelper.GetMaterialOverrides(InMetadataEntry), bNeedsReverseCulling, InPointData);
				InstanceList.Instances.Emplace(InTransform);
				InstanceList.InstancesIndices.Emplace(CurrentPointIndex - 1); // - 1 because it is already incremented.

				if (OutPointData && OutAttribute)
				{
					OutRanges.SetFromValueRanges(Context.CurrentWriteIndex, InRanges, InPointIndex);

					const TSoftObjectPtr<UObject> MeshKey = InstanceList.GetDescriptor<FPCGStaticMeshDescriptorWrapper>().StaticMesh;

					PCGMetadataValueKey* OutValueKey = MeshToValueKey.Find(MeshKey);
					if (!OutValueKey)
					{
						PCGMetadataValueKey ValueKey = OutAttribute->AddValue(MeshKey.ToSoftObjectPath().ToString());
						OutValueKey = &MeshToValueKey.Add(MeshKey, ValueKey);
					}

					check(OutValueKey);

					OutPointData->Metadata->InitializeOnSet(OutRanges.MetadataEntryRange[Context.CurrentWriteIndex]);
					OutAttribute->SetValueFromValueKey(OutRanges.MetadataEntryRange[Context.CurrentWriteIndex], *OutValueKey);

					if (Settings->bApplyMeshBoundsToPoints)
					{
						TArray<int32>& PointIndices = Context.MeshToOutPoints.FindOrAdd(MeshKey).FindOrAdd(OutPointData);
						// Skipped points are not in the output, so a point is not at its input index there.
						PointIndices.Emplace(Context.CurrentWriteIndex);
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
	}

	if (Context.CurrentPointIndex == InPointData->GetNumPoints())
	{
		if (OutPointData)
		{
			OutPointData->SetNumPoints(Context.CurrentWriteIndex);
		}

		// Finally, collapse to OutMeshInstances
		for (TArray<FPCGMeshInstanceList>& PickedMeshInstances : MeshInstances)
		{
			for (FPCGMeshInstanceList& PickedMeshInstanceEntry : PickedMeshInstances)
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

void UPCGMeshSelectorWeighted::PostLoad()
{
	Super::PostLoad();

	for (FPCGMeshSelectorWeightedEntry& Entry : MeshEntries)
	{
#if WITH_EDITOR
		Entry.ApplyDeprecation();
#endif // WITH_EDITOR

		// TODO: Remove if/when FBodyInstance is updated or replaced
		// Necessary to update the collision Response Container from the Response Array
		Entry.Descriptor.PostLoadFixup(this);
	}

#if WITH_EDITOR
	RefreshDisplayNames();
#endif // WITH_EDITOR
}

void UPCGMeshSelectorWeighted::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

#if WITH_EDITOR
	RefreshDisplayNames();
#endif // WITH_EDITOR
}

void UPCGMeshSelectorWeighted::PostEditImport()
{
	Super::PostEditImport();

#if WITH_EDITOR
	RefreshDisplayNames();
#endif // WITH_EDITOR
}

#if WITH_EDITOR
void UPCGMeshSelectorWeighted::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FPCGSoftISMComponentDescriptor, StaticMesh))
	{
		RefreshDisplayNames();
	}
}

void UPCGMeshSelectorWeighted::RefreshDisplayNames()
{
	for (FPCGMeshSelectorWeightedEntry& Entry : MeshEntries)
	{
		Entry.DisplayName = Entry.Descriptor.StaticMesh.ToSoftObjectPath().GetAssetFName();
	}
}
#endif // WITH_EDITOR

bool UPCGMeshSelectorWeighted::MigrateToMeshSelectorStruct(TInstancedStruct<FPCGMeshSelectorStructBase>& OutSelector) const
{
	if (GetClass() != UPCGMeshSelectorWeighted::StaticClass())
	{
		return false;
	}

	FPCGMeshSelectorWeightedStruct Selector;
	Selector.bUseAttributeMaterialOverrides = bUseAttributeMaterialOverrides;
	Selector.MaterialOverrideAttributes = MaterialOverrideAttributes;
	Selector.MeshEntries.Reserve(MeshEntries.Num());

	for (const FPCGMeshSelectorWeightedEntry& LegacyEntry : MeshEntries)
	{
		FPCGMeshSelectorWeightedStructEntry& Entry = Selector.MeshEntries.Emplace_GetRef();
		Entry.Descriptor.InitializeAs<FPCGStaticMeshDescriptorWrapper>(LegacyEntry.Descriptor);
		Entry.Weight = LegacyEntry.Weight;
	}

	OutSelector.InitializeAs<FPCGMeshSelectorWeightedStruct>(MoveTemp(Selector));

	return true;
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE
