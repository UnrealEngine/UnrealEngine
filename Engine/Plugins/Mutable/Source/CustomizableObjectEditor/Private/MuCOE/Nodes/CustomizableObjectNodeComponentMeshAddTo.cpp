// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeComponentMeshAddTo.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/Nodes/CustomizableObjectNodeComponentMesh.h"


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


void UCustomizableObjectNodeComponentMeshAddTo::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FProperty* PropertyThatChanged = PropertyChangedEvent.Property;
	if (!PropertyThatChanged)
	{
		return;
	}

	if (PropertyThatChanged->GetFName() == GET_MEMBER_NAME_CHECKED(UCustomizableObjectNodeComponentMesh, NumLODs))
	{
		ReconstructNode();
	}
}


FText UCustomizableObjectNodeComponentMeshAddTo::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	FText NodeTitle;
	FFormatNamedArguments Args;
	Args.Add(TEXT("ComponentName"), FText::FromName(ParentComponentName));

	if (TitleType == ENodeTitleType::ListView)
	{
		NodeTitle = LOCTEXT("ComponentMeshAdd", "Add To Mesh Component");
	}
	else if (TitleType == ENodeTitleType::EditableTitle)
	{
		NodeTitle = LOCTEXT("ComponentMeshAdd_Edit", "{ComponentName}");
	}
	else
	{
		NodeTitle = LOCTEXT("ComponentMeshAdd_Title", "{ComponentName}\nAdd To Mesh Component");
	}

	return FText::Format(NodeTitle, Args);
}


void UCustomizableObjectNodeComponentMeshAddTo::OnRenameNode(const FString& NewName)
{
	if (!NewName.IsEmpty())
	{
		ParentComponentName = FName(*NewName);
	}
}


#undef LOCTEXT_NAMESPACE

