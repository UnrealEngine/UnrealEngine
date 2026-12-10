// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "HAL/Platform.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "UObject/NameTypes.h"

class UBlueprint;
class UStruct;

/////////////////////////////////////////////////////
// FKismetNameValidator
class FKismetNameValidator : public INameValidatorInterface
{
public:
	BLUEPRINTGRAPH_API FKismetNameValidator(const class UBlueprint* Blueprint, FName InExistingName = NAME_None, const UStruct* InScope = nullptr);
	~FKismetNameValidator() = default;

	/** Return the name validator maximum string length */
	static BLUEPRINTGRAPH_API int32 GetMaximumNameLength();

	// Begin FNameValidatorInterface
	BLUEPRINTGRAPH_API virtual EValidatorResult IsValid( const FString& Name, bool bOriginal = false) override;
	BLUEPRINTGRAPH_API virtual EValidatorResult IsValid( const FName& Name, bool bOriginal = false) override;
	// End FNameValidatorInterface
private:
	/** Name set to validate */
	TSet<FName> Names;
	/** The blueprint to check for validity within */
	const UBlueprint* BlueprintObject;
	/** The current name of the object being validated */
	FName ExistingName;
	/** Scope to check against local variables (or other members) */
	const UStruct* Scope;
};
