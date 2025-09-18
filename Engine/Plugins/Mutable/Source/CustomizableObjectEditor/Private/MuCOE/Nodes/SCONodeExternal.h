// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SCustomizableObjectNode.h"

class SGraphPin;
class UEdGraphNode;
class UEdGraphPin;


class SCONodeExternal : public SCustomizableObjectNode
{
public:
	SLATE_BEGIN_ARGS(SCONodeExternal) {}
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, UEdGraphNode* InGraphNode);

	// SGraphNode interface
	virtual void CreateBelowPinControls(TSharedPtr<SVerticalBox> MainBox) override;
};
