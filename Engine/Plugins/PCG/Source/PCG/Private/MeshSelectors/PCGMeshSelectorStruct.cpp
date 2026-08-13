// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshSelectors/PCGMeshSelectorStruct.h"

#include "Data/PCGBasePointData.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"

#include "Algo/Compare.h"
#include "StructUtils/InstancedStruct.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSelectorStruct)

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
