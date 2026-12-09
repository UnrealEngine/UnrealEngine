// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGMeshSelectorSimpleStruct.h"

#include "PCGElement.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSelectorSimpleStruct)

#define LOCTEXT_NAMESPACE "PCGMeshSelectorSimpleStruct"

void FPCGMeshSelectorSimpleStruct::PostLoadFixup(UObject* Owner)
{
	if (FPCGMeshDescriptorWrapperBase* Wrapper = TemplateDescriptor.GetMutablePtr<FPCGMeshDescriptorWrapperBase>())
	{
		Wrapper->PostLoadFixup(Owner);
	}
}

void FPCGMeshSelectorSimpleStruct::SetDescriptorTypes(const UScriptStruct* InWrapperStruct)
{
	if (InWrapperStruct && TemplateDescriptor.GetScriptStruct() != InWrapperStruct)
	{
		TemplateDescriptor.InitializeAsScriptStruct(InWrapperStruct);
	}
}

bool FPCGMeshSelectorSimpleStruct::SelectMeshInstances(
	FPCGMeshSpawnerContextBase& Context,
	const UPCGMeshSpawnerSettingsBase* Settings,
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorSimpleStruct::SelectMeshInstances);

	if (!Settings)
	{
		return true;
	}

	if (!InPointData)
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("MissingInputData", "Missing input data"));
		return true;
	}

	// @todo_pcg: lift this restriction once the descriptor can be partitioned on the override attributes.
	if (!Settings->ComponentPropertyOverrides.IsEmpty())
	{
		PCGE_LOG_C(Log, LogOnly, &Context, LOCTEXT("AttributeToPropertyOverrideUnavailable", "Attribute to Property Overrides are only currently available with the 'By Attribute' Selector"));
	}

	// Setup
	if (Context.CurrentPointIndex == 0)
	{
		const FPCGMeshDescriptorWrapperBase* TemplateDescriptorPtr = TemplateDescriptor.GetPtr<FPCGMeshDescriptorWrapperBase>();
		if (!TemplateDescriptorPtr)
		{
			PCGE_LOG_C(Verbose, LogOnly, &Context, LOCTEXT("NoDescriptor", "Mesh selector has no descriptor"));
			return true;
		}

		TConstArrayView<FSoftObjectPath> MeshesView = Meshes;
		FSoftObjectPath TemplateMesh;
		if (MeshesView.IsEmpty())
		{
			TemplateMesh = TemplateDescriptorPtr->GetMeshPath();
			MeshesView = MakeConstArrayView(&TemplateMesh, 1);
		}

		for (const FSoftObjectPath& MeshPath : MeshesView)
		{
			if (MeshPath.IsNull())
			{
				PCGE_LOG_C(Verbose, LogOnly, &Context, LOCTEXT("EntryWithNoMesh", "Mesh entry found with no mesh set"));
				continue;
			}

			TInstancedStruct<FPCGMeshDescriptorWrapperBase> PickDescriptor = TemplateDescriptor;
			PickDescriptor.GetMutable<FPCGMeshDescriptorWrapperBase>().SetMeshPath(MeshPath);

			TArray<FPCGMeshInstanceList>& PickEntry = Context.WeightedMeshInstances.Emplace_GetRef();
			FPCGMeshInstanceList& MeshInstanceList = PickEntry.Emplace_GetRef(PickDescriptor);
			MeshInstanceList.PointData = InPointData;

			// Every mesh is equally likely, so each takes one unit of weight.
			Context.CumulativeWeights.Add(Context.WeightedMeshInstances.Num());
		}

		if (Context.WeightedMeshInstances.IsEmpty())
		{
			PCGE_LOG_C(Verbose, LogOnly, &Context, LOCTEXT("NoUsableMeshes", "No mesh entry with a mesh set"));
			return true;
		}
	}

	return AssignPointsToWeightedPicks(Context, Settings, InPointData, OutMeshInstances, OutPointData, /*bUseAttributeMaterialOverrides=*/false);
}

#undef LOCTEXT_NAMESPACE
