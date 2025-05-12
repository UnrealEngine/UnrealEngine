// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeSkeletalMeshParameter.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/CustomizableObjectLayout.h"
#include "MuCOE/CustomizableObjectMacroLibrary/CustomizableObjectMacroLibrary.h"
#include "MuCO/CustomizableObjectCustomVersion.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Engine/SkeletalMesh.h"

class UCustomizableObjectNodeRemapPins;

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"

void UCustomizableObjectNodeSkeletalMeshParameter::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	USkeletalMesh* SkeletalMesh = DefaultValue.LoadSynchronous();

	if (!SkeletalMesh)
	{
		return;
	}

	NamePin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, FName("Name"));

	const UEdGraphSchema_CustomizableObject* Schema = GetDefault<UEdGraphSchema_CustomizableObject>();

	if (const FSkeletalMeshModel* ImportedModel = SkeletalMesh->GetImportedModel())
	{
		int32 LODIndex = 0;
		{
			const int32 NumSections = ImportedModel->LODModels[LODIndex].Sections.Num();
			for (int32 SectionIndex = 0; SectionIndex < NumSections; ++SectionIndex)
			{
				// Ignore disabled sections.
				if (ImportedModel->LODModels[LODIndex].Sections[SectionIndex].bDisabled)
				{
					continue;
				}

				UMaterialInterface* MaterialInterface = GetMaterialInterfaceFor( SectionIndex);

				FString Section = FString::Printf(TEXT("Section %i"), SectionIndex);
				if (MaterialInterface)
				{
					Section.Append(FString::Printf(TEXT(" : %s"), *MaterialInterface->GetName()));
				}

				// Mesh
				{
					UCustomizableObjectNodeSkeletalMeshParameterPinDataSection* PinData = NewObject<UCustomizableObjectNodeSkeletalMeshParameterPinDataSection>(this);
					PinData->Init( SectionIndex, ImportedModel->LODModels[LODIndex].NumTexCoords );

					const FString MeshPinName = FString::Printf(TEXT("Section %i - Mesh"), SectionIndex);

					UEdGraphPin* Pin = CustomCreatePin(EGPD_Output, Schema->PC_Mesh, FName(*MeshPinName), PinData);
					Pin->PinFriendlyName = FText::FromString(FString::Printf(TEXT("%s"), *Section));
				}
			}
		}
	}

}


void UCustomizableObjectNodeSkeletalMeshParameter::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	
	FProperty* PropertyThatChanged = PropertyChangedEvent.Property;
	if (PropertyThatChanged && PropertyThatChanged->GetName() == GET_MEMBER_NAME_CHECKED(UCustomizableObjectNodeSkeletalMeshParameter, DefaultValue))
	{
		ReconstructNode();
	}
}


bool UCustomizableObjectNodeSkeletalMeshParameter::IsExperimental() const
{
	return true;
}


void UCustomizableObjectNodeSkeletalMeshParameter::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
{
	Super::BackwardsCompatibleFixup(CustomizableObjectCustomVersion);

	if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::EnableMutableMacrosNewVersion)
	{
		if (!NamePin.Get())
		{
			NamePin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, FName("Name"));
		}
	}
}


FText UCustomizableObjectNodeSkeletalMeshParameter::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	const UEdGraphPin* ParamNamePin = NamePin.Get();

	if (TitleType == ENodeTitleType::ListView || (ParamNamePin && ParamNamePin->LinkedTo.Num()))
	{
		return LOCTEXT("Skeletal_Mesh_Parameter", "Skeletal Mesh Parameter");
	}
	else if (TitleType == ENodeTitleType::EditableTitle)
	{
		return FText::Format(LOCTEXT("Skeletal_Mesh_Parameter_EditableTitle", "{0}"), FText::FromString(ParameterName));
	}
	else
	{
		return FText::Format(LOCTEXT("Skeletal_Mesh_Parameter_Title", "{0}\nSkeletal Mesh Parameter"), FText::FromString(ParameterName));
	}
}


