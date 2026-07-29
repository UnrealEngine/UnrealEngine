// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "IEntityModifierRelevancyTarget.generated.h"

UINTERFACE()
class UEntityModifierRelevancyTarget : public UInterface
{
	GENERATED_BODY()
};

// Interface used to supply a generational counter that allows modifier relevancy to specific 
// root objects to be calculated 
class IEntityModifierRelevancyTarget
{
	GENERATED_BODY()

public:
	// Get the generation of this target.
	virtual uint32 GetGeneration() const = 0;

	// Bump the generation of this target.
	virtual void BumpGeneration() = 0;

	// Get the object of this relevancy target, assumed to a networked object that provides relevancy to a modifier
	virtual TObjectPtr<UObject> GetNetRelevantObject() const = 0;

	// Get the type of the value of the modifier_stack corresponding to this target (i.e. the t in modifier_stack(t))
	virtual TObjectPtr<UStruct> GetStructType() const = 0;
};
