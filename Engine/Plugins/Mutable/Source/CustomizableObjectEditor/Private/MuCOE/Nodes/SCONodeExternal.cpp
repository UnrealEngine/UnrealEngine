// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCONodeExternal.h"

#include "CONodeExternal.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


void SCONodeExternal::Construct(const FArguments& InArgs, UEdGraphNode* InGraphNode)
{
	GraphNode = InGraphNode;
	
	UpdateGraphNode();
}


void SCONodeExternal::CreateBelowPinControls(TSharedPtr<SVerticalBox> MainBox)
{
	SCustomizableObjectNode::CreateBelowPinControls(MainBox);

	if (const UCONodeExternal* Node = Cast<UCONodeExternal>(GraphNode))
	{
		if (!Node->OperationInstancedStruct.IsValid())
		{
			MainBox->AddSlot()
			.Padding(FMargin(0.0, 2.0, 0.0, 0.0))
			.AutoHeight()
			[
				SNew(SErrorText)
				.BackgroundColor(FAppStyle::GetColor("ErrorReporting.BackgroundColor"))
				.ErrorText(LOCTEXT("SCONodeExternal_NotLoaded", "NOT LOADED"))
			];
		}
	}
}


#undef LOCTEXT_NAMESPACE

