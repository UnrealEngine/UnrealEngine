// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeMeshReshape.h"

#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/Nodes/CustomizableObjectNodeMeshReshapeCommon.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectNodeMeshReshape)

class UCustomizableObjectNodeRemapPins;

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"



void UCustomizableObjectNodeMeshReshape::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	CustomCreatePin(EGPD_Output,UEdGraphSchema_CustomizableObject::PC_Mesh, TEXT("Mesh"), LOCTEXT("Mesh", "Mesh"));
	CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Mesh, TEXT("Base Mesh"), LOCTEXT("BaseMesh", "Base Mesh"));
	CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Mesh, TEXT("Base Shape"), LOCTEXT("BaseShape", "Base Shape"));
	CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Mesh, TEXT("Target Shape"), LOCTEXT("TargetShape", "Target Shape"));
}


FText UCustomizableObjectNodeMeshReshape::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("Mesh_Reshape", "Mesh Reshape");
}


FLinearColor UCustomizableObjectNodeMeshReshape::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_Mesh);
}


FText UCustomizableObjectNodeMeshReshape::GetTooltipText() const
{
	return LOCTEXT("Mesh_Reshape_Tooltip", "Apply a mesh reshape on a mesh.");
}


FString UCustomizableObjectNodeMeshReshape::GetRefreshMessage() const
{
	return "One or more bones selected to deform do not exist in the current reference mesh skeleton!";
}


bool UCustomizableObjectNodeMeshReshape::IsExperimental() const
{
	return true;
}


void UCustomizableObjectNodeMeshReshape::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	Ar.UsingCustomVersion(FCustomizableObjectCustomVersion::GUID);

	if (Ar.CustomVer(FCustomizableObjectCustomVersion::GUID) < FCustomizableObjectCustomVersion::DeformSkeletonOptionsAdded)
	{
		if (bDeformAllBones_DEPRECATED)
		{
			SelectionMethod = EBoneDeformSelectionMethod::ALL_BUT_SELECTED;
			BonesToDeform.Empty();
		}
	}

	if (Ar.CustomVer(FCustomizableObjectCustomVersion::GUID) < FCustomizableObjectCustomVersion::MeshReshapeVertexColorUsageSelection)
	{
		if (bEnableRigidParts_DEPRECATED)
		{
			VertexColorUsage.R = EMeshReshapeVertexColorChannelUsage::RigidClusterId;
			VertexColorUsage.G = EMeshReshapeVertexColorChannelUsage::RigidClusterId;
			VertexColorUsage.B = EMeshReshapeVertexColorChannelUsage::RigidClusterId;
			VertexColorUsage.A = EMeshReshapeVertexColorChannelUsage::RigidClusterId;
		}
	}
}

#undef LOCTEXT_NAMESPACE
