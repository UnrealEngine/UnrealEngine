// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * INTERNAL USE ONLY -- Do not use EPinResolveType, AddUnresolvedPin and ResolveReferencesToPin in external code.
 * The internal use case outside EdGraphPin.cpp is to enable blueprints in the new serialization stack.
 */

class UEdGraphNode;
class UEdGraphPin;

enum class EPinResolveType : uint8
{
	OwningNode,
	LinkedTo,
	SubPins,
	ParentPin,
	ReferencePassThroughConnection
};

namespace UE::Private::EdGraphPinHelpers
{

UE_INTERNAL ENGINE_API void AddUnresolvedPin(UEdGraphPin& RequestingPin, TWeakObjectPtr<UEdGraphNode> OwningNode, const FGuid& PinGuid, EPinResolveType ResolveType, int32 ArrayIdx = INDEX_NONE);
UE_INTERNAL ENGINE_API void ResolveReferencesToPin(UEdGraphPin* Pin);

}
