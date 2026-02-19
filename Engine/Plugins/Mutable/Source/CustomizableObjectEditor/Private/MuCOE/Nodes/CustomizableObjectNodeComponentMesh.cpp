// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeComponentMesh.h"

#include "CONodeMaterialConstant.h"
#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCOE/CustomizableObjectSchemaActions.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/GraphTraversal.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectNodeComponentMesh)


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
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::StoreOverlayMaterialPinAsReference)
	{
		const FString PinFriendlyName = TEXT("Overlay Material");
		const FString PinName = PinFriendlyName + FString(TEXT("_Input_Pin"));

		OverlayMaterialPin = FindPin(PinName);
		if (!OverlayMaterialPin.Get())
		{
			OverlayMaterialPin = FindPin(PinFriendlyName);
		}
	}
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::RemovedOverlayMaterialUpropertyFromSkeletalMeshComponentNode)
	{
		UEdGraphPin* OverlayMaterialPinPtr = OverlayMaterialPin.Get();
		// Only add a new material constant node if a node is not already been used to determine the overlay material
		if (OverlayMaterialPinPtr && !OverlayMaterialPinPtr->LinkedTo.IsEmpty())
		{
			return;
		}
		
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (!OverlayMaterial_DEPRECATED.IsNull())
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		{
			UEdGraph* Graph = GetGraph();
			check(Graph)
			
			// Set node to the left of this node
			const FVector2D MaterialConstantNodePos = FVector2D(GetNodePosX() - 200, GetNodePosY());
			UCONodeMaterialConstant* MaterialConstantNode = Cast<UCONodeMaterialConstant>(FCustomizableObjectSchemaAction_NewNode::CreateNode(Graph, nullptr, MaterialConstantNodePos, Cast<UEdGraphNode>(NewObject<UCONodeMaterialConstant>())));
			
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			MaterialConstantNode->Material = OverlayMaterial_DEPRECATED;
			PRAGMA_ENABLE_DEPRECATION_WARNINGS

			// Connect the node with this one
			UEdGraphPin* MaterialConstantNodeMaterialPin = MaterialConstantNode->MaterialPin.Get();
			check(MaterialConstantNodeMaterialPin);
			
			MaterialConstantNodeMaterialPin->MakeLinkTo(OverlayMaterialPinPtr);
			Graph->NotifyNodeChanged(MaterialConstantNode);
			Graph->NotifyNodeChanged(this);
		}
	}
}


void UCustomizableObjectNodeComponentMesh::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);

	// Mesh Component Pins
	OverlayMaterialPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Material, TEXT("Overlay Material_Input_Pin"), LOCTEXT("OverlayMaterial", "Overlay Material"));
	OverlayMaterialPin.Get()->PinToolTip = "Pin for an Overlay Material from a Table Node"; 
	
	// Base Mesh Interface Pins
	LODPins.Empty(NumLODs);
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		FString LODName = FString::Printf(TEXT("LOD %d"), LODIndex);

		UEdGraphPin* Pin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_MeshSection, FName(*LODName), FText::FromString(LODName));
		Pin->PinType.ContainerType = EPinContainerType::Array;

		LODPins.Add(Pin);
	}
}


FText UCustomizableObjectNodeComponentMesh::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("Component_Mesh", "Skeletal Mesh Component");
}




FEdGraphPinReference UCustomizableObjectNodeComponentMesh::GetOverlayMaterialAssetPin() const
{
	return OverlayMaterialPin.Get();
}


bool UCustomizableObjectNodeComponentMesh::IsSingleOutputNode() const
{
	// todo UE-225446 : By limiting the number of connections this node can have we avoid a check failure. However, this method should be
	// removed in the future and the inherent issue with 1:n output connections should be fixed in its place
	return true;
}


int32 UCustomizableObjectNodeComponentMesh::GetNumLODs()
{
	return NumLODs;
}


ECustomizableObjectAutomaticLODStrategy UCustomizableObjectNodeComponentMesh::GetAutoLODStrategy()
{
	return AutoLODStrategy;
}


const TArray<FEdGraphPinReference>& UCustomizableObjectNodeComponentMesh::GetLODPins() const
{
	return LODPins;
}


UEdGraphPin* UCustomizableObjectNodeComponentMesh::GetOutputPin() const
{
	return OutputPin.Get();
}


void UCustomizableObjectNodeComponentMesh::SetOutputPin(const UEdGraphPin* Pin)
{
	OutputPin = Pin;
}


 const UCustomizableObjectNode* UCustomizableObjectNodeComponentMesh::GetOwningNode() const
{
	 return this;
}

#undef LOCTEXT_NAMESPACE

