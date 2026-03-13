// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeCopySkeletalMeshSection.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CustomizableObjectNodeExposePin.h"
#include "MuCOE/Nodes/CustomizableObjectNodeExternalPin.h"
#include "MuCOE/Nodes/CustomizableObjectNodeObject.h"
#include "MuCOE/Nodes/CustomizableObjectNodeSkeletalMesh.h"
#include "MuCOE/Nodes/CONodeSkeletalMeshSection.h"
#include "MuCO/CustomizableObjectCustomVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeCopySkeletalMeshSection)

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"

namespace CustomizableObjectNodeCopyMaterial
{
	/** Mesh input pin key */
	const static FString MeshPinName = TEXT("Mesh_Input_Pin");

	/** Material input pin key */
	const static FString MeshSectionPinName = TEXT("MeshSection_Input_Pin");

	/** Material output pin key*/
	const static FString OutputPinName = TEXT("MeshSection_Output_Pin");
}


FText UCONodeCopySkeletalMeshSection::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("Copy_MeshSection", "Copy Mesh Section");
}


void UCONodeCopySkeletalMeshSection::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	const UEdGraphSchema_CustomizableObject* Schema = GetDefault<UEdGraphSchema_CustomizableObject>();

	// Input pins
	CustomCreatePin(EGPD_Input, Schema->PC_Mesh, FName(CustomizableObjectNodeCopyMaterial::MeshPinName), LOCTEXT("MeshPin", "Mesh"));
	CustomCreatePin(EGPD_Input, Schema->PC_MeshSection, FName(CustomizableObjectNodeCopyMaterial::MeshSectionPinName), LOCTEXT("BaseMeshSectionPin", "Base Mesh Section"));

	// Output pins
	CustomCreatePin(EGPD_Output, Schema->PC_MeshSection, FName(CustomizableObjectNodeCopyMaterial::OutputPinName), LOCTEXT("MeshSectionPin", "Mesh Section"));
}


void UCONodeCopySkeletalMeshSection::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
{
	Super::BackwardsCompatibleFixup(CustomizableObjectCustomVersion);

	if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::MaterialPinsRename)
	{
		UEdGraphPin* BaseMaterialPin = FindPin(TEXT("Material_Input_Pin"), EEdGraphPinDirection::EGPD_Input);
		if (BaseMaterialPin)
		{
			const FString PinFriendlyName = TEXT("Base Mesh Section");
			BaseMaterialPin->PinName = FName(CustomizableObjectNodeCopyMaterial::MeshSectionPinName);
			BaseMaterialPin->PinFriendlyName = FText::FromString(PinFriendlyName);
		}

		UEdGraphPin* MaterialPin = FindPin(TEXT("Material_Output_Pin"), EEdGraphPinDirection::EGPD_Output);
		if (MaterialPin)
		{
			const FString PinFriendlyName = TEXT("Mesh Section");
			MaterialPin->PinName = FName(CustomizableObjectNodeCopyMaterial::OutputPinName);
			MaterialPin->PinFriendlyName = FText::FromString(PinFriendlyName);
		}
	}
}


UEdGraphPin* UCONodeCopySkeletalMeshSection::GetMeshPin() const
{
	return FindPin(CustomizableObjectNodeCopyMaterial::MeshPinName);
}


FPostImagePinModeChangedDelegate* UCONodeCopySkeletalMeshSection::GetPostImagePinModeChangedDelegate()
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetPostImagePinModeChangedDelegate();
	}
	else
	{
		return nullptr;
	}
}


TArray<UCustomizableObjectLayout*> UCONodeCopySkeletalMeshSection::GetLayouts() const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetLayouts();
	}
	else
	{
		return {};
	}
}


UEdGraphPin* UCONodeCopySkeletalMeshSection::OutputPin() const
{
	UEdGraphPin* Pin = FindPin(CustomizableObjectNodeCopyMaterial::OutputPinName, EEdGraphPinDirection::EGPD_Output);

	// Legacy name
	if (!Pin)
	{
		Pin = FindPin(TEXT("Material_Output_Pin"), EEdGraphPinDirection::EGPD_Output);
	}

	return Pin;
}


bool UCONodeCopySkeletalMeshSection::RealMaterialDataHasChanged() const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->RealMaterialDataHasChanged();
	}
	else
	{
		return false;
	}
}


