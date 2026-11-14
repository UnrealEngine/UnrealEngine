// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/Interface.h"
#include "UObject/UObjectPartials.h"
#include "CrossModulePartialOwnerClasses.generated.h"

// Implemented by a partial in FoundationTests on behalf of UCrossModulePartialOwnerObject
UINTERFACE(NotBlueprintable)
class FOUNDATIONTESTSPARTIALOWNER_API UCrossModulePartialInterface : public UInterface
{
	GENERATED_BODY()
};

// Header only, so it is not exported (FoundationTests constructs it and the owner module doesn't)
class ICrossModulePartialInterface
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable, Category = "PartialTest")
	virtual int32 GetCrossModuleValue() const = 0;
};

// Has a partial in its own module and partials in FoundationTests. Its generated code only knows about the one in its own module
UCLASS(Partial)
class FOUNDATIONTESTSPARTIALOWNER_API UCrossModulePartialOwnerObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	int32 OwnerValue = 7;
};
