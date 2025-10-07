// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshSelectors/PCGMeshSelectorPrimitiveData.h"

#include "Elements/PCGStaticMeshSpawnerContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSelectorPrimitiveData)

#define LOCTEXT_NAMESPACE "PCGMeshSelectorPrimitiveData"

bool UPCGMeshSelectorPrimitiveData::SelectMeshInstances(
	FPCGStaticMeshSpawnerContext& Context,
	const UPCGStaticMeshSpawnerSettings* Settings,
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData) const
{
	// todo_pcg: Currently a stub until CPU support is implemented (possibly implemented via a match and set).
	PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("SelectorGPUOnly", "Primitive selection via primitive data is currently only supported for GPU execution."));
	return true;
}

#undef LOCTEXT_NAMESPACE
