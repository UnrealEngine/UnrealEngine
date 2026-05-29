// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyGraphView/StateTreeHierarchyGraphSchema.h"
#include "EdGraph/EdGraphPin.h"

namespace UE::StateTree::Editor::GraphView
{
	FLinearColor UHierarchyGraphSchema::GetPinTypeColor(const FEdGraphPinType& PinType) const
	{
		if (PinType.PinCategory == PC_Link)
		{
			// Blue for hierarchy relationships (parent connections)
			return FLinearColor(0.0f, 0.5f, 1.0f);
		}
		else if (PinType.PinCategory == PC_Transition)
		{
			// Orange/Yellow for transition capability
			return FLinearColor(1.0f, 0.7f, 0.0f);
		}
		return Super::GetPinTypeColor(PinType);
	}
}
