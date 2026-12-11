// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DeltaViewportExtensions/PCGDeltaViewportExtensionHelpers.h"
#include "DeltaViewportExtensions/PCGDeltaViewportExtension.h"

#include "PCGGraph.h"
#include "PCGGraphExecutionStateInterface.h"
#include "Graph/DataOverride/PCGDataOverride.h"
#include "Graph/PCGSourceDataContainer.h"

FPCGDeltaCollection* PCG::DeltaViewportExtension::Helpers::GetMutableCollection(const FPCGDeltaViewportContext& Context)
{
	IPCGGraphExecutionSource* ExecutionSource = Context.ActiveExecutionSource.Get();
	if (!ExecutionSource)
	{
		return nullptr;
	}

	FPCGSourceDataContainer* DataContainer = ExecutionSource->GetExecutionState().GetSourceDataContainer();
	if (!DataContainer)
	{
		return nullptr;
	}

	FSharedStruct SharedStruct = DataContainer->GetMutable<FPCGDeltaCollection>(Context.ActiveStorageKey);
	return SharedStruct.IsValid() ? SharedStruct.GetPtr<FPCGDeltaCollection>() : nullptr;
}

FBox PCG::DeltaViewportExtension::Helpers::MakePointDeltaBounds(IPCGGraphExecutionSource& Source, const FVector& PointLocation, double SpatialTolerance)
{
	// A source with no extent of its own, such as a PCG entity, has bounds that miss its points, and a delta whose bounds miss its point resolves nothing.
	FBox Bounds = Source.GetExecutionState().GetTotalBounds();
	if (!Bounds.IsValid || !Bounds.IsInsideOrOn(PointLocation))
	{
		Bounds += FBox(PointLocation, PointLocation).ExpandBy(SpatialTolerance);
	}

	return Bounds;
}

void PCG::DeltaViewportExtension::Helpers::MarkSourceDirty(IPCGGraphExecutionSource* Source)
{
	if (!Source)
	{
		return;
	}

	IPCGGraphExecutionState& ExecutionState = Source->GetExecutionState();
	if (FPCGSourceDataContainer* DataContainer = ExecutionState.GetSourceDataContainer())
	{
		DataContainer->MarkDirty();
	}

	if (UPCGGraphInstance* GraphInstance = ExecutionState.GetGraphInstance())
	{
		if (UPCGGraph* Graph = GraphInstance->GetMutablePCGGraph())
		{
			Graph->ForceNotificationForEditor(EPCGChangeType::ExternalModification);
		}
	}
}
