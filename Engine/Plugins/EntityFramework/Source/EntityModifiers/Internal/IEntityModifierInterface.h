// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/StructView.h"
#include "UObject/Interface.h"
#include "IEntityModifierInterface.generated.h"

namespace verse
{
class entity;
}

// Context passed to IEntitySkeletonModifierInterface::CustomEvaluate
struct FEntityModifierContext
{
	// The evaluating target's entity, used primarily for relevancy
	const TObjectPtr<verse::entity> Entity;

	// The evaluating target's output type
	const TObjectPtr<UStruct> Type;

	// Structure fingerprint for the current Evaluate pass (the owning stack's StructureGeneration,
	// see VerseModifierStack::GetStructureGeneration()). A target stamps this in before invoking
	// CustomEvaluate
	const uint32 Generation = 0;

	// Custom context data - implementations can check they type of this to perform custom operations
	// per-pass 
	FStructView ContextData;
};

UINTERFACE()
class UEntityModifierInterface : public UInterface
{
	GENERATED_BODY()
};

// Interface for native modifier(skeleton)s
// Functions are called on the native modifier itself (not the CDO, as in implementations)
class IEntityModifierInterface
{
	GENERATED_BODY()

public:
	// Participate in a custom evaluate pass, e.g. to gather implementation-specific information about the structure
	// of connected modifiers
	virtual void CustomEvaluate(const FEntityModifierContext& InContext) = 0;
};
