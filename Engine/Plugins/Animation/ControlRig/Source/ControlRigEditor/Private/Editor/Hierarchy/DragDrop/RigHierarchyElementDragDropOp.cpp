// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigHierarchyElementDragDropOp.h"

#include "Editor/Hierarchy/Widgets/SRigHierarchyTagWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<FRigElementHierarchyDragDropOp> FRigElementHierarchyDragDropOp::New(const TArray<FRigHierarchyKey>& InElements)
{
	TSharedRef<FRigElementHierarchyDragDropOp> Operation = MakeShared<FRigElementHierarchyDragDropOp>();
	Operation->Elements = InElements;
	Operation->Construct();
	return Operation;
}

TSharedPtr<SWidget> FRigElementHierarchyDragDropOp::GetDefaultDecorator() const
{
	return SNew(SBorder)
		.Visibility(EVisibility::Visible)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		[
			SNew(STextBlock)
			.Text(FText::FromString(GetJoinedElementNames()))
			//.Font(FAppStyle::Get().GetFontStyle("FontAwesome.10"))
		];
}

FString FRigElementHierarchyDragDropOp::GetJoinedElementNames() const
{
	TArray<FString> ElementNameStrings;
	for (const FRigHierarchyKey& Element: Elements)
	{
		ElementNameStrings.Add(Element.GetName());
	}
	return FString::Join(ElementNameStrings, TEXT(","));
}

bool FRigElementHierarchyDragDropOp::IsDraggingSingleConnector() const
{
	if(Elements.Num() == 1)
	{
		if(Elements[0].IsElement())
		{
			return Elements[0].GetElement().Type == ERigElementType::Connector;
		}
	}
	return false;
}

bool FRigElementHierarchyDragDropOp::IsDraggingSingleSocket() const
{
	if(Elements.Num() == 1)
	{
		if(Elements[0].IsElement())
		{
			return Elements[0].GetElement().Type == ERigElementType::Socket;
		}
	}
	return false;
}
