// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeAnimClass.h"

class UEdGraphPin;
struct FMutableGraphGenerationContext;

/** Convert a CustomizableObject Source Graph Anim Class pin into a mutable source graph node. */
UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeAnimClass> GenerateMutableSourceAnimClass(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext);
