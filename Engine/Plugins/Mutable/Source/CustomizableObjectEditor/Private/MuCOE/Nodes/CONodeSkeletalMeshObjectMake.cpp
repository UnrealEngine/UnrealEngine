// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeSkeletalMeshObjectMake.h"

#include "CONodeComponentSkeletalMesh.h"
#include "CONodeSkeletalMeshMake_V2.h"
#include "CustomizableObjectNodeComponent.h"
#include "CustomizableObjectNodeStaticString.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "MuCO/CustomizableObject.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/SkeletalMeshLODSettingsAccess.h"
#include "MuR/Operations.h"

#include "ScopedTransaction.h"
#include "MuCO/CustomizableObjectCustomVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeSkeletalMeshObjectMake)

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"

namespace
{
	const FName PostProcessAnimBPPinName(TEXT("Post Process Anim Blueprint"));
}


static_assert(MUTABLE_MAX_LOD_COUNT == 15, "Update the ClampMax metadata of UCONodeSkeletalMeshObjectMake::NumLODs, which cannot use the macro.");


UCONodeSkeletalMeshObjectMake::UCONodeSkeletalMeshObjectMake()
{
	const FString CVarName = TEXT("r.SkeletalMesh.MinLodQualityLevel");
	const FString ScalabilitySectionName = TEXT("ViewDistanceQuality");
	LODSettings_DEPRECATED.MinQualityLevelLOD.SetQualityLevelCVarForCooking(*CVarName, *ScalabilitySectionName);

	LODInfo.SetNum(NumLODs);
}


void UCONodeSkeletalMeshObjectMake::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (const FProperty* PropertyThatChanged = PropertyChangedEvent.Property)
	{
		if (PropertyThatChanged->GetFName() == GET_MEMBER_NAME_CHECKED(UCONodeSkeletalMeshObjectMake, NumLODs))
		{
			// LODInfo is EditFixedSize, so NumLODs is the only thing that can resize it.
			LODInfo.SetNum(NumLODs);
		}
	}
}


FText UCONodeSkeletalMeshObjectMake::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("Skeletal_Mesh_Make_Node_Title", "Skeletal Mesh Object Make");
}


FLinearColor UCONodeSkeletalMeshObjectMake::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
}


void UCONodeSkeletalMeshObjectMake::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	MeshNamePin = CustomCreatePin(EEdGraphPinDirection::EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, TEXT("Name"), LOCTEXT("Name", "Name"));
	SkeletalMeshPin = CustomCreatePin(EEdGraphPinDirection::EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
	PostProcessAnimBPPin = CustomCreatePin(EEdGraphPinDirection::EGPD_Input, UEdGraphSchema_CustomizableObject::PC_AnimClass, PostProcessAnimBPPinName, LOCTEXT("PostProcessAnimBP", "Post Process Anim Blueprint"));

	PassthroughSkeletalMeshPin = CustomCreatePin(EEdGraphPinDirection::EGPD_Output, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh_Passthrough);
}


bool UCONodeSkeletalMeshObjectMake::CanRenamePin(const UEdGraphPin& Pin) const
{
	return Pin.PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_String;
}


FText UCONodeSkeletalMeshObjectMake::GetPinEditableName(const UEdGraphPin& Pin) const
{
	const UEdGraphPin* ComponentPin = MeshNamePin.Get();
	if (ComponentPin && ComponentPin->PinId == Pin.PinId)
	{
		return FText::FromString(GetSkeletalMeshName());
	}

	return FText::GetEmpty();
}


void UCONodeSkeletalMeshObjectMake::SetPinEditableName(const UEdGraphPin& Pin, const FText& InValue)
{
	const UEdGraphPin* ComponentPin = MeshNamePin.Get();
	if (ComponentPin && ComponentPin->PinId == Pin.PinId)
	{
		FScopedTransaction LocalTransaction(LOCTEXT("UCONodeSkeletalMeshMake_SetSKMPinEditableNameTransaction", "Change SKMName PinName"));
		Modify();
		
		SkeletalMeshName = InValue.ToString();
		PinEditableNameChangedDelegate.Broadcast(Pin, InValue);
	}
}


