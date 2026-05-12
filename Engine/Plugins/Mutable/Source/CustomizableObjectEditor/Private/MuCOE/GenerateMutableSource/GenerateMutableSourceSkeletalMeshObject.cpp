// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateMutableSourceSkeletalMeshObject.h"

#include "GenerateMutableSource.h"
#include "GenerateMutableSourceSkeletalMesh.h"
#include "GenerateMutableSourceSurface.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CustomizableObjectNodeSkeletalMeshParameter.h"
#include "MuT/LODInfo.h"
#include "MuR/MutableTrace.h"
#include "MuT/NodeSkeletalMeshObjectConvert.h"
#include "MuT/NodeSkeletalMeshObjectParameter.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


namespace UE::Mutable::Private
{
	Ptr<NodeSkeletalMeshObjectConvert> GenerateMutableSourceSkeletalMeshObjectConvert(const UCONodeSkeletalMeshMake& Node, FMutableGraphGenerationContext& GenerationContext, const FSourceSkeletalMeshObjectOptions& Options)
	{
		Ptr<NodeSkeletalMeshObjectConvert> Result = new NodeSkeletalMeshObjectConvert;

		const uint8 NumLODs = Node.NumLODs;
		
		uint8 FirstLODResident = 0;
		
		// Find the streaming settings for the target platform
		if (Node.LODSettings.bOverrideLODStreamingSettings)
		{
			if (Node.LODSettings.bEnableLODStreaming.GetValueForPlatform(*GenerationContext.CompilationContext->Options.TargetPlatform->IniPlatformName()))
			{
				FirstLODResident = Node.LODSettings.NumMaxStreamedLODs.GetValueForPlatform(*GenerationContext.CompilationContext->Options.TargetPlatform->IniPlatformName());
			}
		}
		
		FirstLODResident = FMath::Clamp(FirstLODResident, 0, NumLODs - 1);
		
		uint8 FirstLODAvailable;
	
		// Find the MinLOD available for the target platform
		if (GEngine && GEngine->UseSkeletalMeshMinLODPerQualityLevels)
		{
			// Array of Quality values for each of the scalability settings. The valid values go from [0,4] each one representing one Scalability setting:
			//		0 = Low
			//		4 = Cine = Cinematic
			FSupportedQualityLevelArray SupportedQualityLevels = Node.LODSettings.MinQualityLevelLOD.GetSupportedQualityLevels(*GenerationContext.CompilationContext->Options.TargetPlatform->GetPlatformInfo().IniPlatformName.ToString());
			
			// If no scalability settings are found, use the MaxLOD as the MinLOD to be used.
			int32 MinValue = Node.LODSettings.MinQualityLevelLOD.Default;
			for (const int32& QualityLevel : SupportedQualityLevels)
			{
				// check if we have data for the supported quality level or set to default.
				if (Node.LODSettings.MinQualityLevelLOD.IsQualityLevelValid(QualityLevel))
				{
					MinValue = FMath::Min(Node.LODSettings.MinQualityLevelLOD.GetValueForQualityLevel(QualityLevel), MinValue);
				}
				else 
				{
					MinValue = Node.LODSettings.MinQualityLevelLOD.GetDefault();
					break;
				}
			}

			FirstLODAvailable = FMath::Max(0, MinValue);
		}
		else
		{
			FirstLODAvailable = Node.LODSettings.MinLOD.GetValueForPlatform(*GenerationContext.CompilationContext->Options.TargetPlatform->IniPlatformName());
		}

		FirstLODAvailable = FMath::Clamp(FirstLODAvailable, 0, NumLODs - 1);

		Result->Name = FName(Node.GetSkeletalMeshName(&GenerationContext.MacroNodesStack));
		Result->NumLODs = NumLODs;
		Result->FirstLODResident = FirstLODResident;
		Result->FirstLODAvailable = FirstLODAvailable;
		
		if (GenerationContext.CompilationContext->Options.bIsCooking)
		{
			const FString PlatformName = GenerationContext.CompilationContext->Options.TargetPlatform->IniPlatformName();
			Result->MinLODs.Default = Node.LODSettings.MinLOD.GetValueForPlatform(*PlatformName);
		}
		else
		{
			Result->MinLODs = Node.LODSettings.MinLOD;
		}
		
		Result->MinQualityLevelLODs = Node.LODSettings.MinQualityLevelLOD;
		
		const FString PlatformName = GenerationContext.CompilationContext->Options.TargetPlatform->IniPlatformName();

		Result->LODInfos.SetNum(NumLODs);
		for (int32 LODIndex = FirstLODAvailable; LODIndex < NumLODs; ++LODIndex)
		{
			FLODInfo& LODInfo = Result->LODInfos[LODIndex];
			
			const FSkeletalMeshLODInfo* ReferenceLODInfo = Options.ReferenceSkeletalMesh ? Options.ReferenceSkeletalMesh->GetLODInfo(LODIndex) : nullptr;
			if (ReferenceLODInfo)
			{
				// Copy LOD info data from the reference skeletal mesh
				LODInfo.ScreenSize = ReferenceLODInfo->ScreenSize.GetValueForPlatform(*PlatformName);
				LODInfo.LODHysteresis = ReferenceLODInfo->LODHysteresis;
				LODInfo.bSupportUniformlyDistributedSampling = ReferenceLODInfo->bSupportUniformlyDistributedSampling;
				LODInfo.bAllowCPUAccess = ReferenceLODInfo->bAllowCPUAccess;
			}
			else
			{
				LODInfo.ScreenSize = 0.3f / (LODIndex + 1);
				LODInfo.LODHysteresis = 0.02f;				
			}
		}
		
		Result->MinQualityLevelLODs.Default = FMath::Max(Result->MinQualityLevelLODs.Default, static_cast<int32>(FirstLODAvailable));
		for (TTuple<int32, int32>& Pair : Result->MinQualityLevelLODs.PerQuality)
		{
			Pair.Value = FMath::Max(Pair.Value, static_cast<int32>(FirstLODAvailable));
		}
		
		if (UEdGraphPin* ConnectedPin = FollowInputPin(*Node.SkeletalMeshPin.Get()))
		{
			FSourceSkeletalMeshOptions SkeletalMeshOptions;
			SkeletalMeshOptions.NumLODs = NumLODs;
			SkeletalMeshOptions.FirstLODAvailable = FirstLODAvailable;
			
			Result->SkeletalMesh = GenerateMutableSourceSkeletalMesh(ConnectedPin, GenerationContext, SkeletalMeshOptions);
		}
		
		return Result;
	}
	
	
	Ptr<NodeSkeletalMeshObjectParameter> GenerateMutableSourceSkeletalMeshObjectParameter(const UCustomizableObjectNodeSkeletalMeshParameter& Node, FMutableGraphGenerationContext& GenerationContext, const FSourceSkeletalMeshObjectOptions& Options)
	{
		Ptr<NodeSkeletalMeshObjectParameter> Result;

		const FGeneratedParameterKey Key = { Node.NodeGuid, Node.GetParameterName(&GenerationContext.MacroNodesStack) };
		if (const Ptr<NodeSkeletalMeshObjectParameter>* GeneratedSkeletalMeshParameter = GenerationContext.GeneratedSkeletalMeshParameters.Find(Key))
		{
			return GeneratedSkeletalMeshParameter->get();
		}
	
		if (const UCustomizableObjectNodeSkeletalMeshParameter* TypedNodeParam = Cast<UCustomizableObjectNodeSkeletalMeshParameter>(&Node))
		{
			Ptr<NodeSkeletalMeshObjectParameter> SkeletalMeshNode = new NodeSkeletalMeshObjectParameter();

			SkeletalMeshNode->Name = TypedNodeParam->GetParameterName(&GenerationContext.MacroNodesStack);
			SkeletalMeshNode->UID = GenerationContext.GetNodeIdUnique(&Node).ToString();
		
			GenerationContext.SkeletalMeshParameterDefaultValues.Add(TypedNodeParam->GetParameterName(&GenerationContext.MacroNodesStack), LoadObject(TypedNodeParam->DefaultValue));

			GenerationContext.ParameterUIDataMap.Add(TypedNodeParam->GetParameterName(&GenerationContext.MacroNodesStack), FMutableParameterData(
				TypedNodeParam->ParamUIMetadata,
				EMutableParameterType::SkeletalMesh));

			Result = SkeletalMeshNode;
		}
		else
		{
			GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), &Node);
		}

		if (Result)
		{
			Result->SetMessageContext(&Node);
		}
	
		GenerationContext.GeneratedSkeletalMeshParameters.Add(Key, Result);
	
		return Result;
	}

	
	Ptr<NodeSkeletalMeshObject> GenerateMutableSourceSkeletalMeshObject(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext, const FSourceSkeletalMeshObjectOptions& Options)
	{
		MUTABLE_CPUPROFILER_SCOPE(GenerateMutableSourceSkeletalMeshObject);

		check(Pin)
		RETURN_ON_CYCLE(*Pin, GenerationContext)

		CheckNode(*Pin, GenerationContext);

		UCustomizableObjectNode* Node = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());
		
		FGeneratedSourceSkeletalMeshObjectKey Key;
		Key.Options = Options;
		Key.Pin = Pin;

		Ptr<NodeSkeletalMeshObject> Result;
		
		if (const FGeneratedSourceSkeletalMeshObjectData* Generated = GenerationContext.GeneratedSourceSkeletalMeshObject.Find(Key))
		{
			return Generated->Node;
		}

		if (UCONodeSkeletalMeshMake* CONodeSkeletalMeshMake = Cast<UCONodeSkeletalMeshMake>(Node))
		{
			Result = GenerateMutableSourceSkeletalMeshObjectConvert(*CONodeSkeletalMeshMake, GenerationContext, Options);
		}
		else if (UCustomizableObjectNodeSkeletalMeshParameter* CONodeSkeletalMeshParameter = Cast<UCustomizableObjectNodeSkeletalMeshParameter>(Node))
		{
			Result = GenerateMutableSourceSkeletalMeshObjectParameter(*CONodeSkeletalMeshParameter, GenerationContext, Options);
		}
		
		else
		{
			GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), Node);
		}
		
		if (Result)
		{
			Result->SetMessageContext(Node);
		}

		FGeneratedSourceSkeletalMeshObjectData Data;
		Data.Node = Result;
		
		GenerationContext.GeneratedSourceSkeletalMeshObject.Add(Key, Data);
		GenerationContext.GeneratedNodes.Add(Node);

		return Result;
	}
}


#undef LOCTEXT_NAMESPACE
