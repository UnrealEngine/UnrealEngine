// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDependencyGraph/RigDependencyConnectionDrawingPolicy.h"
#include "RigDependencyGraph/RigDependencyGraphNode.h"

void FRigDependencyConnectionDrawingPolicy::DetermineWiringStyle(UEdGraphPin* OutputPin, UEdGraphPin* InputPin, /*inout*/ FConnectionParams& Params)
{
	const URigDependencyGraphNode* OutputNode = Cast<URigDependencyGraphNode>(OutputPin->GetOwningNode());
	const URigDependencyGraphNode* InputNode = Cast<URigDependencyGraphNode>(InputPin->GetOwningNode());

	if (OutputNode && InputNode)
	{
		if (OutputNode->GetNodeId().IsElement() && InputNode->GetNodeId().IsElement())
		{
			static const FLinearColor ParentChildWireColor = FLinearColor(FColor::FromHex(TEXT("#AAAAAA")));
			Params.WireColor = ParentChildWireColor;
			Params.WireColor.A = 0.75f;
		}

		const float FadedState = FMath::Min(OutputNode->GetFadedOutState(), InputNode->GetFadedOutState());
		Params.WireColor.A *= FadedState;
	}
}