UEdGraphPin* UCONodeCopySkeletalMeshSection::GetEnableTagsPin() const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetEnableTagsPin();
	}
	else
	{
		return nullptr;
	}
}


UEdGraphPin* UCONodeCopySkeletalMeshSection::GetMeshSectionPin() const
{
	UEdGraphPin* Pin = FindPin(CustomizableObjectNodeCopyMaterial::MeshSectionPinName, EEdGraphPinDirection::EGPD_Input);

	// Legacy name
	if (!Pin)
	{
		Pin = FindPin(TEXT("Material_Input_Pin"), EEdGraphPinDirection::EGPD_Input);
	}

	return Pin;
}


UCustomizableObjectNodeSkeletalMesh* UCONodeCopySkeletalMeshSection::GetMeshNode() const
{
	UCustomizableObjectNodeSkeletalMesh* Result = nullptr;

	UEdGraphPin* MaterialPin = GetMeshPin();
	if (const UEdGraphPin* ConnectedPin = FollowInputPin(*MaterialPin))
	{
		const UEdGraphPin* SourceMeshPin = FindMeshBaseSource(*ConnectedPin, false);
		if (SourceMeshPin)
		{
			Result = Cast<UCustomizableObjectNodeSkeletalMesh>(SourceMeshPin->GetOwningNode());
		}
	}

	return Result;
}


UCONodeSkeletalMeshSection* UCONodeCopySkeletalMeshSection::GetMaterialNode() const
{
	UCONodeSkeletalMeshSection* Result = nullptr;

	UEdGraphPin* MaterialPin = GetMeshSectionPin();
	if (const UEdGraphPin* ConnectedPin = FollowInputPin(*MaterialPin))
	{
		return Cast<UCONodeSkeletalMeshSection>(ConnectedPin->GetOwningNode());
	}

	return Result;
}


bool UCONodeCopySkeletalMeshSection::CanConnect(const UEdGraphPin* InOwnedInputPin, const UEdGraphPin* InOutputPin, bool& bOutIsOtherNodeBlocklisted, bool& bOutArePinsCompatible) const
{
	if (!Super::CanConnect(InOwnedInputPin, InOutputPin, bOutIsOtherNodeBlocklisted, bOutIsOtherNodeBlocklisted))
	{
		return false;
	}

	if (InOwnedInputPin == GetMeshSectionPin())
	{
		const UEdGraphNode* OuputPinOwningNode = InOutputPin->GetOwningNode();
		return (OuputPinOwningNode->IsA(UCONodeSkeletalMeshSection::StaticClass()) && !OuputPinOwningNode->IsA(UCONodeCopySkeletalMeshSection::StaticClass()))
			|| OuputPinOwningNode->IsA(UCustomizableObjectNodeExternalPin::StaticClass());
	}

	return true;
}


bool UCONodeCopySkeletalMeshSection::ShouldBreakExistingConnections(const UEdGraphPin* InputPin, const UEdGraphPin* OutputPin) const
{
	return true;
}


bool UCONodeCopySkeletalMeshSection::IsNodeOutDatedAndNeedsRefresh()
{
	return false;
}


bool UCONodeCopySkeletalMeshSection::ProvidesCustomPinRelevancyTest() const
{
	return true;
}


bool UCONodeCopySkeletalMeshSection::IsPinRelevant(const UEdGraphPin* Pin) const
{
	const UEdGraphNode* Node = Pin->GetOwningNode();

	if (Pin->Direction == EGPD_Output)
	{
		return (Node->IsA(UCONodeSkeletalMeshSection::StaticClass()) && !Node->IsA(UCONodeCopySkeletalMeshSection::StaticClass())) ||
			(Node->IsA(UCustomizableObjectNodeExternalPin::StaticClass()) && Pin->PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_MeshSection) ||
			Pin->PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_Mesh;
	}
	else
	{
		return Node->IsA(UCustomizableObjectNodeObject::StaticClass()) ||
			(Node->IsA(UCustomizableObjectNodeExposePin::StaticClass()) && Pin->PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_MeshSection);
			
	}
}


UMaterialInterface* UCONodeCopySkeletalMeshSection::GetMaterial() const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetMaterial();
	}
	else
	{
		return nullptr;
	}
}


