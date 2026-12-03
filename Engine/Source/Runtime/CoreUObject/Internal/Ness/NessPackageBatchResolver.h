// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/NameTypes.h"

class UObject;
struct FSoftObjectPath;

class IPackageBatchResolver
{
public:
	virtual FName			ResolveName(uint32 Index, uint32 Number) const = 0;
	virtual UObject*		ResolveObject(int32 Index) const = 0;
	virtual FSoftObjectPath	ResolveSoftObjectPath(int32 Index) const = 0;

protected:
	~IPackageBatchResolver() = default;
};
