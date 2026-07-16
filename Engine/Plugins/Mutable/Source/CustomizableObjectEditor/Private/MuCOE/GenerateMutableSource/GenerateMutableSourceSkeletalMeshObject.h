// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeSkeletalMesh.h"
#include "MuT/NodeSkeletalMeshMerge.h"
#include "MuT/NodeSkeletalMeshNew.h"
#include "MuT/NodeSkeletalMeshObjectParameter.h"
#include "MuT/NodeSkeletalMeshObjectReference.h"

struct FSourceSkeletalMeshObjectOptions;
class UCustomizableObjectNodeSkeletalMeshParameter;
class UCustomizableObjectNodeSkeletalMesh;
struct FMutableGraphGenerationContext;
class UEdGraphPin;

namespace UE::Mutable::Private
{
	Ptr<NodeSkeletalMeshObject> GenerateMutableSourceSkeletalMeshObject(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext, const FSourceSkeletalMeshObjectOptions& Options);
	
	Ptr<NodeSkeletalMeshObject> GenerateMutableSourceSkeletalMeshObjectParameter(const UCustomizableObjectNodeSkeletalMeshParameter& Node, FMutableGraphGenerationContext& GenerationContext, bool bNeedsCast);
	Ptr<NodeSkeletalMeshObject> GenerateMutableSourceSkeletalMeshObjectReference(const UCustomizableObjectNodeSkeletalMesh& Node, FMutableGraphGenerationContext& GenerationContext, bool bNeedsCast);
}
