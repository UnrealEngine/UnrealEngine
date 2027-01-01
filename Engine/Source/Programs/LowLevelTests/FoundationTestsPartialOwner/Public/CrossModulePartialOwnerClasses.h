// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
// MinimalAPI instead of an exported class: FoundationTests has a subclass, whose generated code takes the address of StaticClass.
// Modular test builds merge both modules into the executable, where the inline functions of an exported class are not emitted
UCLASS(MinimalAPI, Partial)
class UCrossModulePartialOwnerObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	int32 OwnerValue = 7;
};

// A subclass in the module of its base class, for which a partial in FoundationTests overrides the partial of this module
UCLASS(MinimalAPI, Partial)
class UCrossModuleOverriddenOwnerObject : public UCrossModulePartialOwnerObject
{
	GENERATED_BODY()
};

// Its sibling, for which nothing overrides it
UCLASS(MinimalAPI, Partial)
class UCrossModuleNotOverriddenOwnerObject : public UCrossModulePartialOwnerObject
{
	GENERATED_BODY()
};

// Its only partial is in FoundationTestsPartialOnly, a module with no other reflected types
UCLASS(MinimalAPI, Partial)
class UPartialOnlyModuleOwnerObject : public UObject
{
	GENERATED_BODY()
};
