// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeComponentPassthroughMesh.h"

#include "Engine/SkeletalMesh.h"
#include "Modules/ModuleManager.h"
#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCO/LoadUtils.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/Nodes/CustomizableObjectNodeLayoutBlocks.h"
#include "MuCOE/UnrealEditorPortabilityHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectNodeComponentPassthroughMesh)

class UCustomizableObjectNodeRemapPinsByName;
class UObject;


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


void UCustomizableObjectNodeComponentPassthroughMesh::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
{
	Super::BackwardsCompatibleFixup(CustomizableObjectCustomVersion);
	
	if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::PinSkeletalMesh)
	{
		TArray<UEdGraphPin*> OldPins = Pins;
		for (UEdGraphPin* Pin : OldPins)
		{
			if (Pin->PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_MeshSection)
			{
				CustomRemovePin(*Pin);
			}
		}
		
		SkeletalMeshPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_PassthroughSkeletalMesh, TEXT("Skeletal Mesh"));
	}
}


void UCustomizableObjectNodeComponentPassthroughMesh::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);

	SkeletalMeshPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_PassthroughSkeletalMesh, TEXT("Skeletal Mesh"));
}


bool UCustomizableObjectNodeComponentPassthroughMesh::IsExperimental() const
{
	return true;
}


FText UCustomizableObjectNodeComponentPassthroughMesh::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("ComponentPassthroughMesh", "Passthrough Skeletal Mesh Component");
}


FText UCustomizableObjectNodeComponentPassthroughMesh::GetTooltipText() const
{
	return LOCTEXT("ComponentPassthroughMesh_Tooltip", "Define a new object component based on a Skeletal Mesh.");
}


#undef LOCTEXT_NAMESPACE

