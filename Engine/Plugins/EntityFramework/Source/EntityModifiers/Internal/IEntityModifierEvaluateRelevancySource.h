// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "IEntityModifierEvaluateRelevancySource.generated.h"

UINTERFACE()
class UEntityModifierEvaluateRelevancySource : public UInterface
{
	GENERATED_BODY()
};

// Interface used to supply a generational counter that allows modifier relevancy to specific 
// root objects to be calculated 
class IEntityModifierEvaluateRelevancySource
{
	GENERATED_BODY()

public:
	// Get the generation of this source. If this does not match the last-evaluated generation
	// then we can assume a modifier is no longer relevant to this source on the server
	virtual uint32 GetGeneration() const = 0;

	// Get the object of this relevancy source, assumed to a networked object that provides relevancy to a modifier
	virtual TObjectPtr<UObject> GetSourceObject() const = 0;
};

// Context data used to supply a IEntityModifierEvaluateRelevancySource interface to a CustomEvaluate pass
USTRUCT()
struct FEntityModifierEvaluateRelevancyContextData
{
	GENERATED_BODY()

	// The relevancy source, assumed to reference a networked object that provides relevancy to a modifier
	IEntityModifierEvaluateRelevancySource* Source = nullptr;
};
