// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateMutableSourceComponent.h"

#include "GenerateMutableSourceSkeletalMesh.h"
#include "GenerateMutableSourceSkeletalMeshObject.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSource.h"

#include "MuCOE/CustomizableObjectMacroLibrary/CustomizableObjectMacroLibrary.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSourceMesh.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSourceSurface.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSourceFloat.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSourceMacro.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSourceMaterial.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CustomizableObjectNodeComponentMesh.h"
#include "MuCOE/Nodes/CONodeModifierMutableSkeletalMeshMerge.h"
#include "MuCOE/Nodes/CustomizableObjectNodeComponentPassthroughMesh.h"
#include "MuCOE/Nodes/CustomizableObjectNodeComponentVariation.h"
#include "MuCOE/Nodes/CustomizableObjectNodeModifierBase.h"
#include "MuCOE/Nodes/CustomizableObjectNodeMacroInstance.h"
#include "MuCOE/Nodes/CustomizableObjectNodeTunnel.h"
#include "MuT/NodeComponent.h"
#include "MuT/NodeModifierSkeletalMeshMerge.h"
#include "MuT/NodeComponentNew.h"
#include "MuT/NodeComponentSwitch.h"
#include "MuT/NodeComponentVariation.h"
#include "MuT/NodeScalar.h"
#include "MuT/NodeSurfaceNew.h"
#include "MuT/NodeMaterialConstant.h"

