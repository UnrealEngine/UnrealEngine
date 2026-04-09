// Copyright Epic Games, Inc. All Rights Reserved.

#include "DeltaViewportExtensions/PCGDeltaViewportExtensionHelpers.h"

#include "PCGComponent.h"
#include "PCGGraph.h"
#include "Graph/PCGSourceDataContainer.h"

void PCG::DeltaViewportExtension::MarkComponentDirty(UPCGComponent* PCGComponent, FPCGSourceDataContainer* DataContainer)
{
	DataContainer->MarkDirty();

	if (UPCGGraphInstance* GraphInstance = PCGComponent->GetGraphInstance())
	{
		if (UPCGGraph* Graph = GraphInstance->GetMutablePCGGraph())
		{
			Graph->ForceNotificationForEditor(EPCGChangeType::ExternalModification);
		}
	}
}
