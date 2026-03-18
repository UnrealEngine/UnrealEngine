// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeComponentMesh.h"

#include "CONodeMaterialConstant.h"
#include "CONodeSkeletalMeshMake.h"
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
	LODSettings_DEPRECATED.MinQualityLevelLOD.SetQualityLevelCVarForCooking(*CVarName, *ScalabilitySectionName);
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
			
			MaterialConstantNodeMaterialPin->MakeLinkTo(OverlayMaterialPinPtr, false);
			Graph->NotifyNodeChanged(MaterialConstantNode);
			Graph->NotifyNodeChanged(this);
		}
	}
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::SkeletalMeshMakeNodeDeprecations)
	{
		// This node LOD arrays no longer have a use for us as those are defined by the connected node to the Skeletal mesh pin
		// That pin does not yet exist

		// First of all ensure we have the new Skeletal Mesh Input pin by creating it
		check(!SkeletalMeshPin.Get());
		SkeletalMeshPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh_Passthrough);
		
		// Spawn a new CONodeSkeletalMeshMake
		UEdGraph* Graph = GetGraph();
		check(Graph);
		
		constexpr float Separation = 400;
		const FVector2D DefaultSpawnPosition = FVector2D(GetNodePosX(), GetNodePosY());
		
		// Intermediate node between the Mutable Skm Make node and the component node (this)
		// Will always exist as now it is the node that holds the data that the component node was holding until now
		UCONodeSkeletalMeshMake* MakeMeshNode = nullptr;
		{
			MakeMeshNode = Cast<UCONodeSkeletalMeshMake>(FCustomizableObjectSchemaAction_NewNode::CreateNode(Graph, nullptr, DefaultSpawnPosition, Cast<UEdGraphNode>(NewObject<UCONodeSkeletalMeshMake>())));
			MakeMeshNode->LODSettings = LODSettings_DEPRECATED;
			MakeMeshNode->LODReductionSettings = LODReductionSettings_DEPRECATED;
			MakeMeshNode->NumLODs = NumLODs_DEPRECATED;
				
			// It is possible for the LODReductionSettings_DEPRECATED array to be empty if the NumLODs_DEPRECATED was left at the default value of 1.
			// In that case, due to a bug, the LODReductionSettings_DEPRECATED would be left empty until the NumLODs_DEPRECATED was changed by the user
			if (MakeMeshNode->LODReductionSettings.Num() != MakeMeshNode->NumLODs)
			{
				MakeMeshNode->LODReductionSettings.SetNum(MakeMeshNode->NumLODs);
			}
			
			MakeMeshNode->PassthroughSkeletalMeshPin.Get()->MakeLinkTo(SkeletalMeshPin.Get(), false);
		}
		
		// Move this to a side and leave the new node the position it has
		SetNodePosX( DefaultSpawnPosition.X + MakeMeshNode->GetWidth() + Separation);
		
		// First array is the LODIndex and the second one the pins connected to said LOD Index
		bool bIsAtLeastOneLODPinConnected = false;
		for (FEdGraphPinReference& LODArrayPin : LODPins_DEPRECATED)
		{
			check(LODArrayPin.Get());
			
			// The LOD Pin is connected to a series of sections. Keep them as they will later be connected to the new node (CONOdeSkeletalMeshMake)
			const TArray<UEdGraphPin*> LinkedToPins = LODArrayPin.Get()->LinkedTo;
			if (!LinkedToPins.IsEmpty())
			{
		 		bIsAtLeastOneLODPinConnected = true;
		 		break;
			}
		}
		
		// If at leat one of the LODs do have a connected pin then generate the mutable make node
		if (bIsAtLeastOneLODPinConnected)
		{
			// Set node to the left of this node
			// const FVector2D MakeMutableMeshNodePos = FVector2D(DefaultSpawnPosition.X - 400, GetNodePosY());
			UCONodeMutableSkeletalMeshMake* MakeMutableMeshNode = Cast<UCONodeMutableSkeletalMeshMake>(FCustomizableObjectSchemaAction_NewNode::CreateNode(Graph, nullptr, DefaultSpawnPosition, Cast<UEdGraphNode>(NewObject<UCONodeMutableSkeletalMeshMake>())));
			
			// Connect both nodes
			MakeMutableMeshNode->SkeletalMeshPin.Get()->MakeLinkTo(MakeMeshNode->SkeletalMeshPin.Get(), false);
			
			// Connect to this new node all the connections set in the current LODArrayPin and remove them from the current pin
			const uint16 DefaultAmountOfLodPins = MakeMutableMeshNode->LODPins.Num(); 
			for (uint16 LODIndex = DefaultAmountOfLodPins; LODIndex < NumLODs_DEPRECATED; ++LODIndex)
			{
				const FString LODName = FString::Printf(TEXT("LOD %d"), LODIndex);
				
				UEdGraphPin* LODPin = MakeMutableMeshNode->CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_MeshSection, FName(*LODName), FText::FromString(LODName));
				LODPin->PinType.ContainerType = EPinContainerType::Array;
				
				MakeMutableMeshNode->LODPins.Add(LODPin);
			}

			check(MakeMutableMeshNode->LODPins.Num() == LODPins_DEPRECATED.Num());
			
			// At this point all lod pins have been generated so it should be ok to link them with the old data from this node
			for (uint16 LODIndex = 0; LODIndex < NumLODs_DEPRECATED; ++LODIndex)
			{
				UEdGraphPin* MakeNodeLODPin = MakeMutableMeshNode->LODPins[LODIndex].Get();
				UEdGraphPin* ThisNodeLODPin = LODPins_DEPRECATED[LODIndex].Get();

				// Se the sections for the make node and then reset the said connections from this node
				for (UEdGraphPin* LinkedToPin : ThisNodeLODPin->LinkedTo)
				{
					MakeNodeLODPin->MakeLinkTo(LinkedToPin, false);
				}
				
				ThisNodeLODPin->BreakAllPinLinks(false, false);
			}

			Graph->NotifyNodeChanged(MakeMutableMeshNode);
			
			// Move this to a side and leave the new node the position it has
			SetNodePosX(DefaultSpawnPosition.X + Separation * 2);
			MakeMeshNode->SetNodePosX(DefaultSpawnPosition.X + Separation);
		}
		
		// Now remove the deprecated LODPins from this node
		for (FEdGraphPinReference LODPinRef : LODPins_DEPRECATED)
		{
			UEdGraphPin* LodPin = LODPinRef.Get();
			check(LodPin);
			CustomRemovePin(*LodPin);
		}
		
		Graph->NotifyNodeChanged(MakeMeshNode);
		Graph->NotifyNodeChanged(this);
	}
}