FLinearColor UCustomizableObjectNodeSkeletalMeshParameter::GetNodeTitleColor() const
{
	const UEdGraphSchema_CustomizableObject* Schema = GetDefault<UEdGraphSchema_CustomizableObject>();
	return Schema->GetPinTypeColor(Schema->PC_Mesh);
}


FText UCustomizableObjectNodeSkeletalMeshParameter::GetTooltipText() const
{
	return LOCTEXT("Mesh_Parameter_Tooltip", "Expose a runtime modifiable Mesh parameter from the Customizable Object.");
}


void UCustomizableObjectNodeSkeletalMeshParameter::OnRenameNode(const FString& NewName)
{
	if (!NewName.IsEmpty())
	{
		ParameterName = NewName;
	}
}


bool UCustomizableObjectNodeSkeletalMeshParameter::GetCanRenameNode() const
{
	const UEdGraphPin* ParamNamePin = NamePin.Get();

	if (ParamNamePin && ParamNamePin->LinkedTo.Num())
	{
		return false;
	}

	return true;
}


void UCustomizableObjectNodeSkeletalMeshParameter::PinConnectionListChanged(UEdGraphPin* Pin)
{
	if (Pin == NamePin)
	{
		GetGraph()->NotifyGraphChanged();
	}
}


UTexture2D* UCustomizableObjectNodeSkeletalMeshParameter::FindTextureForPin(const UEdGraphPin* Pin) const
{
	return nullptr;
}


TArray<UCustomizableObjectLayout*> UCustomizableObjectNodeSkeletalMeshParameter::GetLayouts(const UEdGraphPin& MeshPin) const
{
	const UCustomizableObjectNodeSkeletalMeshParameterPinDataSection& MeshPinData = GetPinData<UCustomizableObjectNodeSkeletalMeshParameterPinDataSection>(MeshPin);
	return MeshPinData.Layouts;
}


TSoftObjectPtr<UObject> UCustomizableObjectNodeSkeletalMeshParameter::GetMesh() const
{
	return DefaultValue;
}


UEdGraphPin* UCustomizableObjectNodeSkeletalMeshParameter::GetMeshPin(const int32 LODIndex, const int32 SectionIndex) const
{
	for (UEdGraphPin* Pin : GetAllNonOrphanPins())
	{
		if (const UCustomizableObjectNodeSkeletalMeshParameterPinDataSection* PinData = Cast<UCustomizableObjectNodeSkeletalMeshParameterPinDataSection>(GetPinData(*Pin)))
		{
			if (PinData->GetSectionIndex() == SectionIndex)
			{
				return Pin;
			}
		}
	}

	return nullptr;
}


void UCustomizableObjectNodeSkeletalMeshParameter::GetPinSection(const UEdGraphPin& Pin, int32& OutLODIndex, int32& OutSectionIndex, int32& OutLayoutIndex) const
{
	OutLODIndex = -1;
	OutSectionIndex = -1;
	OutLayoutIndex = -1;

	if (const UCustomizableObjectNodeSkeletalMeshParameterPinDataSection* PinData = Cast<UCustomizableObjectNodeSkeletalMeshParameterPinDataSection>(GetPinData(Pin)))
	{
		OutLODIndex = 0;
		OutSectionIndex = PinData->GetSectionIndex();
	}
}


void UCustomizableObjectNodeSkeletalMeshParameter::GetPinSection(const UEdGraphPin& Pin, int32& OutSectionIndex) const
{
	if (const UCustomizableObjectNodeSkeletalMeshParameterPinDataSection* PinData = Cast<UCustomizableObjectNodeSkeletalMeshParameterPinDataSection>(GetPinData(Pin)))
	{
		OutSectionIndex = PinData->GetSectionIndex();
		return;
	}

	OutSectionIndex = -1;
}


UMaterialInterface* UCustomizableObjectNodeSkeletalMeshParameter::GetMaterialInterfaceFor(const int32 SectionIndex) const
{
	if (FSkeletalMaterial* SkeletalMaterial = GetSkeletalMaterialFor(SectionIndex))
	{
		return SkeletalMaterial->MaterialInterface;
	}

	return nullptr;
}


