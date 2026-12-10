// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "UObject/NameTypes.h"

class UObject;
struct FSoftObjectPath;

enum class EPackageBatchKind : uint8 { Source, Cooked };

class IPackageBatchResolver
{
public:
	virtual EPackageBatchKind	GetBatchKind() const = 0;
	virtual FName				ResolveName(uint32 Index, uint32 Number) const = 0;
	virtual UObject*			ResolveObject(int32 Index) const = 0;
	virtual FSoftObjectPath		ResolveSoftObjectPath(int32 Index) const = 0;

protected:
	~IPackageBatchResolver() = default;
};