void UCustomizableObjectNodeComponentMesh::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);

	// Mesh Component Pins
	OverlayMaterialPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Material, TEXT("Overlay Material_Input_Pin"), LOCTEXT("OverlayMaterial", "Overlay Material"));
	OverlayMaterialPin.Get()->PinToolTip = "Pin for an Overlay Material from a Table Node"; 
	
	SkeletalMeshPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh_Passthrough);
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


bool UCustomizableObjectNodeComponentMesh::CanConnect(const UEdGraphPin* InOwnedInputPin, const UEdGraphPin* InOutputPin,
	bool& bOutIsOtherNodeBlocklisted, bool& bOutArePinsCompatible) const
{
	if (!Super::CanConnect(InOwnedInputPin, InOutputPin, bOutIsOtherNodeBlocklisted, bOutArePinsCompatible))
	{
		return false;
	}

	if (InOwnedInputPin == SkeletalMeshPin.Get())
	{
		const UEdGraphNode* OutputPinOwningNode = InOutputPin->GetOwningNode();
		bOutIsOtherNodeBlocklisted = !OutputPinOwningNode->IsA(UCONodeSkeletalMeshMake::StaticClass());		// prevent connections to any kind of node that it is not the make one
		return !bOutIsOtherNodeBlocklisted;
	}

	return false;
}


int32 UCustomizableObjectNodeComponentMesh::GetNumLODs()
{
	return NumLODs_DEPRECATED;
}


const TArray<FEdGraphPinReference>& UCustomizableObjectNodeComponentMesh::GetLODPins() const
{
	return LODPins_DEPRECATED;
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


const UCONodeSkeletalMeshMake* UCustomizableObjectNodeComponentMesh::GetConnectedSkeletalMeshMakeNode(TArray<const UCustomizableObjectNodeMacroInstance*>& MacroContext) const
{
	if (const UEdGraphPin* MeshPin = SkeletalMeshPin.Get())
	{
		if (const UEdGraphPin* LinkedPin = FollowInputPin(*MeshPin))
		{
			const UEdGraphPin* SkeletalMeshMakeOutputPin = GraphTraversal::FindIOPinSourceThroughMacroContext(*LinkedPin, &MacroContext);

			if (const UCONodeSkeletalMeshMake* MakeNode = SkeletalMeshMakeOutputPin ? Cast<UCONodeSkeletalMeshMake>(SkeletalMeshMakeOutputPin->GetOwningNode()) : nullptr)
			{
				return MakeNode;
			}
		}
	}
	
	return nullptr;
}


const UCONodeMutableSkeletalMeshMake* UCustomizableObjectNodeComponentMesh::GetConnectedMutableSkeletalMeshMakeNode(TArray<const UCustomizableObjectNodeMacroInstance*>& MacroContext) const
{
	if (const UCONodeSkeletalMeshMake* MakeSkeletalMeshNode = GetConnectedSkeletalMeshMakeNode(MacroContext))
	{
		return MakeSkeletalMeshNode->GetConnectedMutableSkeletalMeshMakeNode(MacroContext);
	}
	
	return nullptr;
}


#undef LOCTEXT_NAMESPACE