#include "Rendering/SkeletalMeshLODModel.h"
#include "Interfaces/ITargetPlatform.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/Nodes/CONodeSwitch.h"


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponent> GenerateMutableSourceComponent(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)
{
	check(Pin)
	RETURN_ON_CYCLE(*Pin, GenerationContext)

	CheckNode(*Pin, GenerationContext);
	
	UCustomizableObjectNode* Node = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());

	const FGeneratedKey Key(reinterpret_cast<void*>(&GenerateMutableSourceComponent), *Pin, *Node, GenerationContext, false);
	if (const FGeneratedData* Generated = GenerationContext.Generated.Find(Key))
	{
		return static_cast<UE::Mutable::Private::NodeComponent*>(Generated->Node.get());
	}

	if (Node->IsNodeOutDatedAndNeedsRefresh())
	{
		Node->SetRefreshNodeWarning();
	}
	
	// Bool that determines if a node can be added to the cache of nodes.
	// Most nodes need to be added to the cache but there are some that don't. For example, MacroInstanceNodes
	bool bCacheNode = true;
	
	UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponent> Result;
	
	if (const UCustomizableObjectNodeComponentMesh* TypedComponentMesh = Cast<UCustomizableObjectNodeComponentMesh>(Node))
	{
		FSkeletalMeshComponentInfo* ComponentInfo = GenerationContext.CompilationContext->GetComponentInfo(TypedComponentMesh);
		if (ComponentInfo)
		{
			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponentNew> NodeComponentNew = new UE::Mutable::Private::NodeComponentNew();
			NodeComponentNew->Id = ComponentInfo->ComponentId;
			NodeComponentNew->SetMessageContext(Node);

			const FEdGraphPinReference MaterialAssetPin = TypedComponentMesh->GetOverlayMaterialAssetPin();
			if (const UEdGraphPin* ConnectedPin = MaterialAssetPin.Get() ? FollowInputPin(*MaterialAssetPin.Get()) : nullptr)
			{
				GenerationContext.CurrentMaterialParameterId = ConnectedPin->PinId.ToString();
				UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeMaterial> MaterialNode = GenerateMutableSourceMaterial(ConnectedPin, GenerationContext, FGenerationMaterialOptions());
				NodeComponentNew->OverlayMaterial = MaterialNode;
			}
			
			if (UEdGraphPin* ConnectedPin = FollowInputPin(*TypedComponentMesh->SkeletalMeshPin.Get()))
			{
				GenerationContext.CurrentSkeletalMeshComponent = ComponentInfo->ComponentId;
				
				FSourceSkeletalMeshObjectOptions Options;
				Options.ReferenceSkeletalMesh = TypedComponentMesh->ReferenceSkeletalMesh;
				NodeComponentNew->SkeletalMeshObject = UE::Mutable::Private::GenerateMutableSourceSkeletalMeshObject(ConnectedPin, GenerationContext, Options);
				
				GenerationContext.CurrentSkeletalMeshComponent = INDEX_NONE;
			}
			
			Result = NodeComponentNew;
		}
	}

	
	else if (const UCustomizableObjectNodeComponentPassthroughMesh* TypedComponentPassthroughMesh = Cast<UCustomizableObjectNodeComponentPassthroughMesh>(Node)) // TODO SKMPIN Remove. Merged with the other component
	{
		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponentNew> ComponentNode = new UE::Mutable::Private::NodeComponentNew;

		const FName& ComponentName = TypedComponentPassthroughMesh->GetComponentName(&GenerationContext.MacroNodesStack);
		ComponentNode->Id = GenerationContext.ComponentNames.Add(ComponentName);
		
		if (UEdGraphPin* ConnectedPin = FollowInputPin(*TypedComponentPassthroughMesh->SkeletalMeshPin.Get()))
		{
			ComponentNode->SkeletalMeshObject = UE::Mutable::Private::GenerateMutableSourceSkeletalMeshObject(ConnectedPin, GenerationContext, {});
		}

		// Overlay material (applied to the whole component)
		if (UEdGraphPin* OverlayMaterialPin = TypedComponentPassthroughMesh->OverlayMaterialPin.Get())
		{
			if (const UEdGraphPin* ConnectedPin = FollowInputPin(*OverlayMaterialPin))
			{
				UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeMaterial> MaterialNode = 
					GenerateMutableSourceMaterial(ConnectedPin,GenerationContext, FGenerationMaterialOptions());
				
				ComponentNode->OverlayMaterial = MaterialNode;
			}
		}
		
		// Override/Overlay Material slots
		TArray<FName> ProcessedOverrideMaterialSlotNames;
		TArray<FName> ProcessedOverlayMaterialSlotNames;
		for (const FEdGraphPinReference& InputMaterialPinReference : TypedComponentPassthroughMesh->MaterialSlotPins)
		{
			// Material node
			if (const UEdGraphPin* MaterialOverridePin = InputMaterialPinReference.Get())
			{
				if (const UEdGraphPin* ConnectedPin = FollowInputPin(*MaterialOverridePin))
				{
					const UCONodeComponentPassthroughMeshMaterialPinData& OverrideMaterialPinData =
						TypedComponentPassthroughMesh->GetPinData<UCONodeComponentPassthroughMeshMaterialPinData>(*MaterialOverridePin);
					
					const FName TargetMaterialSlotName = OverrideMaterialPinData.TargetMaterialSlotName;
					
					// Skip invalid slot names (None)
					if (TargetMaterialSlotName.IsNone())
					{
						GenerationContext.Log(LOCTEXT("NoneMaterialSlotName", "'None' is not a valid Material slot name."), Node, EMessageSeverity::Error);
						continue;
					}
					
					const FName TargetMaterialOperationName = InputMaterialPinReference.Get()->PinType.PinSubCategory;
					
					bool bSlotMaterialOperationAlreadyFound = false;
					if (TargetMaterialOperationName == UEdGraphSchema_CustomizableObject::PSC_Material_Override)
					{
						bSlotMaterialOperationAlreadyFound = ProcessedOverrideMaterialSlotNames.Contains(TargetMaterialSlotName);
					}
					else if (TargetMaterialOperationName == UEdGraphSchema_CustomizableObject::PSC_Material_Overlay)
					{
						bSlotMaterialOperationAlreadyFound = ProcessedOverlayMaterialSlotNames.Contains(TargetMaterialSlotName);
					}
					
					// Skip repeated slot operations. 
					if (bSlotMaterialOperationAlreadyFound)
					{
						const FText FriendlyOperationTypeName = UEdGraphSchema_CustomizableObject::GetPinSubCategoryFriendlyName(TargetMaterialOperationName);
						GenerationContext.Log(FText::Format(LOCTEXT("RepeatedMaterialSlot", "The slot with '{0}' name and '{1}' type has been defined multiple times."), FText::FromName(TargetMaterialSlotName), FriendlyOperationTypeName), Node, EMessageSeverity::Error);
						continue;
					}
				
					const UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeMaterial> MaterialNode = 
						GenerateMutableSourceMaterial(ConnectedPin, GenerationContext, FGenerationMaterialOptions());
					
					if (MaterialNode)
					{
						if (TargetMaterialOperationName == UEdGraphSchema_CustomizableObject::PSC_Material_Override)
						{
							ComponentNode->OverrideMaterials.Add(TargetMaterialSlotName, MaterialNode);
							ProcessedOverrideMaterialSlotNames.Add(TargetMaterialSlotName);
						}
						else if (TargetMaterialOperationName == UEdGraphSchema_CustomizableObject::PSC_Material_Overlay)
						{
							ComponentNode->OverlayMaterials.Add(TargetMaterialSlotName, MaterialNode);
							ProcessedOverlayMaterialSlotNames.Add(TargetMaterialSlotName);
						}
					}
				}
			}
		}
		
		Result = ComponentNode;
	}
	
	else if (const UCONodeSwitch* TypedNodeSwitch = CastSwitch(Node, UEdGraphSchema_CustomizableObject::PC_Component))
	{
		// Using a lambda so control flow is easier to manage.
		Result = [&]()
			{
				const UEdGraphPin* SwitchParameter = TypedNodeSwitch->SwitchParameterPinReference.Get();

				// Check Switch Parameter arity preconditions.
				if (const UEdGraphPin* EnumPin = FollowInputPin(*SwitchParameter))
				{
					UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeScalar> SwitchParam = GenerateMutableSourceFloat(EnumPin, GenerationContext);

					// Switch Param not generated
					if (!SwitchParam)
					{
						// Warn about a failure.
						const FText Message = LOCTEXT("FailedToGenerateSwitchParam", "Could not generate switch enum parameter. Please refresh the switch node and connect an enum.");
						GenerationContext.Log(Message, Node);

						return Result;
					}

					if (SwitchParam->GetType() != UE::Mutable::Private::NodeScalarEnumParameter::GetStaticType())
					{
						const FText Message = LOCTEXT("WrongSwitchParamType", "Switch parameter of incorrect type.");
						GenerationContext.Log(Message, Node);

						return Result;
					}

					{
						const UE::Mutable::Private::NodeScalarEnumParameter* EnumParameter = static_cast<UE::Mutable::Private::NodeScalarEnumParameter*>(SwitchParam.get());
						
						if (!DoOptionsMatchEnum(*TypedNodeSwitch, *EnumParameter))
						{
							const FText Message = LOCTEXT("MismatchedSwitch", "Switch enum and switch node have different options. Please refresh the switch node to make sure the outcomes are labeled properly.");
							GenerationContext.Log(Message, Node);
							Node->SetRefreshNodeWarning();
						}
					}
					
					const int32 NumSwitchOptions = TypedNodeSwitch->SwitchPins.Num();

					UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponentSwitch> SwitchNode = new UE::Mutable::Private::NodeComponentSwitch;
					SwitchNode->Parameter = SwitchParam;
					SwitchNode->Options.SetNum(NumSwitchOptions);

					for (int32 SelectorIndex = 0; SelectorIndex < NumSwitchOptions; ++SelectorIndex)
					{
						if (const UEdGraphPin* ConnectedPin = FollowInputPin(*TypedNodeSwitch->SwitchPins[SelectorIndex].Get()))
						{
							UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponent> ChildNode = GenerateMutableSourceComponent(ConnectedPin, GenerationContext);
							if (ChildNode)
							{
								SwitchNode->Options[SelectorIndex] = ChildNode;
							}
							else
							{
								// Probably ok
							}
						}
					}

					Result = SwitchNode;
					return Result;
				}
				else
				{
					GenerationContext.Log(LOCTEXT("NoEnumParamInSwitch", "Switch nodes must have an enum switch parameter. Please connect an enum and refresh the switch node."), Node);
					return Result;
				}
			}(); // invoke lambda.
	}

	else if (const UCustomizableObjectNodeComponentVariation* TypedNodeVar = Cast<UCustomizableObjectNodeComponentVariation>(Node))
	{
		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponentVariation> SurfNode = new UE::Mutable::Private::NodeComponentVariation();
		Result = SurfNode;

		for (const UEdGraphPin* ConnectedPin : FollowInputPinArray(*TypedNodeVar->DefaultPin()))
		{
			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponent> ChildNode = GenerateMutableSourceComponent(ConnectedPin, GenerationContext);
			if (ChildNode)
			{
				SurfNode->DefaultComponent = ChildNode;
			}
			else
			{
				GenerationContext.Log(LOCTEXT("ComponentFailed", "Component generation failed."), Node);
			}
		}

		const int32 NumVariations = TypedNodeVar->GetNumVariations();
		SurfNode->Variations.SetNum(NumVariations);
		for (int VariationIndex = 0; VariationIndex < NumVariations; ++VariationIndex)
		{
			UE::Mutable::Private::NodeSurfacePtr VariationSurfaceNode;

			if (UEdGraphPin* VariationPin = TypedNodeVar->VariationPin(VariationIndex))
			{
				SurfNode->Variations[VariationIndex].Tag = TypedNodeVar->GetVariationTag(VariationIndex, &GenerationContext.MacroNodesStack);
				for (const UEdGraphPin* ConnectedPin : FollowInputPinArray(*VariationPin))
				{
					// Is it a modifier?
					UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponent> ChildNode = GenerateMutableSourceComponent(ConnectedPin, GenerationContext);
					if (ChildNode)
					{
						SurfNode->Variations[VariationIndex].Component = ChildNode;
					}
					else
					{
						GenerationContext.Log(LOCTEXT("ComponentFailed", "Component generation failed."), Node);
					}
				}
			}
		}
	}

	else if (const UCustomizableObjectNodeMacroInstance* TypedNodeMacro = Cast<UCustomizableObjectNodeMacroInstance>(Node))
	{
		bCacheNode = false;

		Result = GenerateMutableSourceMacro<UE::Mutable::Private::NodeComponent>(*Pin, GenerationContext, GenerateMutableSourceComponent);
	}

	else if (const UCustomizableObjectNodeTunnel* TypedNodeTunnel = Cast<UCustomizableObjectNodeTunnel>(Node))
	{
		bCacheNode = false;
		Result = GenerateMutableSourceMacro<UE::Mutable::Private::NodeComponent>(*Pin, GenerationContext, GenerateMutableSourceComponent);
	}

	else
	{
		GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), Node);
		ensure(false);
	}

	if (bCacheNode)
	{
		GenerationContext.Generated.Add(Key, FGeneratedData(Node, Result));
		GenerationContext.GeneratedNodes.Add(Node);
	}

	if (Result)
	{
		Result->SetMessageContext(Node);
	}

	return Result;
}


