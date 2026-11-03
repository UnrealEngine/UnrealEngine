// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGSpatialToolset.h"

#include "PCGEditorSubsystem.h"
#include "PCGToolsetHelpers.h"

UPCGExecuteGraphInstanceAsyncResult* UPCGSpatialToolset::RunPCGInstantGraph(UPCGGraph* Graph, const TMap<FString, FString>& Params)
{
	if (UPCGEditorSubsystem* Subsystem = UE::PCGToolset::Private::GetPCGEditorSubsystem())
	{
		return Subsystem->ExecuteTransientGraphAsync(Graph, Params);
	}

	return {};
}
