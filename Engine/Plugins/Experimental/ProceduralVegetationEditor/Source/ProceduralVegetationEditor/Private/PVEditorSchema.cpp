// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVEditorSchema.h"
#include "PCGSubgraph.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/ControlFlow/PCGMultiSelect.h"
#include "Elements/Metadata/PCGMetadataMathsOpElement.h"
#include "Nodes/PVBaseSettings.h"
#include "Nodes/PVPointScatterSettings.h"
#include "Nodes/PVSubgraphSettings.h"

EPCGElementType UPVEditorSchema::GetElementTypeFiltering() const
{
	return EPCGElementType::Native | EPCGElementType::Other;
}

TSubclassOf<UPCGBaseSubgraphSettings> UPVEditorSchema::GetSubgraphSettingsClass() const
{
	return UPVSubgraphSettings::StaticClass();
}

const FPCGGraphEditorCustomization& UPVEditorSchema::GetGraphEditorCustomization(const UEdGraph* InEdGraph) const
{
	static const FPCGGraphEditorCustomization GraphEditorCustomization
	{
		.bFilterSettings = true,
		.FilteredSettingsTypes =
	{
			UPVBaseSettings::StaticClass(),
			UPCGCreateAttributeSetSettings::StaticClass(),
			UPCGMetadataMathsSettings::StaticClass(),
			UPVSubgraphSettings::StaticClass(),
			UPVPointScatterSettings::StaticClass(),
			UPCGMultiSelectSettings::StaticClass()
		}
	};

	return GraphEditorCustomization;
}