void UCONodeSkeletalMeshObjectMake::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
{
	Super::BackwardsCompatibleFixup(CustomizableObjectCustomVersion);
	
	if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::CopySKMComponentNameToMakeSKMNode)
	{
		const UEdGraphPin* OutputPin = PassthroughSkeletalMeshPin.Get();
		check(OutputPin);
		
		// Only proceed if the output pin is connected to a Skeletal Mesh component node
		if (const UEdGraphPin* ConnectedPin = FollowOutputPin(*OutputPin))
		{
			const UEdGraphNode* OwningNode = ConnectedPin->GetOwningNode();
			if (const UCustomizableObjectNodeComponent* SkeletalMeshComponentNode = Cast<UCustomizableObjectNodeComponent>(OwningNode))
			{
				const UEdGraphPin* MeshNamePinPtr = MeshNamePin.Get();
				check(MeshNamePinPtr);
				
				// The name to be used as an override for the skeletal mesh name
				const FString ComponentName = SkeletalMeshComponentNode->GetComponentName(nullptr).ToString();
				
				const UEdGraphPin* ConnectedNamePin = FollowInputPin(*MeshNamePinPtr);

				// Set the name stored in the local property if no node is found to be connected to the string input pin
				if (!ConnectedNamePin)
				{
					SkeletalMeshName = ComponentName;
				}
				// Set the name in the connected node if that node can be resolved to a UCustomizableObjectNodeStaticString
				else
				{
					if (UCustomizableObjectNodeStaticString* StringNode = Cast<UCustomizableObjectNodeStaticString>(ConnectedNamePin->GetOwningNode()))
					{
						StringNode->Value = ComponentName;
					}
				}
			}
		}
	}

	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::SkeletalMeshObjectMakeAddPostProcessAnimBPPin)
	{
		PostProcessAnimBPPin = CustomCreatePin(EEdGraphPinDirection::EGPD_Input, UEdGraphSchema_CustomizableObject::PC_AnimClass, PostProcessAnimBPPinName, LOCTEXT("PostProcessAnimBP", "Post Process Anim Blueprint"));
	}

	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::MoveSkeletalMeshSettingsToSkeletalMeshObjectMakeNode)
	{
		if (const UCONodeComponentSkeletalMesh* ComponentNode = GraphTraversal::BackwardsCompatible::FindLinkedComponentSkeletalMesh(*this))
		{
			if (const USkeletalMesh* ReferenceSkeletalMesh = ComponentNode->ReferenceSkeletalMesh)
			{
				PhysicsAsset = ReferenceSkeletalMesh->GetPhysicsAsset();
				ShadowPhysicsAsset = ReferenceSkeletalMesh->GetShadowPhysicsAsset();
				bEnablePerPolyCollision = ReferenceSkeletalMesh->GetEnablePerPolyCollision();

				DefaultUVChannelDensity = 0.f;
				for (const FSkeletalMaterial& Material : ReferenceSkeletalMesh->GetMaterials())
				{
					if (Material.UVChannelData.bInitialized)
					{
						for (int32 UVIndex = 0; UVIndex < TEXSTREAM_MAX_NUM_UVCHANNELS; ++UVIndex)
						{
							DefaultUVChannelDensity = FMath::Max(DefaultUVChannelDensity, Material.UVChannelData.LocalUVDensities[UVIndex]);
						}
					}
				}
			}
		}
		else
		{
			UE_LOGF(LogMutable, Warning, "Backwards compatible code could not fixup the Skeletal Mesh settings of node %ls in object %ls. No Skeletal Mesh Component node is connected to it.", *GetName(), *GetOutermost()->GetName());
		}
	}

	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::SkeletalMeshObjectMakeLODSettingsAsset)
	{
		// Nodes inside a macro graph have no owning Customizable Object to parent the new asset to.
		if (UCustomizableObject* CustomizableObject = GraphTraversal::GetObject(*this))
		{
			if (UCustomizableObject* RootCustomizableObject = GraphTraversal::GetRootObject(CustomizableObject))
			{
				if (CustomizableObject == RootCustomizableObject)
				{
					LODSettings_V2 = NewObject<USkeletalMeshLODSettings>(RootCustomizableObject);

					if (const UCONodeComponentSkeletalMesh* ComponentNode = GraphTraversal::BackwardsCompatible::FindLinkedComponentSkeletalMesh(*this))
					{
						if (USkeletalMesh* ReferenceSkeletalMesh = ComponentNode->ReferenceSkeletalMesh)
						{
							LODSettings_V2->SetLODSettingsFromMesh(ReferenceSkeletalMesh);
						}
					}
					else
					{
						UE_LOGF(LogMutable, Warning, "Backwards compatible code could not seed the LODSettings of node %ls in object %ls from a reference mesh. No Skeletal Mesh Component node is connected to it.", *GetName(), *GetOutermost()->GetName());
					}

					// What this node authored takes precedence over the reference mesh.
					SkeletalMeshLODSettingsAccess::MinLod(*LODSettings_V2) = LODSettings_DEPRECATED.MinLOD;
					SkeletalMeshLODSettingsAccess::MinQualityLevelLod(*LODSettings_V2) = LODSettings_DEPRECATED.MinQualityLevelLOD;
					SkeletalMeshLODSettingsAccess::OverrideLODStreamingSettings(*LODSettings_V2) = LODSettings_DEPRECATED.bOverrideLODStreamingSettings;
					SkeletalMeshLODSettingsAccess::SupportLODStreaming(*LODSettings_V2) = LODSettings_DEPRECATED.bEnableLODStreaming;
					SkeletalMeshLODSettingsAccess::MaxNumStreamedLODs(*LODSettings_V2) = LODSettings_DEPRECATED.NumMaxStreamedLODs;
				}
				else
				{
					UE_LOGF(LogMutable, Warning, "Backwards compatible code could not create LODSettings for node %ls in %ls.", *GetName(), *CustomizableObject->GetName());
				}
			}
			else
			{
				UE_LOGF(LogMutable, Warning, "Backwards compatible code could not create LODSettings for node %ls in object %ls. Node does not belong to a root Customizable Object.", *GetName(), *GetOutermost()->GetName());
			}
		}
		else
		{
			UE_LOGF(LogMutable, Warning, "Backwards compatible code could not create LODSettings for node %ls in object %ls. Node does not belong to a Customizable Object.", *GetName(), *GetOutermost()->GetName());
		}
	}

	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::MoveSkeletonToSkeletalMeshDependencies)
	{
		LODInfo.SetNum(NumLODs);

		if (const UCONodeComponentSkeletalMesh* ComponentNode = GraphTraversal::BackwardsCompatible::FindLinkedComponentSkeletalMesh(*this))
		{
			if (const USkeletalMesh* ReferenceSkeletalMesh = ComponentNode->ReferenceSkeletalMesh)
			{
				Skeleton = ReferenceSkeletalMesh->GetSkeleton();

				for (int32 LODIndex = 0; LODIndex < LODInfo.Num(); ++LODIndex)
				{
					if (const FSkeletalMeshLODInfo* ReferenceLODInfo = ReferenceSkeletalMesh->GetLODInfo(LODIndex))
					{
						LODInfo[LODIndex].bAllowCPUAccess = ReferenceLODInfo->bAllowCPUAccess;
						LODInfo[LODIndex].bSupportUniformlyDistributedSampling = ReferenceLODInfo->bSupportUniformlyDistributedSampling;
					}
				}
			}
		}
		else
		{
			UE_LOGF(LogMutable, Warning, "Backwards compatible code could not fixup the Skeleton and LOD info of node %ls in object %ls. No Skeletal Mesh Component node is connected to it.", *GetName(), *GetOutermost()->GetName());
		}
	}
}