void FirstPass(UCustomizableObjectNodeComponentMesh& ComponentNode, FMutableGraphGenerationContext& GenerationContext)
{	
	USkeletalMesh* RefSkeletalMesh = ComponentNode.ReferenceSkeletalMesh;
	if (!RefSkeletalMesh)
	{
		GenerationContext.Log(LOCTEXT("NoReferenceMeshObjectTab", "Missing reference Skeletal Mesh"), &ComponentNode, EMessageSeverity::Error);
		return;
	}
	
	USkeleton* RefSkeleton = RefSkeletalMesh->GetSkeleton();
	if (!RefSkeleton)
	{
		const FText Msg = FText::Format(LOCTEXT("NoReferenceSkeleton", "Missing skeleton in the reference mesh [{0}]"), FText::FromString(GenerationContext.CustomizableObjectWithCycle->GetPathName()));
		GenerationContext.Log(Msg, &ComponentNode, EMessageSeverity::Error);
		return;
	}
	
	TArray<const UCustomizableObjectNodeMacroInstance*> LocalMacroContext = GenerationContext.MacroNodesStack;

	const FName ComponentName = ComponentNode.GetComponentName(&GenerationContext.MacroNodesStack);
	UE::Mutable::Private::FComponentId ComponentId = GenerationContext.ComponentNames.Add(ComponentName);
	
	// Add a new entry to the list of Component Infos
	FSkeletalMeshComponentInfo ComponentInfo;
	ComponentInfo.ComponentName = ComponentName;
	ComponentInfo.ComponentId = ComponentId;
	ComponentInfo.Node = &ComponentNode;
	ComponentInfo.MacroContext = GenerationContext.MacroNodesStack;
	
	if (RefSkeletalMesh && RefSkeleton)
	{
		ComponentInfo.RefSkeletalMesh = TStrongObjectPtr(RefSkeletalMesh);
		ComponentInfo.RefSkeleton = RefSkeleton;

		const int32 NumBones = RefSkeleton->GetReferenceSkeleton().GetRawBoneNum();
		ComponentInfo.BoneNamesToPathHash.Reserve(NumBones);

		const TArray<FMeshBoneInfo>& Bones = RefSkeleton->GetReferenceSkeleton().GetRawRefBoneInfo();

		for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			const FMeshBoneInfo& Bone = Bones[BoneIndex];

			// Retrieve parent bone name and respective hash, root-bone is assumed to have a parent hash of 0
			const FName ParentName = Bone.ParentIndex != INDEX_NONE ? Bones[Bone.ParentIndex].Name : NAME_None;
			const uint32 ParentHash = Bone.ParentIndex != INDEX_NONE ? GetTypeHash(ParentName) : 0;

			// Look-up the path-hash from root to the parent bone
			const uint32* ParentPath = ComponentInfo.BoneNamesToPathHash.Find(ParentName);
			const uint32 ParentPathHash = ParentPath ? *ParentPath : 0;

			// Append parent hash to path to give full path hash to current bone
			const uint32 BonePathHash = HashCombine(ParentPathHash, ParentHash);

			// Add path hash to current bone
			ComponentInfo.BoneNamesToPathHash.Add(Bone.Name, BonePathHash);
		}
	}

	GenerationContext.CompilationContext->ComponentInfos.Add(ComponentInfo);

	// Make sure the Skeleton from the reference mesh is added to the list of referenced Skeletons.
	GenerationContext.CompilationContext->ReferencedSkeletons.Add(RefSkeleton);
}


#undef LOCTEXT_NAMESPACE

