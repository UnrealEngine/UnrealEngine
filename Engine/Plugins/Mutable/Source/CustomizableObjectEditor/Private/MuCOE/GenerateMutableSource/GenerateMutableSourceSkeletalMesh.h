// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeSkeletalMesh.h"
#include "MuT/NodeSkeletalMeshParameter.h"

struct FMutableGraphGenerationContext;
class UEdGraphPin;

namespace UE::Mutable::Private
{
	Ptr<NodeSkeletalMesh> GenerateMutableSourceSkeletalMesh(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext);

	Ptr<NodeSkeletalMeshParameter> GenerateMutableSourceSkeletalMeshParameter(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext);
}