const UCONodeSkeletalMeshMake_V2* UCONodeSkeletalMeshObjectMake::GetConnectedMutableSkeletalMeshMakeNode(
	TArray<const UCustomizableObjectNodeMacroInstance*>& MacroContext) const
{
	if (const UEdGraphPin* MeshPin = SkeletalMeshPin.Get())
	{
		if (const UEdGraphPin* LinkedPin = FollowInputPin(*MeshPin))
		{
			const UEdGraphPin* SkeletalMeshMakeOutputPin = GraphTraversal::FindIOPinSourceThroughMacroContext(*LinkedPin, &MacroContext);

			if (const UCONodeSkeletalMeshMake_V2* MutableMakeNode = SkeletalMeshMakeOutputPin ? Cast<UCONodeSkeletalMeshMake_V2>(SkeletalMeshMakeOutputPin->GetOwningNode()) : nullptr)
			{
				return MutableMakeNode;
			}
		}
	}
	
	return nullptr;
}


FString UCONodeSkeletalMeshObjectMake::GetSkeletalMeshName(TArray<const UCustomizableObjectNodeMacroInstance*>* MacroContext) const
{
	if (const UEdGraphPin* NamePin = MeshNamePin.Get())
	{
		if (const UEdGraphPin* LinkedPin = FollowInputPin(*NamePin))
		{
			const UEdGraphPin* StringPin = GraphTraversal::FindIOPinSourceThroughMacroContext(*LinkedPin, MacroContext);
			if (const UCustomizableObjectNodeStaticString* StringNode = StringPin ? Cast<UCustomizableObjectNodeStaticString>(StringPin->GetOwningNode()) : nullptr)
			{
				return StringNode->Value;
			}
		}
	}

	return SkeletalMeshName;
}

#undef LOCTEXT_NAMESPACE
