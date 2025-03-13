// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeComponentMesh.h"

#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/GraphTraversal.h"


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


UCustomizableObjectNodeComponentMesh::UCustomizableObjectNodeComponentMesh()
{
	const FString CVarName = TEXT("r.SkeletalMesh.MinLodQualityLevel");
	const FString ScalabilitySectionName = TEXT("ViewDistanceQuality");
	LODSettings.MinQualityLevelLOD.SetQualityLevelCVarForCooking(*CVarName, *ScalabilitySectionName);
}


void UCustomizableObjectNodeComponentMesh::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FProperty* PropertyThatChanged = PropertyChangedEvent.Property;
	if (!PropertyThatChanged)
	{
		return;
	}

	if (PropertyThatChanged->GetFName() == GET_MEMBER_NAME_CHECKED(UCustomizableObjectNodeComponentMesh, NumLODs))
	{
		LODReductionSettings.SetNum(NumLODs);
		
		ReconstructNode();
	}
}


void UCustomizableObjectNodeComponentMesh::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
{
	Super::BackwardsCompatibleFixup(CustomizableObjectCustomVersion);
	
	if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::ComponentsArray)
	{
		UCustomizableObject* Object = GraphTraversal::GetObject(*this);

		if (FMutableMeshComponentData* Result = Object->GetPrivate()->MutableMeshComponents_DEPRECATED.FindByPredicate([&](const FMutableMeshComponentData& ComponentData)
		{
			return ComponentData.Name == ComponentName;
		}))
		{
			ReferenceSkeletalMesh = Result->ReferenceSkeletalMesh;
		}
	}
}


void UCustomizableObjectNodeComponentMesh::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	const UEdGraphSchema_CustomizableObject* Schema = GetDefault<UEdGraphSchema_CustomizableObject>();

	{
		const FString PinFriendlyName = TEXT("Overlay Material");
		const FString PinName = PinFriendlyName + FString(TEXT("_Input_Pin"));
		UEdGraphPin* OverlayMaterialPin = CustomCreatePin(EGPD_Input, Schema->PC_MaterialAsset, FName(*PinName));
		OverlayMaterialPin->PinFriendlyName = FText::FromString(PinFriendlyName);
		OverlayMaterialPin->bDefaultValueIsIgnored = true;
		OverlayMaterialPin->PinToolTip = "Pin for an Overlay Material from a Table Node";
	}
	
	Super::AllocateDefaultPins(RemapPins);
}


FText UCustomizableObjectNodeComponentMesh::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	FText NodeTitle;
	FFormatNamedArguments Args;
	Args.Add(TEXT("ComponentName"), FText::FromName(ComponentName));

	if (TitleType == ENodeTitleType::ListView)
	{
		NodeTitle = LOCTEXT("Component_Mesh", "Mesh Component");
	}
	else if (TitleType == ENodeTitleType::EditableTitle)
	{
		NodeTitle = LOCTEXT("ComponentMesh_Edit", "{ComponentName}");
	}
	else
	{
		NodeTitle = LOCTEXT("ComponentMesh_Title", "{ComponentName}\nMesh Component");
	}

	return FText::Format(NodeTitle, Args);
}


void UCustomizableObjectNodeComponentMesh::OnRenameNode(const FString& NewName)
{
	if (!NewName.IsEmpty())
	{
		ComponentName = FName(*NewName);
	}
}


TSoftObjectPtr<UMaterialInterface> UCustomizableObjectNodeComponentMesh::GetOverlayMaterial() const
{
	return OverlayMaterial;
}


UEdGraphPin* UCustomizableObjectNodeComponentMesh::GetOverlayMaterialAssetPin() const
{
	const FString PinFriendlyName = TEXT("Overlay Material");
	const FString PinName = PinFriendlyName + FString(TEXT("_Input_Pin"));

	if (UEdGraphPin* Pin = FindPin(PinName))
	{
		return Pin;
	}
	else
	{
		return FindPin(PinFriendlyName);
	}
}


#undef LOCTEXT_NAMESPACE

