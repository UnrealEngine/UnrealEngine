// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"

#include "PCGElement.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "Metadata/PCGMetadata.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSelectorWeightedStruct)

#define LOCTEXT_NAMESPACE "PCGMeshSelectorWeightedStruct"

void FPCGMeshSelectorWeightedStruct::PostLoadFixup(UObject* Owner)
{
	for (FPCGMeshSelectorWeightedStructEntry& Entry : MeshEntries)
	{
		if (FPCGMeshDescriptorWrapperBase* Wrapper = Entry.Descriptor.GetMutablePtr<FPCGMeshDescriptorWrapperBase>())
		{
			Wrapper->PostLoadFixup(Owner);
		}
	}
}

void FPCGMeshSelectorWeightedStruct::SetDescriptorTypes(const UScriptStruct* InWrapperStruct)
{
	for (FPCGMeshSelectorWeightedStructEntry& Entry : MeshEntries)
	{
		if (InWrapperStruct && Entry.Descriptor.GetScriptStruct() != InWrapperStruct)
		{
			Entry.Descriptor.InitializeAsScriptStruct(InWrapperStruct);
		}
	}
}

#if WITH_EDITOR
void FPCGMeshSelectorWeightedStruct::RefreshDisplayNames()
{
	for (FPCGMeshSelectorWeightedStructEntry& Entry : MeshEntries)
	{
		const FPCGMeshDescriptorWrapperBase* Wrapper = Entry.Descriptor.GetPtr<FPCGMeshDescriptorWrapperBase>();
		Entry.DisplayName = Wrapper ? Wrapper->GetMeshPath().GetAssetFName() : NAME_None;
	}
}
#endif // WITH_EDITOR

bool FPCGMeshSelectorWeightedStruct::SelectMeshInstances(
	FPCGMeshSpawnerContextBase& Context,
	const UPCGMeshSpawnerSettingsBase* Settings,
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorWeightedStruct::SelectMeshInstances);

	if (!Settings)
	{
		return true;
	}

	if (!InPointData)
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("MissingInputData", "Missing input data"));
		return true;
	}

	// @todo_pcg: lift this restriction once weighted selection can partition on the override attributes.
	if (!Settings->ComponentPropertyOverrides.IsEmpty())
	{
		PCGE_LOG_C(Log, LogOnly, &Context, LOCTEXT("AttributeToPropertyOverrideUnavailable", "Attribute to Property Overrides are only currently available with the 'By Attribute' Selector"));
	}

	// Setup
	if (Context.CurrentPointIndex == 0)
	{
		int32 TotalWeight = 0;

		for (const FPCGMeshSelectorWeightedStructEntry& Entry : MeshEntries)
		{
			// An entry with no descriptor has nothing to spawn, so it cannot take a share of the weight either.
			if (Entry.Weight <= 0 || !Entry.Descriptor.GetScriptStruct())
			{
				PCGE_LOG_C(Verbose, LogOnly, &Context, LOCTEXT("EntryWithNegativeWeight", "Entry found with weight <= 0"));
				continue;
			}

			TArray<FPCGMeshInstanceList>& PickEntry = Context.WeightedMeshInstances.Emplace_GetRef();
			FPCGMeshInstanceList& MeshInstanceList = PickEntry.Emplace_GetRef(Entry.Descriptor);
			MeshInstanceList.PointData = InPointData;

			TotalWeight += Entry.Weight;
			Context.CumulativeWeights.Add(TotalWeight);
		}

		if (TotalWeight <= 0)
		{
			PCGE_LOG_C(Verbose, LogOnly, &Context, LOCTEXT("NoUsableEntries", "No mesh entry with a descriptor and a weight above zero"));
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

	return AssignPointsToWeightedPicks(Context, Settings, InPointData, OutMeshInstances, OutPointData, bUseAttributeMaterialOverrides);
}

#undef LOCTEXT_NAMESPACE
