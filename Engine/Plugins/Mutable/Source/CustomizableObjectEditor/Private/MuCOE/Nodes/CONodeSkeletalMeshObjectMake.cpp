// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeSkeletalMeshObjectMake.h"

#include "CONodeComponentSkeletalMesh.h"
#include "CONodeSkeletalMeshMake_V2.h"
#include "CustomizableObjectNodeComponent.h"
#include "CustomizableObjectNodeStaticString.h"
#include "Engine/SkeletalMesh.h"
#include "MuCO/CustomizableObject.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/SkeletalMeshLODSettingsAccess.h"
#include "Templates/Function.h"

#include "ScopedTransaction.h"
#include "MuCO/CustomizableObjectCustomVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeSkeletalMeshObjectMake)

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"

namespace
{
	const FName PostProcessAnimBPPinName(TEXT("Post Process Anim Blueprint"));
}


UCONodeSkeletalMeshObjectMake::UCONodeSkeletalMeshObjectMake()
{
	const FString CVarName = TEXT("r.SkeletalMesh.MinLodQualityLevel");
	const FString ScalabilitySectionName = TEXT("ViewDistanceQuality");
	LODSettings_DEPRECATED.MinQualityLevelLOD.SetQualityLevelCVarForCooking(*CVarName, *ScalabilitySectionName);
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
		TSet<const UEdGraphPin*> VisitedPins;

		/** Find the Reference Skeletal Mesh of the Skeletal Mesh Component node the given passthrough Skeletal Mesh
		  * output pin ends up feeding. Any node in between (switch, variation, conditional, ...) simply forwards the
		  * Skeletal Mesh, so the search continues through all of its output pins of the same category.
		  *
		  * Macro instances are not traversed, so component nodes outside the macro graph are not found. */
		TFunction<USkeletalMesh*(const UEdGraphPin&)> FindComponentReferenceSkeletalMesh = [&](const UEdGraphPin& Pin) -> USkeletalMesh*
		{
			for (const UEdGraphPin* LinkedPin : FollowOutputPinArray(Pin))
			{
				bool bAlreadyVisited = false;
				VisitedPins.Add(LinkedPin, &bAlreadyVisited);
				if (bAlreadyVisited)
				{
					continue;
				}

				const UEdGraphNode* LinkedNode = LinkedPin->GetOwningNode();
				check(LinkedNode);

				if (const UCONodeComponentSkeletalMesh* ComponentNode = Cast<UCONodeComponentSkeletalMesh>(LinkedNode))
				{
					if (ComponentNode->ReferenceSkeletalMesh)
					{
						return ComponentNode->ReferenceSkeletalMesh;
					}

					continue;
				}

				for (const UEdGraphPin* NodePin : LinkedNode->Pins)
				{
					if (NodePin->Direction == EGPD_Output &&
						NodePin->PinType.PinCategory == LinkedPin->PinType.PinCategory)
					{
						if (USkeletalMesh* ReferenceSkeletalMesh = FindComponentReferenceSkeletalMesh(*NodePin))
						{
							return ReferenceSkeletalMesh;
						}
					}
				}
			}

			return nullptr;
		};

		const UEdGraphPin* OutputPin = PassthroughSkeletalMeshPin.Get();
		check(OutputPin);

		if (const USkeletalMesh* ReferenceSkeletalMesh = FindComponentReferenceSkeletalMesh(*OutputPin))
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

	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::SkeletalMeshObjectMakeLODSettingsAsset)
	{
		// Nodes inside a macro graph have no owning Customizable Object to parent the new asset to. Those cannot reach
		// a component node either, so there would be nothing to seed the settings with.
		if (UCustomizableObject* CustomizableObject = GraphTraversal::GetObject(*this))
		{
			if (UCustomizableObject* RootCustomizableObject = GraphTraversal::GetRootObject(CustomizableObject))
			{
				if (CustomizableObject == RootCustomizableObject)
				{
					LODSettings_V2 = NewObject<USkeletalMeshLODSettings>(RootCustomizableObject);

					// Everything FMutableLODSettings never held (LOD groups, reduction settings, optional LOD counts and the
					// no-ref streaming bias) used to be taken from the reference mesh at compile time, so seed it from there.
					const UEdGraphPin* OutputPin = PassthroughSkeletalMeshPin.Get();
					check(OutputPin);

					TSet<const UEdGraphNode*> VisitedNodes;

					// This node is normally wired straight into the component node, but switches, conditionals and macro
					// instances can sit in between, so every downstream pin of the same category is followed. On fan-out the
					// first component node found wins: the reference mesh only seeds settings this node never authored, so an
					// ambiguous graph is not worth failing over.
					TFunction<const UCONodeComponentSkeletalMesh* (const UEdGraphPin&)> FindDownstreamComponentNode;
					FindDownstreamComponentNode = [&FindDownstreamComponentNode, &VisitedNodes](const UEdGraphPin& Pin) -> const UCONodeComponentSkeletalMesh*
					{
						for (const UEdGraphPin* LinkedPin : FollowOutputPinArray(Pin))
						{
							const UEdGraphNode* LinkedNode = LinkedPin->GetOwningNode();
							if (!LinkedNode || VisitedNodes.Contains(LinkedNode))
							{
								continue;
							}

							VisitedNodes.Add(LinkedNode);

							if (const UCONodeComponentSkeletalMesh* ComponentNode = Cast<UCONodeComponentSkeletalMesh>(LinkedNode))
							{
								return ComponentNode;
							}

							for (const UEdGraphPin* LinkedNodeOutputPin : LinkedNode->Pins)
							{
								if (LinkedNodeOutputPin->Direction != EGPD_Output || LinkedNodeOutputPin->PinType.PinCategory != Pin.PinType.PinCategory)
								{
									continue;
								}

								if (const UCONodeComponentSkeletalMesh* ComponentNode = FindDownstreamComponentNode(*LinkedNodeOutputPin))
								{
									return ComponentNode;
								}
							}
						}

						return nullptr;
					};

					if (const UCONodeComponentSkeletalMesh* ComponentNode = FindDownstreamComponentNode(*OutputPin))
					{
						if (USkeletalMesh* ReferenceSkeletalMesh = ComponentNode->ReferenceSkeletalMesh)
						{
							LODSettings_V2->SetLODSettingsFromMesh(ReferenceSkeletalMesh);
						}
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
