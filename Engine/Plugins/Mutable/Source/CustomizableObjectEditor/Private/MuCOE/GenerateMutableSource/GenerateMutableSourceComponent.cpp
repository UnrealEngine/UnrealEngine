// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateMutableSourceComponent.h"

#include "GenerateMutableSourceSkeletalMesh.h"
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
#include "MuCOE/Nodes/CustomizableObjectNodeComponentSwitch.h"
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


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponent> GenerateMutableSourceComponent(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)
{
	check(Pin)
	RETURN_ON_CYCLE(*Pin, GenerationContext)

	CheckNumOutputs(*Pin, GenerationContext);
	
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
		if (!GenerationContext.CompilationContext->ComponentInfos.ContainsByPredicate([&](const FMutableComponentInfo& ComponentInfo)
		{
			return ComponentInfo.Node == TypedComponentMesh;
		}))
		{
			return nullptr; // Not generated in the first pass.
		}
		
		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponentNew> NodeComponentNew = new UE::Mutable::Private::NodeComponentNew();
		const FName& ComponentName = TypedComponentMesh->GetComponentName(&GenerationContext.MacroNodesStack);

		NodeComponentNew->Id = GenerationContext.ComponentNames.Find(ComponentName);
		NodeComponentNew->SetMessageContext(Node);
		
		UEdGraphPin* MaterialAssetPin = TypedComponentMesh->GetOverlayMaterialAssetPin();
		if (const UEdGraphPin* ConnectedPin = MaterialAssetPin ? FollowInputPin(*MaterialAssetPin) : nullptr)
		{
			GenerationContext.CurrentMaterialParameterId = ConnectedPin->PinId.ToString();
			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeMaterial> MaterialNode = GenerateMutableSourceMaterial(ConnectedPin, GenerationContext, FGenerationMaterialOptions());
			NodeComponentNew->OverlayMaterial = MaterialNode;
		}
		else if(UMaterialInterface* OverlayMaterial = GenerationContext.LoadObject(TypedComponentMesh->GetOverlayMaterial()))
		{
			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeMaterialConstant> MaterialNode = new UE::Mutable::Private::NodeMaterialConstant();
			MaterialNode->MaterialId = GenerationContext.CompilationContext->PassthroughObjectFactory.Add(*OverlayMaterial);
			NodeComponentNew->OverlayMaterial = MaterialNode;
		}

		Result = NodeComponentNew;

		GenerationContext.CurrentMeshComponent = ComponentName;
		GenerationContext.CurrentAutoLODStrategy = TypedComponentMesh->AutoLODStrategy;
		
		NodeComponentNew->SkeletalMesh = UE::Mutable::Private::GenerateMutableSourceSkeletalMesh(Pin, GenerationContext);

		GenerationContext.CurrentMeshComponent = {};
		GenerationContext.CurrentAutoLODStrategy = {};
	}

	else if (const UCustomizableObjectNodeComponentMeshAddTo* TypedComponentMeshExtend = Cast<UCustomizableObjectNodeComponentMeshAddTo>(Node))
	{
		const FName& ParentComponentName = TypedComponentMeshExtend->GetParentComponentName(&GenerationContext.MacroNodesStack);

		if (FMutableComponentInfo* FindResult = GenerationContext.CompilationContext->ComponentInfos.FindByPredicate([&](const FMutableComponentInfo& Element)
		{
			return Element.ComponentName == ParentComponentName;
		}))
		{
			UCustomizableObjectNodeComponentMesh* TypedParentComponentMesh = FindResult->Node;

			if (TypedComponentMeshExtend->NumLODs > TypedParentComponentMesh->NumLODs)
			{
				FText Msg = FText::Format(LOCTEXT("ExtendMeshComponentLODs", "Add To Mesh Component can not have more LODs than its parent Mesh Component [{0}]."), FText::FromName(ParentComponentName));
				GenerationContext.Log(Msg, TypedComponentMeshExtend, EMessageSeverity::Warning);
			}

			// Swap the macro contex since this component can be in another macro
			TArray<const UCustomizableObjectNodeMacroInstance*> MacroContextCopy = GenerationContext.MacroNodesStack;
			GenerationContext.MacroNodesStack = FindResult->MacroContext;

			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponent> ParentNodeComponent = GenerateMutableSourceComponent(TypedParentComponentMesh->OutputPin.Get(), GenerationContext);

			// Get the parent name using the parent's macro context
			GenerationContext.CurrentMeshComponent = TypedParentComponentMesh->GetComponentName(&GenerationContext.MacroNodesStack);

			// Restore GenerationContext MacroContex
			GenerationContext.MacroNodesStack = MacroContextCopy;

			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponentEdit> NodeComponentEdit = new UE::Mutable::Private::NodeComponentEdit();
			NodeComponentEdit->Parent = ParentNodeComponent.get();
			NodeComponentEdit->SetMessageContext(TypedComponentMeshExtend);
		
			GenerationContext.CurrentAutoLODStrategy = TypedComponentMeshExtend->AutoLODStrategy == ECustomizableObjectAutomaticLODStrategy::Inherited ?
				TypedParentComponentMesh->AutoLODStrategy :
				TypedComponentMeshExtend->AutoLODStrategy;
			
			NodeComponentEdit->SkeletalMesh = UE::Mutable::Private::GenerateMutableSourceSkeletalMeshNew(Pin, GenerationContext);

			GenerationContext.CurrentMeshComponent = {};
			GenerationContext.CurrentAutoLODStrategy = {};
			
			Result = NodeComponentEdit;	
		}
		else
		{
			FText Msg = FText::Format(LOCTEXT("ExtendMeshComponent", "Can not find parent Mesh Component {0}."), FText::FromName(ParentComponentName));
			GenerationContext.Log(Msg, TypedComponentMeshExtend, EMessageSeverity::Error);
		}
	}
	
	else if (const UCustomizableObjectNodeComponentPassthroughMesh* TypedComponentPassthroughMesh = Cast<UCustomizableObjectNodeComponentPassthroughMesh>(Node))
	{
		const FName& ComponentName = TypedComponentPassthroughMesh->GetComponentName(&GenerationContext.MacroNodesStack);
		GenerationContext.CurrentMeshComponent = ComponentName;

		if (ComponentName.IsNone())
		{
			FString Msg = FString::Printf(TEXT("Invalid Component Name."));
			GenerationContext.Log(FText::FromString(Msg), TypedComponentPassthroughMesh, EMessageSeverity::Warning);
			return nullptr;
		}
		
		// Create the component node
		UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeComponentNew> ComponentNode = new UE::Mutable::Private::NodeComponentNew;
		if (GenerationContext.ComponentNames.Contains(ComponentName))
		{
			FString Msg = FString::Printf(TEXT("More than one component with the same name [%s] have been found. This is not supported."), *ComponentName.ToString());
			GenerationContext.Log(FText::FromString(Msg), TypedComponentPassthroughMesh, EMessageSeverity::Warning);
		}
		ComponentNode->Id = GenerationContext.ComponentNames.Add(ComponentName);
		ComponentNode->SkeletalMesh = UE::Mutable::Private::GenerateMutableSourceSkeletalMesh(Pin, GenerationContext);

		// Override Material slots
		for (const FEdGraphPinReference& OverrideMaterialPin : TypedComponentPassthroughMesh->MaterialSlotOverridePins)
		{
			// Pin Data
			FName TargetMaterialSlotName;
			if (const UEdGraphPin* MaterialOverridePinPointer = OverrideMaterialPin.Get())
			{
				const UCONodeComponentPassthroughMeshMaterialOverridePinData& OverrideMaterialPinData =
					TypedComponentPassthroughMesh->GetPinData<UCONodeComponentPassthroughMeshMaterialOverridePinData>(*MaterialOverridePinPointer);

				TargetMaterialSlotName = OverrideMaterialPinData.TargetMaterialSlotName;
			}

			// Material node
			UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeMaterial> MaterialNode = nullptr;
			if (const UEdGraphPin* MaterialOverridePin = OverrideMaterialPin.Get())
			{
				if (const UEdGraphPin* ConnectedPin = FollowInputPin(*MaterialOverridePin))
				{
					MaterialNode = GenerateMutableSourceMaterial(ConnectedPin, GenerationContext, FGenerationMaterialOptions());
				}
			}

			if (MaterialNode)
			{
				ComponentNode->OverrideMaterials.Add(TargetMaterialSlotName, MaterialNode);
			}
		}
		
		GenerationContext.CurrentMeshComponent = FName();
		Result = ComponentNode;
	}
	
	else if (const UCustomizableObjectNodeComponentSwitch* TypedNodeSwitch = Cast<UCustomizableObjectNodeComponentSwitch>(Node))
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


