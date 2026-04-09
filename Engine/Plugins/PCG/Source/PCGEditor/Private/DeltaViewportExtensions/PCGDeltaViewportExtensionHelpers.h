// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UPCGComponent;
struct FPCGSourceDataContainer;

namespace PCG::DeltaViewportExtension
{
	/** Mark the PCG component and its source data container as dirty, then notify the graph editor. */
	void MarkComponentDirty(UPCGComponent* PCGComponent, FPCGSourceDataContainer* DataContainer);
}
