// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "MuR/Ptr.h"

struct FMutableGraphGenerationContext;
class UEdGraphPin;

namespace UE::Mutable::Private
{
	class NodeBool;
}

UE::Mutable::Private::Ptr<UE::Mutable::Private::NodeBool> GenerateMutableSourceBool(const UEdGraphPin* Pin, FMutableGraphGenerationContext& GenerationContext);
