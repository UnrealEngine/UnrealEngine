// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CrossModulePartialOwnerClasses.h"
#include "CrossModulePartialOwnerPartials.generated.h"

// Partial in the module of its class. A partial of a subclass in FoundationTests overrides it
UPARTIAL(UCrossModulePartialOwnerObject)
struct FOUNDATIONTESTSPARTIALOWNER_API FCrossModuleOwnerModulePartial
{
	GENERATED_BODY()

	// Defined in the module so the overriding partial in FoundationTests can link to it
	FCrossModuleOwnerModulePartial();
	virtual ~FCrossModuleOwnerModulePartial();

	UPROPERTY()
	int32 OwnerModuleValue = 21;

	// Identifies the partial type constructed in the object
	virtual int32 GetKind() const { return 1; }

	UFUNCTION()
	int32 GetKindUFunction() const { return GetKind(); }
};
