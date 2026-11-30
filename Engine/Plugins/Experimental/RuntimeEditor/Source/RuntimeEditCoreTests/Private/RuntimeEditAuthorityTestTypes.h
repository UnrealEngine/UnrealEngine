// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "RuntimeEditAuthorityTestTypes.generated.h"

UCLASS(Hidden, Transient)
class URuntimeEditCoreTestObject : public UObject
{
	GENERATED_BODY()

public:
	/** Calls on any instance, the default object included. */
	static inline int32 ResolveSubobjectCalls = 0;

	virtual bool ResolveSubobject(const TCHAR* SubObjectPath, UObject*& OutObject, bool bLoadIfExists) override
	{
		++ResolveSubobjectCalls;
		return Super::ResolveSubobject(SubObjectPath, OutObject, bLoadIfExists);
	}
};
