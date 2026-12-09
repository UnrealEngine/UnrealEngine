// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGMeshSelectorStruct.h"

#include "PCGElement.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Helpers/PCGHelpers.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Utils/PCGLogErrors.h"

#include "Algo/Compare.h"
#include "Math/RandomStream.h"
#include "StructUtils/InstancedStruct.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSelectorStruct)

#define LOCTEXT_NAMESPACE "PCGMeshSelectorStruct"

FPCGMeshInstanceList& FPCGMeshSelectorStructBase::GetOrCreateInstanceList(
	TArray<FPCGMeshInstanceList>& InOutInstanceLists,
	const TInstancedStruct<FPCGMeshDescriptorWrapperBase>& InTemplateDescriptor,
	const FMeshInstanceVariation& InVariation,
	const UPCGBasePointData* InPointData)
{
	const UScriptStruct* WrapperStruct = InTemplateDescriptor.GetScriptStruct();
	const FPCGMeshDescriptorWrapperBase& TemplateWrapper = InTemplateDescriptor.Get<FPCGMeshDescriptorWrapperBase>();
	const FSoftObjectPath MeshPath = TemplateWrapper.GetMeshPath();
	const bool bCompareReverseCulling = TemplateWrapper.NeedsSeparateComponentForMirroredInstances();

	// Try to find an existing instance list that matches InVariation.
	for (FPCGMeshInstanceList& InstanceList : InOutInstanceLists)
	{
		if (InstanceList.DescriptorWrapper.GetScriptStruct() != WrapperStruct ||
			InstanceList.AttributePartitionIndex != InVariation.DescriptorIndex)
		{
			continue;
		}

		const FPCGMeshDescriptorWrapperBase& Wrapper = InstanceList.DescriptorWrapper.Get<FPCGMeshDescriptorWrapperBase>();

		if (Wrapper.GetMeshPath() == MeshPath &&
			Algo::Compare(Wrapper.GetOverrideMaterials(), InVariation.MaterialOverrides) &&
			(!bCompareReverseCulling || Wrapper.GetReverseCulling() == InVariation.bReverseCulling) &&
			Algo::Compare(InstanceList.CustomPrimitiveData, InVariation.CustomPrimitiveData, [](const float LHS, const float RHS) { return FMath::IsNearlyEqual(LHS, RHS); }))
		{
			return InstanceList;
		}
	}

	// No instance list was found matching InVariation, so create a new instance list.
	TInstancedStruct<FPCGMeshDescriptorWrapperBase> NewWrapper = InTemplateDescriptor;
	FPCGMeshDescriptorWrapperBase& NewWrapperRef = NewWrapper.GetMutable<FPCGMeshDescriptorWrapperBase>();

	NewWrapperRef.SetOverrideMaterials(InVariation.MaterialOverrides);
	NewWrapperRef.SetReverseCulling(InVariation.bReverseCulling);

	FPCGMeshInstanceList& NewInstanceList = InOutInstanceLists.Emplace_GetRef(NewWrapper);

	NewInstanceList.CustomPrimitiveData.Append(InVariation.CustomPrimitiveData);
	NewInstanceList.AttributePartitionIndex = InVariation.DescriptorIndex;
	NewInstanceList.PointData = InPointData;

	return NewInstanceList;
}

bool FPCGMeshSelectorStructBase::AssignPointsToWeightedPicks(
	FPCGMeshSpawnerContextBase& Context,
	const UPCGMeshSpawnerSettingsBase* Settings,
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData,
	bool bUseAttributeMaterialOverrides)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorStructBase::AssignPointsToWeightedPicks);

	check(Settings && InPointData);

	TArray<TArray<FPCGMeshInstanceList>>& MeshInstances = Context.WeightedMeshInstances;
	const TArray<int32>& CumulativeWeights = Context.CumulativeWeights;

	// Nothing was usable during setup, so there is nothing to place.
	if (CumulativeWeights.IsEmpty())
	{
		return true;
	}

	FPCGMeshMaterialOverrideHelper& MaterialOverrideHelper = Context.MaterialOverrideHelper;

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
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorStructBase::AssignPointsToWeightedPicks::SelectEntries);

		const FConstPCGPointValueRanges InRanges(InPointData);

		int32 CurrentPointIndex = Context.CurrentPointIndex;
		int32 LastCheckpointIndex = CurrentPointIndex;
		constexpr int32 TimeSlicingCheckFrequency = 1024;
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
			const int32 RandomWeightedPick = RandomSource.RandRange(0, TotalWeight - 1);

			int32 RandomPick = 0;
			while (RandomPick < CumulativeWeights.Num() && CumulativeWeights[RandomPick] <= RandomWeightedPick)
			{
				++RandomPick;
			}

			if (RandomPick < CumulativeWeights.Num())
			{
				TArray<FPCGMeshInstanceList>& PickInstances = MeshInstances[RandomPick];
				const TInstancedStruct<FPCGMeshDescriptorWrapperBase>& PickTemplate = PickInstances[0].DescriptorWrapper;

				const FPCGMeshDescriptorWrapperBase& PickWrapper = PickTemplate.Get<FPCGMeshDescriptorWrapperBase>();

				// The instance list is built from the variation, so the descriptor's own materials have to be carried through it
				// to survive. Only the by-attribute path produces materials outside the descriptor.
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
						const PCGMetadataValueKey ValueKey = OutAttribute->AddValue(MeshPath.ToString());
						OutValueKey = &Context.MeshToValueKey.Add(MeshKey, ValueKey);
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
	}

	if (Context.CurrentPointIndex < InPointData->GetNumPoints())
	{
		return false;
	}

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

#undef LOCTEXT_NAMESPACE
