// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeSkeletalMesh.h"
#include "MuT/NodeSkeletalMeshMerge.h"
#include "MuT/NodeSkeletalMeshModify.h"
#include "MuT/NodeSkeletalMeshNew.h"
#include "MuT/NodeSkeletalMeshParameter.h"

class UCONodeMutableSkeletalMeshModify;
class ICustomizableObjectNodeComponentMeshInterface;
struct FMutableGraphGenerationContext;
class UEdGraphPin;

namespace UE::Mutable::Private
{
	Ptr<NodeSkeletalMesh> GenerateMutableSourceSkeletalMesh(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext);

	Ptr<NodeSkeletalMeshParameter> GenerateMutableSourceSkeletalMeshParameter(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext);

	Ptr<NodeSkeletalMeshNew> GenerateMutableSourceSkeletalMeshNew(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext);

	Ptr<NodeSkeletalMeshMerge> GenerateMutableSkeletalMeshMerge(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext);
	
	Ptr<NodeSkeletalMeshModify> GenerateMutableSkeletalMeshModify(const UCONodeMutableSkeletalMeshModify& Node, FMutableGraphGenerationContext& GenerationContext);
	
}