void FirstPass(UCustomizableObjectNodeComponentMesh& Node, FMutableGraphGenerationContext& GenerationContext)
{
	FName ComponentName = Node.GetComponentName(&GenerationContext.MacroNodesStack);

	if (ComponentName.IsNone())
	{
		GenerationContext.Log(LOCTEXT("EmptyComponentNameError", "Error! Missing name in a component of the Customizable Object."), &Node, EMessageSeverity::Error);
		return;
	}
	
	if (FMutableComponentInfo* Result = GenerationContext.CompilationContext->ComponentInfos.FindByPredicate([&](const FMutableComponentInfo& Element)
	{
		return Element.ComponentName == ComponentName;
	}))
	{
		FText Msg;
		if (Result->Node->IsInMacro())
		{
			const UCustomizableObjectNodeMacroInstance* CurrentMacro = GenerationContext.MacroNodesStack.Last();
			check(CurrentMacro);
			
			Msg = FText::Format(LOCTEXT("ComponentNodeWithSameNameExists_Macro", "Error! A Mesh Component node with the same name already exists in a Macro Instance [{0}]"), FText::FromName(CurrentMacro->ParentMacro->Name));
		}
		else
		{
			Msg = FText::Format(LOCTEXT("ComponentNodeWithSameNameExists_CO", "Error! A Mesh Component node with the same name already exists in the Customizable Object [{0}]"), FText::FromString(GraphTraversal::GetObject(*Result->Node)->GetName()));
		}
		
		GenerationContext.Log(Msg, &Node, EMessageSeverity::Error);
		return;
	}
	
	USkeletalMesh* RefSkeletalMesh = Node.ReferenceSkeletalMesh;
	if (!RefSkeletalMesh)
	{
		GenerationContext.Log(LOCTEXT("NoReferenceMeshObjectTab", "Error! Missing reference Skeletal Mesh"), &Node, EMessageSeverity::Error);
		return;
	}
	
	USkeleton* RefSkeleton = RefSkeletalMesh->GetSkeleton();
	if (!RefSkeleton)
	{
		FText Msg = FText::Format(LOCTEXT("NoReferenceSkeleton", "Error! Missing skeleton in the reference mesh [{0}]"), FText::FromString(GenerationContext.CustomizableObjectWithCycle->GetPathName()));

		GenerationContext.Log(Msg, &Node, EMessageSeverity::Error);
		return;
	}
	
	// Ensure that the CO has a valid AutoLODStrategy on the Component node.
	if (Node.AutoLODStrategy == ECustomizableObjectAutomaticLODStrategy::Inherited)
	{
		GenerationContext.Log(LOCTEXT("RootInheritsFromParent", "Error! Component LOD Strategy can't be set to 'Inherit from parent object'"), &Node, EMessageSeverity::Error);
		return;
	}

	// Fill the basic LOD Settings
	uint8 NumLODs = Node.LODPins.Num();

	// NumLODsInRoot
	int32 MaxRefMeshLODs = Node.ReferenceSkeletalMesh->GetLODNum();
	if (MaxRefMeshLODs < NumLODs)
	{
		FString Msg = FString::Printf(TEXT("The object has %d LODs but the reference mesh only %d. Resulting objects will have %d LODs."),
			NumLODs, MaxRefMeshLODs, MaxRefMeshLODs);
		GenerationContext.Log(FText::FromString(Msg), &Node, EMessageSeverity::Warning);
		NumLODs = MaxRefMeshLODs;
	}
	
	const FMutableLODSettings& LODSettings = Node.LODSettings;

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

	uint8 NumMaxLODsToStream = MAX_MESH_LOD_COUNT;

	// Find the streaming settings for the target platform
	if (LODSettings.bOverrideLODStreamingSettings)
	{
		GenerationContext.bEnableLODStreaming = LODSettings.bEnableLODStreaming.GetValueForPlatform(*GenerationContext.CompilationContext->Options.TargetPlatform->IniPlatformName());
		NumMaxLODsToStream = LODSettings.NumMaxStreamedLODs.GetValueForPlatform(*GenerationContext.CompilationContext->Options.TargetPlatform->IniPlatformName());
	}
	else
	{
		for (int32 MeshIndex = 0; MeshIndex < GenerationContext.CompilationContext->ComponentInfos.Num(); ++MeshIndex)
		{
			RefSkeletalMesh = GenerationContext.CompilationContext->ComponentInfos[MeshIndex].RefSkeletalMesh.Get();
			check(RefSkeletalMesh);

			GenerationContext.bEnableLODStreaming = GenerationContext.bEnableLODStreaming &&
				RefSkeletalMesh->GetEnableLODStreaming(GenerationContext.CompilationContext->Options.TargetPlatform);

			NumMaxLODsToStream = FMath::Min(NumMaxLODsToStream, static_cast<uint8>(RefSkeletalMesh->GetMaxNumStreamedLODs(GenerationContext.CompilationContext->Options.TargetPlatform)));
		}
	}

	NumMaxLODsToStream = FMath::Clamp(NumMaxLODsToStream, 0, NumLODs - 1);

	GenerationContext.NumLODs.Add(ComponentName, NumLODs);
	GenerationContext.FirstLODAvailable.Add(ComponentName, FirstLODAvailable);
	GenerationContext.NumMaxLODsToStream.Add(ComponentName, NumMaxLODsToStream);
	
	// Add a new entry to the list of Component Infos
	FMutableComponentInfo ComponentInfo(ComponentName, RefSkeletalMesh);
	ComponentInfo.Node = &Node;
	ComponentInfo.AccumulateBonesToRemovePerLOD(Node.LODReductionSettings, Node.NumLODs);
	ComponentInfo.MacroContext = GenerationContext.MacroNodesStack;
	ComponentInfo.LODSettings = LODSettings;

	GenerationContext.CompilationContext->ComponentInfos.Add(ComponentInfo);

	// Make sure the Skeleton from the reference mesh is added to the list of referenced Skeletons.
	GenerationContext.CompilationContext->ReferencedSkeletons.Add(RefSkeleton);

	GenerationContext.ComponentNames.Add(ComponentName);
}


#undef LOCTEXT_NAMESPACE

