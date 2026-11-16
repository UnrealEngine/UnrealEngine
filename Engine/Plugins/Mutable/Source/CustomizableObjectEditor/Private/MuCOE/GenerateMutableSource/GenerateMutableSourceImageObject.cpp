// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenerateMutableSourceImageObject.h"

#include "Engine/Texture.h"
#include "GenerateMutableSource.h"
#include "GenerateMutableSourceImage.h"
#include "MuCOE/CustomizableObjectCompiler.h"
#include "MuCOE/Nodes/CustomizableObjectNodeTexture.h"
#include "MuCOE/Nodes/CustomizableObjectNodeTextureParameter.h"
#include "MuR/MutableTrace.h"
#include "MuT/NodeImageObjectReference.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


namespace UE::Mutable::Private
{
	Ptr<NodeImageObject> GenerateMutableSourceImageObject(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext)
	{
		MUTABLE_CPUPROFILER_SCOPE(GenerateMutableSourceImageObject);

		check(Pin)
		RETURN_ON_CYCLE(*Pin, GenerationContext)

		CheckNode(*Pin, GenerationContext);

		UCustomizableObjectNode* Node = CastChecked<UCustomizableObjectNode>(Pin->GetOwningNode());

		const FGeneratedKey Key(reinterpret_cast<void*>(&GenerateMutableSourceImageObject), *Pin, *Node, GenerationContext);
		if (const FGeneratedData* Generated = GenerationContext.Generated.Find(Key))
		{
			return static_cast<NodeImageObject*>(Generated->Node.get());
		}

		Ptr<NodeImageObject> Result;

		if (Cast<UCustomizableObjectNodeTextureParameter>(Node))
		{
			Result = GenerateMutableSourceImageParameter(Pin, GenerationContext);
		}
		else if (const UCustomizableObjectNodeTexture* TextureNode = Cast<UCustomizableObjectNodeTexture>(Node))
		{
			Ptr<NodeImageObjectReference> Reference = new NodeImageObjectReference();

			if (UTexture* Texture = TextureNode->Texture)
			{
				constexpr bool bDuplicate = false;
				Reference->ObjectId = GenerationContext.CompilationContext->PassthroughObjectFactory.Add(*Texture, bDuplicate);
			}

			Result = Reference;
		}
		else
		{
			GenerationContext.Log(LOCTEXT("UnimplementedNode", "Node type not implemented yet."), Node);
		}

		if (Result)
		{
			Result->SetMessageContext(Node);
		}

		GenerationContext.Generated.Add(Key, FGeneratedData(Node, Result));
		GenerationContext.GeneratedNodes.Add(Node);

		return Result;
	}
}


#undef LOCTEXT_NAMESPACE