FSkeletalMaterial* UCustomizableObjectNodeSkeletalMeshParameter::GetSkeletalMaterialFor(const int32 SectionIndex) const
{
	USkeletalMesh* SkeletalMesh = DefaultValue.LoadSynchronous();

	if (!SkeletalMesh)
	{
		return nullptr;
	}

	const int32 SkeletalMeshMaterialIndex = GetSkeletalMaterialIndexFor(SectionIndex);
	if (SkeletalMesh->GetMaterials().IsValidIndex(SkeletalMeshMaterialIndex))
	{
		return &SkeletalMesh->GetMaterials()[SkeletalMeshMaterialIndex];
	}

	return nullptr;
}

int32 UCustomizableObjectNodeSkeletalMeshParameter::GetSkeletalMaterialIndexFor(const int32 SectionIndex) const
{
	USkeletalMesh* SkeletalMesh = DefaultValue.LoadSynchronous();

	if (!SkeletalMesh)
	{
		return INDEX_NONE;
	}

	int32 LODIndex = 0;

	// We assume that LODIndex and MaterialIndex are valid for the imported model
	int32 SkeletalMeshMaterialIndex = INDEX_NONE;

	// Check if we have lod info map to get the correct material index
	if (const FSkeletalMeshLODInfo* LodInfo = SkeletalMesh->GetLODInfo(LODIndex))
	{
		if (LodInfo->LODMaterialMap.IsValidIndex(SectionIndex))
		{
			SkeletalMeshMaterialIndex = LodInfo->LODMaterialMap[SectionIndex];
		}
	}

	// Only deduce index when the explicit mapping is not found or there is no remap
	if (SkeletalMeshMaterialIndex == INDEX_NONE)
	{
		FSkeletalMeshModel* ImportedModel = SkeletalMesh->GetImportedModel();
		if (ImportedModel && ImportedModel->LODModels.IsValidIndex(LODIndex) && ImportedModel->LODModels[LODIndex].Sections.IsValidIndex(SectionIndex))
		{
			SkeletalMeshMaterialIndex = ImportedModel->LODModels[LODIndex].Sections[SectionIndex].MaterialIndex;
		}
	}

	return SkeletalMeshMaterialIndex;
}


int32 UCustomizableObjectNodeSkeletalMeshParameter::GetSkeletalMaterialIndexFor(const UEdGraphPin& Pin) const
{
	int32 SectionIndex;
	GetPinSection(Pin, SectionIndex);

	return GetSkeletalMaterialIndexFor(SectionIndex);
}


void UCustomizableObjectNodeSkeletalMeshParameterPinDataSection::Init(int32 InSectionIndex, int32 NumTexCoords)
{
	SectionIndex = InSectionIndex;

	if (NumTexCoords > 0)
	{
		UObject* Outer = GetOuter();

		Layouts.SetNum(NumTexCoords);

		const int LODIndex = 0;

		for (int32 Index = 0; Index < NumTexCoords; ++Index)
		{
			Layouts[Index] = NewObject<UCustomizableObjectLayout>(Outer);
			Layouts[Index]->SetLayout(LODIndex, InSectionIndex, Index);
		}
	}
}


int32 UCustomizableObjectNodeSkeletalMeshParameterPinDataSection::GetSectionIndex() const
{
	return SectionIndex;
}


bool UCustomizableObjectNodeSkeletalMeshParameterPinDataSection::Equals(const UCustomizableObjectNodePinData& Other) const
{
	if (GetClass() != Other.GetClass())
	{
		return false;
	}

	const UCustomizableObjectNodeSkeletalMeshParameterPinDataSection& OtherTyped = static_cast<const UCustomizableObjectNodeSkeletalMeshParameterPinDataSection&>(Other);
	if (SectionIndex != OtherTyped.SectionIndex)
	{
		return false;
	}

	return Super::Equals(Other);
}


#undef LOCTEXT_NAMESPACE

