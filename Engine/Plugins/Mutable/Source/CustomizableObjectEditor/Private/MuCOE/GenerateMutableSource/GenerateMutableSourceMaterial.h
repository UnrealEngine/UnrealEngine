// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GenerateMutableSource.h"
#include "MuT/NodeMaterial.h"

class UEdGraphPin;
struct FMutableGraphGenerationContext;

// Add to this struct all the extra parameters that need to be passed to the GenerateMutableSourceMaterial function.
struct FGenerationMaterialOptions 
{
	// Node surface. Only needed for MeshSection nodes.
	UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeSurfaceNew> SurfaceNode = nullptr;
};

/** Convert a CustomizableObject Source Graph into a mutable source graph. */
UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeMaterial> GenerateMutableSourceMaterial(
	const UEdGraphPin* Pin,
	FMutableGraphGenerationContext& GenerationContext,
	const FGenerationMaterialOptions& GenerationOptions);

/** Generates an FGeneratedImageProperties from a Material Parameter and (if not null) its Reference Texture. */
FGeneratedImageProperties GenerateImageProperties(const UCustomizableObjectNode* Node, const UTexture2D* ReferenceTexture, const UE::Mutable::Private::FParameterKey& ImageKey, bool bIsPassthrough, FMutableGraphGenerationContext& GenerationContext);

// Generate additional nodes to generete a texture with the correct format and size.
UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeImage> GenerateMipMapAndFormatNodes(
	const UCustomizableObjectNode* Node,
	FMutableGraphGenerationContext& GenerationContext,
	UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeImage> ImageNode,
	UTexture2D* ReferenceTexture);
