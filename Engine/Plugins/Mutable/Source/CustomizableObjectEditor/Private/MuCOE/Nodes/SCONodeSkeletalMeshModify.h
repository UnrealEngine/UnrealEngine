// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SCustomizableObjectNode.h"


class SGraphPin;
class UEdGraphNode;
class UEdGraphPin;


class SCONodeSkeletalMeshModify : public SCustomizableObjectNode
{
public:
	SLATE_BEGIN_ARGS(SCONodeSkeletalMeshModify) {}
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, UEdGraphNode* InGraphNode);
	
	// SGraphNode interface
	/** Lays out each Material + Slot Identifier pin pair inside its own framed box. */
	virtual void CreatePinWidgets() override;

private:

	/** Background of a Material Slot pin pair box. */
	TUniquePtr<FSlateBrush> PairBackgroundBrush;

	/** Background of a Material Slot pin pair box while hovered. */
	TUniquePtr<FSlateBrush> PairBackgroundHoveredBrush;

	/** Background of the title row of a Material Slot pin pair box. */
	TUniquePtr<FSlateBrush> PairHeaderBrush;
};