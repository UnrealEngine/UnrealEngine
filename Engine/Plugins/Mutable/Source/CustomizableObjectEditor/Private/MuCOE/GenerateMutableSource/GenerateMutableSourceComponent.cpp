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
#include "MuCOE/Nodes/CustomizableObjectNodeComponentMeshAddTo.h"
#include "MuCOE/Nodes/CustomizableObjectNodeComponentPassthroughMesh.h"
#include "MuCOE/Nodes/CustomizableObjectNodeComponentVariation.h"
#include "MuCOE/Nodes/CustomizableObjectNodeModifierBase.h"
#include "MuCOE/Nodes/CustomizableObjectNodeMacroInstance.h"
#include "MuCOE/Nodes/CustomizableObjectNodeTunnel.h"
#include "MuT/NodeComponent.h"
#include "MuT/NodeComponentEdit.h"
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
				NodeComponentNew->SkeletalMesh = UE::Mutable::Private::GenerateMutableSourceSkeletalMesh(ConnectedPin, GenerationContext);
				GenerationContext.CurrentSkeletalMeshComponent = INDEX_NONE;
			}
			
			Result = NodeComponentNew;
		}
	}

	else if (const UCustomizableObjectNodeComponentMeshAddTo* TypedComponentMeshExtend = Cast<UCustomizableObjectNodeComponentMeshAddTo>(Node)) // TODO SKMPIN move to GenerateMutableSourceModifier
	{
		const FName& ParentComponentName = TypedComponentMeshExtend->GetParentComponentName(&GenerationContext.MacroNodesStack);
		const UE::Mutable::Private::FComponentId ComponentId = GenerationContext.ComponentNames.IndexOfByKey(ParentComponentName);
		
		FSkeletalMeshComponentInfo* ComponentInfo = GenerationContext.CompilationContext->GetComponentInfo(ComponentId);
		if (ComponentInfo)
		{
			const UCustomizableObjectNodeComponentMesh* TypedParentComponentMesh = ComponentInfo->Node;

			TArray<const UCustomizableObjectNodeMacroInstance*> ComponentMacroContext = ComponentInfo->MacroContext;
			const UCONodeSkeletalMeshMake* ConnectedMakeSkeletalMeshNode = TypedParentComponentMesh->GetConnectedSkeletalMeshMakeNode(
				ComponentMacroContext); // TODO SKMPN UCustomizableObjectNodeComponentMeshAddTo should point directly to the UCONodeSkeletalMeshMake
			
			// Failure would mean that FirstPass did generate a componentInfo object for an invalid case 
			// (not SKM connected from where to get the LOD count)
			check(ConnectedMakeSkeletalMeshNode);
			
			if (TypedComponentMeshExtend->NumLODs > ConnectedMakeSkeletalMeshNode->NumLODs)
			{
				const FText Msg = FText::Format(LOCTEXT("ExtendMeshComponentLODs", "Add To Mesh Component can not have more LODs than its parent Mesh Component [{0}]."), FText::FromName(ParentComponentName));
				GenerationContext.Log(Msg, TypedComponentMeshExtend, EMessageSeverity::Warning);
			}

			// Swap the macro context since this component can be in another macro
			TArray<const UCustomizableObjectNodeMacroInstance*> MacroContextCopy = GenerationContext.MacroNodesStack;
			GenerationContext.MacroNodesStack = ComponentInfo->MacroContext;

			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponent> ParentNodeComponent = GenerateMutableSourceComponent(TypedParentComponentMesh->OutputPin.Get(), GenerationContext);

			// Get the parent name using the parent's macro context
			GenerationContext.CurrentSkeletalMeshComponent = ComponentInfo->ComponentId;

			// Restore GenerationContext MacroContext
			GenerationContext.MacroNodesStack = MacroContextCopy;

			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponentEdit> NodeComponentEdit = new UE::Mutable::Private::NodeComponentEdit();
			NodeComponentEdit->Parent = ParentNodeComponent.get();
			NodeComponentEdit->SetMessageContext(TypedComponentMeshExtend);
			
			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeSkeletalMeshNew> SkeletalMeshNode = new UE::Mutable::Private::NodeSkeletalMeshNew();
			
			int32 FirstLOD = INDEX_NONE;

			const TArray<FEdGraphPinReference>& LODPins = TypedComponentMeshExtend->GetLODPins();
			const int32 NumLODPins = LODPins.Num();
			const int32 NumLODsInRoot = GenerationContext.NumLODs[GenerationContext.CurrentSkeletalMeshComponent];
			for (int32 CurrentLOD = 0; CurrentLOD < NumLODsInRoot; ++CurrentLOD)
			{
				GenerationContext.CurrentLOD = CurrentLOD;

				if (!SkeletalMeshNode->LODs.IsValidIndex(CurrentLOD))
				{
					SkeletalMeshNode->LODs.Add(new UE::Mutable::Private::NodeLOD());
				}

				UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeLOD> LODNode = SkeletalMeshNode->LODs[CurrentLOD];

				LODNode->SetMessageContext(TypedComponentMeshExtend);
				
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
							GenerationContext.Log(FText::FromString(Msg), TypedComponentMeshExtend->GetOwningNode(), EMessageSeverity::Warning);
							continue;
						}

						UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeSurface> SurfaceNode = GenerateMutableSourceSurface(ChildNodePin, GenerationContext);
						LODNode->Surfaces.Add(SurfaceNode);
					}
				}
			}

			// Clear the context state for LODs
			GenerationContext.CurrentLOD = 0;
			GenerationContext.FromLOD = 0;

			NodeComponentEdit->SkeletalMesh = SkeletalMeshNode;
			
			GenerationContext.CurrentSkeletalMeshComponent = INDEX_NONE;
			
			Result = NodeComponentEdit;	
		}
		else
		{
			FText Msg = FText::Format(LOCTEXT("ExtendMeshComponent", "Can not find parent Mesh Component {0}."), FText::FromName(ParentComponentName));
			GenerationContext.Log(Msg, TypedComponentMeshExtend, EMessageSeverity::Error);
		}
	}
	
	else if (const UCustomizableObjectNodeComponentPassthroughMesh* TypedComponentPassthroughMesh = Cast<UCustomizableObjectNodeComponentPassthroughMesh>(Node)) // TODO SKMPIN Remove. Merged with the other component
	{
		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponentNew> ComponentNode = new UE::Mutable::Private::NodeComponentNew;

		const FName& ComponentName = TypedComponentPassthroughMesh->GetComponentName(&GenerationContext.MacroNodesStack);
		ComponentNode->Id = GenerationContext.ComponentNames.Add(ComponentName);
		
		if (UEdGraphPin* ConnectedPin = FollowInputPin(*TypedComponentPassthroughMesh->SkeletalMeshPin.Get()))
		{
			ComponentNode->SkeletalMeshObject = UE::Mutable::Private::GenerateMutableSourceSkeletalMeshObject(ConnectedPin, GenerationContext);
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

	const UCONodeSkeletalMeshMake* ConnectedMakeSkeletalMeshNode = ComponentNode.GetConnectedSkeletalMeshMakeNode(LocalMacroContext); // TODO SKMPIN Remove
	if (!ConnectedMakeSkeletalMeshNode)
	{
		const FText Msg = FText::Format(LOCTEXT("NoSkeletalMeshPinConnected", "Missing connection to Skeletal Mesh Make node. [{0}]"), FText::FromString(GenerationContext.CustomizableObjectWithCycle->GetPathName()));
		GenerationContext.Log(Msg, &ComponentNode, EMessageSeverity::Error);
		return;
	}
	
	// Fill the basic LOD Settings
	uint8 NumLODs = ConnectedMakeSkeletalMeshNode->NumLODs;
	check(NumLODs > 0);
	
	// NumLODsInRoot
	int32 MaxRefMeshLODs = ComponentNode.ReferenceSkeletalMesh->GetLODNum();
	if (MaxRefMeshLODs < NumLODs)
	{
		const FString Msg = FString::Printf(TEXT("The object has %d LODs but the reference mesh only %d. Resulting objects will have %d LODs."),
			NumLODs, MaxRefMeshLODs, MaxRefMeshLODs);
		GenerationContext.Log(FText::FromString(Msg), &ComponentNode, EMessageSeverity::Warning);
		NumLODs = MaxRefMeshLODs;
	}
	
	const FMutableLODSettings& LODSettings = ConnectedMakeSkeletalMeshNode->LODSettings;
	
	uint8 FirstLODAvailable = MAX_MESH_LOD_COUNT;
	
	// Find the MinLOD available for the target platform
	if (RefSkeletalMesh->IsMinLodQualityLevelEnable()) // Engine global setting. Current implementation has nothing to do with the USkeletalMesh.
	{
		// Array of Quality values for each of the scalability settings. The valid values go from [0,4] each one representing one Scalability setting:
		//		0 = Low
		//		4 = Cine = Cinematic
		FSupportedQualityLevelArray SupportedQualityLevels = LODSettings.MinQualityLevelLOD.GetSupportedQualityLevels(*GenerationContext.CompilationContext->Options.TargetPlatform->GetPlatformInfo().IniPlatformName.ToString());
			
		// If no scalability settings are found, use the MaxLOD as the MinLOD to be used.
		int32 MinValue = NumLODs - 1;
		for (const int32& QualityLevel : SupportedQualityLevels)
		{
			// check if we have data for the supported quality level or set to default.
			if (LODSettings.MinQualityLevelLOD.IsQualityLevelValid(QualityLevel))
			{
				MinValue = FMath::Min(LODSettings.MinQualityLevelLOD.GetValueForQualityLevel(QualityLevel), MinValue);
			}
			else 
			{
				MinValue = LODSettings.MinQualityLevelLOD.GetDefault();
				break;
			}
		}

		FirstLODAvailable = FMath::Max(0, MinValue);
	}
	else
	{
		FirstLODAvailable = LODSettings.MinLOD.GetValueForPlatform(*GenerationContext.CompilationContext->Options.TargetPlatform->IniPlatformName());
	}

	FirstLODAvailable = FMath::Clamp(FirstLODAvailable, 0, NumLODs - 1);

	uint8 NumMaxLODsToStream = 0;

	// Find the streaming settings for the target platform
	if (LODSettings.bOverrideLODStreamingSettings)
	{
		if (LODSettings.bEnableLODStreaming.GetValueForPlatform(*GenerationContext.CompilationContext->Options.TargetPlatform->IniPlatformName()))
		{
			NumMaxLODsToStream = LODSettings.NumMaxStreamedLODs.GetValueForPlatform(*GenerationContext.CompilationContext->Options.TargetPlatform->IniPlatformName());
		}
	}
	else if(ComponentNode.ReferenceSkeletalMesh)
	{
		if (RefSkeletalMesh->GetEnableLODStreaming(GenerationContext.CompilationContext->Options.TargetPlatform))
		{
			NumMaxLODsToStream = static_cast<uint8>(RefSkeletalMesh->GetMaxNumStreamedLODs(GenerationContext.CompilationContext->Options.TargetPlatform));
		}
	}

	NumMaxLODsToStream = FMath::Clamp(NumMaxLODsToStream, 0, NumLODs - 1);

	const FName ComponentName = ComponentNode.GetComponentName(&GenerationContext.MacroNodesStack);
	UE::Mutable::Private::FComponentId ComponentId = GenerationContext.ComponentNames.Add(ComponentName);

	GenerationContext.NumLODs.Add(ComponentId, NumLODs);
	GenerationContext.FirstLODAvailable.Add(ComponentId, FirstLODAvailable);
	GenerationContext.NumMaxLODsToStream.Add(ComponentId, NumMaxLODsToStream);
	
	// Add a new entry to the list of Component Infos
	FSkeletalMeshComponentInfo ComponentInfo;
	ComponentInfo.ComponentName = ComponentName;
	ComponentInfo.ComponentId = ComponentId;
	ComponentInfo.Node = &ComponentNode;
	ComponentInfo.MacroContext = GenerationContext.MacroNodesStack;
	ComponentInfo.LODSettings = LODSettings;
	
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

	ComponentInfo.BonesToRemovePerLOD.SetNum(NumLODs);

	TMap<FName, bool> BonesToRemove;
	
	const TArray<FLODReductionSettings>& LODReductionSettings = ConnectedMakeSkeletalMeshNode->LODReductionSettings;
	const int32 ComponentSettingsLODCount = LODReductionSettings.Num();
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		if (LODIndex < ComponentSettingsLODCount)
		{
			const FLODReductionSettings& LODReductionSetting = LODReductionSettings[LODIndex];

			for (const FBoneToRemove& Bone : LODReductionSetting.BonesToRemove)
			{
				if (bool* bOnlyRemoveChildren = BonesToRemove.Find(Bone.BoneName))
				{
					// Removed by a previous LOD
					*bOnlyRemoveChildren = (*bOnlyRemoveChildren) && Bone.bOnlyRemoveChildren;
				}
				else
				{
					BonesToRemove.Add(Bone.BoneName, Bone.bOnlyRemoveChildren);
				}
			}
		}
		
		ComponentInfo.BonesToRemovePerLOD[LODIndex] = BonesToRemove;
	}

	GenerationContext.CompilationContext->ComponentInfos.Add(ComponentInfo);

	// Make sure the Skeleton from the reference mesh is added to the list of referenced Skeletons.
	GenerationContext.CompilationContext->ReferencedSkeletons.Add(RefSkeleton);
}


#undef LOCTEXT_NAMESPACE

