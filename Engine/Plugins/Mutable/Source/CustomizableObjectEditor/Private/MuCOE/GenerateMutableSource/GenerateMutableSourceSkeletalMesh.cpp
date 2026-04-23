// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateMutableSourceSkeletalMesh.h"

#include "GenerateMutableSource.h"
#include "GenerateMutableSourceMaterial.h"
#include "GenerateMutableSourceSurface.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CONodeMutableSkeletalMeshMerge.h"
#include "MuCOE/Nodes/CONodeMutableSkeletalMeshModify.h"
#include "MuCOE/Nodes/CustomizableObjectNodeComponentPassthroughMesh.h"
#include "MuCOE/Nodes/CustomizableObjectNodeModifierBase.h"
#include "MuCOE/Nodes/CustomizableObjectNodeSkeletalMeshParameter.h"
#include "MuR/MutableTrace.h"
#include "MuT/NodeSkeletalMeshModify.h"
#include "MuT/NodeSkeletalMeshParameter.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


namespace UE::Mutable::Private
{
	Ptr<NodeSkeletalMeshParameter> GenerateMutableSourceSkeletalMeshParameter(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)
	{
		check(Pin)
		RETURN_ON_CYCLE(*Pin, GenerationContext)

		CheckNode(*Pin, GenerationContext);
	
		UCustomizableObjectNodeParameter* ParameterNode = CastChecked<UCustomizableObjectNodeParameter>(Pin->GetOwningNode());

		Ptr<NodeSkeletalMeshParameter> Result;

		const FGeneratedParameterKey Key = { ParameterNode->NodeGuid, ParameterNode->GetParameterName(&GenerationContext.MacroNodesStack) };
		if (const Ptr<NodeSkeletalMeshParameter>* GeneratedSkeletalMeshParameter = GenerationContext.GeneratedSkeletalMeshParameters.Find(Key))
		{
			return GeneratedSkeletalMeshParameter->get();
		}
	
		if (const UCustomizableObjectNodeSkeletalMeshParameter* TypedNodeParam = Cast<UCustomizableObjectNodeSkeletalMeshParameter>(ParameterNode))
		{
			Ptr<NodeSkeletalMeshParameter> SkeletalMeshNode = new NodeSkeletalMeshParameter();

			SkeletalMeshNode->Name = TypedNodeParam->GetParameterName(&GenerationContext.MacroNodesStack);
			SkeletalMeshNode->UID = GenerationContext.GetNodeIdUnique(ParameterNode).ToString();
		
			GenerationContext.SkeletalMeshParameterDefaultValues.Add(TypedNodeParam->GetParameterName(&GenerationContext.MacroNodesStack), LoadObject(TypedNodeParam->DefaultValue));

			GenerationContext.ParameterUIDataMap.Add(TypedNodeParam->GetParameterName(&GenerationContext.MacroNodesStack), FMutableParameterData(
				TypedNodeParam->ParamUIMetadata,
				EMutableParameterType::SkeletalMesh));

			Result = SkeletalMeshNode;
		}
		else
		{
			GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), ParameterNode);
		}

		if (Result)
		{
			Result->SetMessageContext(ParameterNode);
		}
	
		GenerationContext.GeneratedSkeletalMeshParameters.Add(Key, Result);
		GenerationContext.GeneratedNodes.Add(ParameterNode);
	
		return Result;
	}


	Ptr<NodeSkeletalMeshNew> GenerateMutableSourceSkeletalMeshNew(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)
	{
		UEdGraphNode* Node = Pin->GetOwningNode();
		
		if (const ICustomizableObjectNodeComponentMeshInterface* TypedComponentMesh = Cast<ICustomizableObjectNodeComponentMeshInterface>(Node))
		{
			Ptr<NodeSkeletalMeshNew> SkeletalMeshNode = new NodeSkeletalMeshNew();
			
			TArray<FEdGraphPinReference> LODPins;
			{
				if (const UCustomizableObjectNodeComponentMesh* MeshComponentNode = Cast<UCustomizableObjectNodeComponentMesh>(Node))
				{
					const UCONodeMutableSkeletalMeshMake* ConnectedMutableSkeletalMeshMakeNode = MeshComponentNode->
						GetConnectedMutableSkeletalMeshMakeNode(GenerationContext.MacroNodesStack);
					
					if (ConnectedMutableSkeletalMeshMakeNode)
					{
						LODPins = ConnectedMutableSkeletalMeshMakeNode->LODPins;
					}
				}
				else
				{
					LODPins = TypedComponentMesh->GetLODPins();
				}
			}
			
			int32 FirstLOD = INDEX_NONE;

			const int32 NumLODPins = LODPins.Num();
			const int32 NumLODsInRoot = GenerationContext.NumLODs[GenerationContext.CurrentSkeletalMeshComponent];
			for (int32 CurrentLOD = 0; CurrentLOD < NumLODsInRoot; ++CurrentLOD)
			{
				GenerationContext.CurrentLOD = CurrentLOD;

				if (!SkeletalMeshNode->LODs.IsValidIndex(CurrentLOD))
				{
					SkeletalMeshNode->LODs.Add(new NodeLOD());
				}

				Ptr<NodeLOD> LODNode = SkeletalMeshNode->LODs[CurrentLOD];

				LODNode->SetMessageContext(&TypedComponentMesh);
				
				FirstLOD = CurrentLOD < NumLODPins && FirstLOD == INDEX_NONE ? CurrentLOD : FirstLOD;

				if (FirstLOD < 0)
				{
					continue;
				}

				if (GenerationContext.CurrentLOD < GenerationContext.FirstLODAvailable[GenerationContext.CurrentSkeletalMeshComponent])
				{
					continue;
				} 
			
				// Generate all relevant LODs for this object up until the current LODIndex.
				for (int32 LODIndex = FirstLOD; LODIndex <= CurrentLOD; ++LODIndex)
				{
					if (!LODPins.IsValidIndex(LODIndex))
					{
						continue;
					}
					
					const UEdGraphPin* LODPin = LODPins[LODIndex].Get();
					check(LODPin);
					
					GenerationContext.FromLOD = LODIndex;

					TArray<UEdGraphPin*> ConnectedLODPins = FollowInputPinArray(*LODPin);

					// Process non modifier nodes.
					for (UEdGraphPin* const ChildNodePin : ConnectedLODPins)
					{
						// Modifiers are shared for all components and are processed per LOD and not component.
						if (Cast<UCustomizableObjectNodeModifierBase>(ChildNodePin->GetOwningNode()))
						{
							FString Msg = FString::Printf(TEXT("The object has legacy modifier connections that cannot be generated. Their connections should be updated."));
							GenerationContext.Log(FText::FromString(Msg), TypedComponentMesh->GetOwningNode(), EMessageSeverity::Warning);
							continue;
						}
						
						Ptr<NodeSurface> SurfaceNode = GenerateMutableSourceSurface(ChildNodePin, GenerationContext);
						LODNode->Surfaces.Add(SurfaceNode);
					}
				}
			}

			// Clear the context state for LODs
			GenerationContext.CurrentLOD = 0;
			GenerationContext.FromLOD = 0;

			return SkeletalMeshNode;
		}
		
		else
		{
			GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), Node);
		}

		return {};
	}

	
	Ptr<NodeSkeletalMeshMerge> GenerateMutableSkeletalMeshMerge(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)
	{
		const UCONodeMutableSkeletalMeshMerge* Node = CastChecked<UCONodeMutableSkeletalMeshMerge>(Pin->GetOwningNode());
		
		Ptr<NodeSkeletalMeshMerge> Result = new NodeSkeletalMeshMerge();
		
		const UEdGraphPin* BaseMeshPin = Node->BaseSkeletalMeshPin.Get();
		check(BaseMeshPin);
		if (const UEdGraphPin* ConnectedBaseMeshPin = FollowInputPin(*BaseMeshPin))
		{
			Result->BaseSkeletalMesh = GenerateMutableSourceSkeletalMesh(ConnectedBaseMeshPin, GenerationContext);
		}
		else
		{
			const FText Message = LOCTEXT("CONodeSkeletalMeshMerge_BaseMeshConnectionNotFoundWarning","No connections could be found to the Base Skeletal Mesh input pin.");
			GenerationContext.Log(Message, Node, EMessageSeverity::Warning);
		}
		
		const UEdGraphPin* ToAddMeshPin = Node->ToAddSkeletalMeshPin.Get();
		check(ToAddMeshPin);
		if (const UEdGraphPin* ConnectedToAddMeshPin = FollowInputPin(*ToAddMeshPin))
		{
			Result->ToAddSkeletalMesh = GenerateMutableSourceSkeletalMesh(ConnectedToAddMeshPin, GenerationContext);
		}
		else
		{
			const FText Message = LOCTEXT("CONodeSkeletalMeshMerge_ToAddMeshConnectionNotFoundWarning","No connections could be found to the To Add Skeletal Mesh input pin.");
			GenerationContext.Log(Message, Node, EMessageSeverity::Warning);
		}
		
		return Result;
	}

	
	Ptr<NodeSkeletalMeshModify> GenerateMutableSkeletalMeshModify(const UCONodeMutableSkeletalMeshModify& Node, FMutableGraphGenerationContext& GenerationContext)
	{
		Ptr<NodeSkeletalMeshModify> Result = new NodeSkeletalMeshModify();
				
		const UEdGraphPin* BaseSkeletalMeshPin = Node.MutableSkeletalMeshPin.Get();
		check(BaseSkeletalMeshPin);
		if (const UEdGraphPin* ConnectedBaseSkeletalMeshPin = FollowInputPin(*BaseSkeletalMeshPin))
		{
			Result->SkeletalMesh = GenerateMutableSourceSkeletalMesh(ConnectedBaseSkeletalMeshPin, GenerationContext);
		}
		else
		{
			const FText Message = LOCTEXT("MutableSkeletalMeshModify_MissingSkeletalMeshConnection","Missing Skeletal Mesh Connection. Modify Skeletal Mesh Nodes requires a Skeletal Mesh.");
			GenerationContext.Log(Message, &Node, EMessageSeverity::Warning);
			return Result;
		}
		
		// Now iterate over the slot pins to set up the CoreNode Material overrides
		for (const UEdGraphPin* NodePin : Node.GetAllNonOrphanPins())
		{
			check(NodePin);
			
			if (!Node.IsSlotPin(*NodePin))
			{
				continue;
			}
						
			// Generate the material to be sued for the target slot
			if (const UEdGraphPin* MaterialPin = FollowInputPin(*NodePin))
			{
				// Get the name of the slot we want to set the material onto
				const FName TargetSlotName = Node.GetTargetSlotName(*NodePin);
			
				if (Result->SlotMaterials.Contains(TargetSlotName))
				{
					const FText Message = FText::Format(LOCTEXT("MutableSkeletalMeshModify_SlotNameAlreadyDefined","Target Slot Name '{0}' was defined multiple times. Only one of the entries will be used."), FText::FromName(TargetSlotName));
					GenerationContext.Log(Message, &Node, EMessageSeverity::Warning);
				}
				
				// Generate the provided material
				Ptr<NodeMaterial> MaterialNode = GenerateMutableSourceMaterial(MaterialPin, GenerationContext, FGenerationMaterialOptions());
				
				Result->SlotMaterials.Add(TargetSlotName, MaterialNode);
			}
		}
		
		return Result;
	}


	Ptr<NodeSkeletalMesh> GenerateMutableSourceSkeletalMesh(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)
	{
		MUTABLE_CPUPROFILER_SCOPE(GenerateMutableSourceSkeletalMesh);

		check(Pin)
		RETURN_ON_CYCLE(*Pin, GenerationContext)

		CheckNode(*Pin, GenerationContext);

		UCustomizableObjectNode* Node = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());
		
		FGeneratedSourceSkeletalMeshKey Key;
		Key.Pin = Pin;

		Ptr<NodeSkeletalMesh> Result;
		
		if (const FGeneratedSourceSkeletalMeshData* Generated = GenerationContext.GeneratedSourceSkeletalMesh.Find(Key))
		{
			return Generated->Node;
		}

		if (UCustomizableObjectNodeSkeletalMeshParameter* CONodeSkeletalMeshParameter = Cast<UCustomizableObjectNodeSkeletalMeshParameter>(Node))
		{
			Result = GenerateMutableSourceSkeletalMeshParameter(Pin, GenerationContext);
		}

		else if (const UCustomizableObjectNodeComponentMesh* ComponentMesh = Cast<UCustomizableObjectNodeComponentMesh>(Node))
		{
			Result = GenerateMutableSourceSkeletalMeshNew(Pin, GenerationContext);
		}

		else if (const UCONodeMutableSkeletalMeshMerge* SkeletalMeshMergeNode = Cast<UCONodeMutableSkeletalMeshMerge>(Node))
		{
			Result = GenerateMutableSkeletalMeshMerge(Pin, GenerationContext);
		}
		
		else if (const UCONodeMutableSkeletalMeshModify* SkeletalMeshModifyNode = Cast<UCONodeMutableSkeletalMeshModify>(Node))
		{
			Result = GenerateMutableSkeletalMeshModify(*SkeletalMeshModifyNode, GenerationContext);
		}
		
		else if (const UCustomizableObjectNodeComponentPassthroughMesh* ComponentPassthroughMesh = Cast<UCustomizableObjectNodeComponentPassthroughMesh>(Node))
		{
			if (const UEdGraphPin* ConnectedPin = FollowInputPin(*ComponentPassthroughMesh->SkeletalMeshPin.Get()))
			{
				Result = GenerateMutableSourceSkeletalMesh(ConnectedPin, GenerationContext);
			}
		}
		
		else
		{
			GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), Node);
		}
		
		if (Result)
		{
			Result->SetMessageContext(Node);
		}

		FGeneratedSourceSkeletalMeshData Data;
		Data.Node = Result;
		
		GenerationContext.GeneratedSourceSkeletalMesh.Add(Key, Data);
		GenerationContext.GeneratedNodes.Add(Node);

		return Result;
	}
}


#undef LOCTEXT_NAMESPACE
