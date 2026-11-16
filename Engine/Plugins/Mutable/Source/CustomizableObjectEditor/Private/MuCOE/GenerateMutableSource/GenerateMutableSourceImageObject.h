// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Ptr.h"
#include "MuT/NodeImageObject.h"

class UEdGraphPin;
struct FMutableGraphGenerationContext;


namespace UE::Mutable::Private
{
	/** Converts the Texture Object pin of a Texture or Texture Parameter node into a Mutable Image Object node. */
	Ptr<NodeImageObject> GenerateMutableSourceImageObject(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext);
}