TArray<FString> UCONodeCopySkeletalMeshSection::GetEnableTags(TArray<const UCustomizableObjectNodeMacroInstance*>* MacroContext)
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetEnableTags(MacroContext);
	}
	
	return TArray<FString>();
}


TArray<FString>* UCONodeCopySkeletalMeshSection::GetEnableTagsArray()
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetEnableTagsArray();
	}

	return nullptr;
}


bool UCONodeCopySkeletalMeshSection::IsDeprecated() const
{
	return true;
}


UEdGraphPin* UCONodeCopySkeletalMeshSection::GetMaterialAssetPin() const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetMaterialAssetPin();
	}
	else
	{
		return nullptr;
	}
}


int32 UCONodeCopySkeletalMeshSection::GetNumParameters(EMaterialParameterType Type) const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetNumParameters(Type);
	}
	else
	{
		return 0;
	}
}


FNodeMaterialParameterId UCONodeCopySkeletalMeshSection::GetParameterId(EMaterialParameterType Type, int32 ParameterIndex) const
{
	UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode();
	check(NodeMaterial);

	return NodeMaterial->GetParameterId(Type, ParameterIndex);
}


FName UCONodeCopySkeletalMeshSection::GetParameterName(EMaterialParameterType Type, int32 ParameterIndex) const
{
	UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode();
	check(NodeMaterial);
	
	return NodeMaterial->GetParameterName(Type, ParameterIndex);
}


int32 UCONodeCopySkeletalMeshSection::GetParameterLayerIndex(EMaterialParameterType Type, int32 ParameterIndex) const
{
	UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode();
	check(NodeMaterial);
	
	return NodeMaterial->GetParameterLayerIndex(Type, ParameterIndex);
}


FText UCONodeCopySkeletalMeshSection::GetParameterLayerName(EMaterialParameterType Type, int32 ParameterIndex) const
{
	UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode();
	check(NodeMaterial);
	
	return NodeMaterial->GetParameterLayerName(Type, ParameterIndex);
}


bool UCONodeCopySkeletalMeshSection::HasParameter(const FNodeMaterialParameterId& ParameterId) const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->HasParameter(ParameterId);
	}
	else
	{
		return false;	
	}
}


const UEdGraphPin* UCONodeCopySkeletalMeshSection::GetParameterPin(EMaterialParameterType Type, int32 ParameterIndex) const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetParameterPin(Type, ParameterIndex);
	}
	else
	{
		return nullptr;	
	}
}


UEdGraphPin* UCONodeCopySkeletalMeshSection::GetParameterPin(const FNodeMaterialParameterId& ParameterId) const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetParameterPin(ParameterId);
	}
	else
	{
		return nullptr;	
	}
}


bool UCONodeCopySkeletalMeshSection::IsImageMutableMode(int32 ImageIndex) const
{
	UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode();
	check(NodeMaterial);
	
	return NodeMaterial->IsImageMutableMode(ImageIndex);
}


bool UCONodeCopySkeletalMeshSection::IsImageMutableMode(const UEdGraphPin& Pin) const
{
	UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode();
	check(NodeMaterial);

	return NodeMaterial->IsImageMutableMode(Pin);
}


UTexture2D* UCONodeCopySkeletalMeshSection::GetImageReferenceTexture(int32 ImageIndex) const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetImageReferenceTexture(ImageIndex);
	}
	else
	{
		return nullptr;
	}
}


UTexture2D* UCONodeCopySkeletalMeshSection::GetImageValue(int32 ImageIndex) const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetImageValue(ImageIndex);
	}
	else
	{
		return nullptr;
	}
}


int32 UCONodeCopySkeletalMeshSection::GetImageUVLayout(int32 ImageIndex) const
{
	if (UCONodeSkeletalMeshSection* NodeMaterial = GetMaterialNode())
	{
		return NodeMaterial->GetImageUVLayout(ImageIndex);
	}
	else
	{
		return UCONodeSkeletalMeshSectionPinDataImage::UV_LAYOUT_IGNORE;
	}
}


FText UCONodeCopySkeletalMeshSection::GetTooltipText() const
{
	return LOCTEXT("CopyMaterial_Tooltip", "Copies a Customizable Object material.\nDuplicates all Material node input pins and properties except for the Mesh input pin.");
}


#undef LOCTEXT_NAMESPACE
