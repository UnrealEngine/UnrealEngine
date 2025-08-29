// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantEditorSchema.h"
#include "Nodes/PCGMegaPlantBaseSettings.h"

EPCGElementType UMegaPlantEditorSchema::GetElementTypeFiltering() const
{
	return EPCGElementType::Native;
}

const FPCGGraphEditorCustomization& UMegaPlantEditorSchema::GetGraphEditorCustomization(const UEdGraph* InEdGraph) const
{
	static const FPCGGraphEditorCustomization GraphEditorCustomization
	{
		.bFilterSettings = true,
		.FilteredSettingsTypes =
	{
			UPCGMegaPlantBaseSettings::StaticClass()
		}
	};

	return GraphEditorCustomization;
}
