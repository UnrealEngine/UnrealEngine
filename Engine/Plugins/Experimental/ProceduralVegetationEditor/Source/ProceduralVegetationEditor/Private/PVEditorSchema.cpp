// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVEditorSchema.h"

#include "PCGParamData.h"
#include "PCGSubgraph.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/ControlFlow/PCGBranch.h"
#include "Elements/ControlFlow/PCGMultiSelect.h"
#include "Elements/ControlFlow/PCGSwitch.h"
#include "Elements/Metadata/PCGMetadataMathsOpElement.h"
#include "Nodes/PVBaseSettings.h"
#include "Nodes/PVPointScatterSettings.h"
#include "Nodes/PVSubgraphSettings.h"

EPCGElementType UPVEditorSchema::GetElementTypeFiltering() const
{
	return EPCGElementType::Native;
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
			UPCGBranchSettings::StaticClass(),
			UPCGSwitchSettings::StaticClass(),
			UPCGMultiSelectSettings::StaticClass()
		}
	};

	return GraphEditorCustomization;
}
