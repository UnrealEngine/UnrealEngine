// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/NodeGameplayTags.h"

class UEdGraphPin;
struct FMutableGraphGenerationContext;

/** Convert a CustomizableObject Source Graph Gameplay Tags pin into a mutable source graph node. */
UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeGameplayTags> GenerateMutableSourceGameplayTags(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext);
