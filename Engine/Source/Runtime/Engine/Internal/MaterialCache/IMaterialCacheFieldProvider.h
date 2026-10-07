// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Math/IntVector.h"

class UMaterialCacheField;

using FMaterialCacheFieldProviderInvalidationDelegate = void(*)(void* Baton);

struct FMaterialCacheFieldUniformData
{
	FUintVector4 PackedEntry[8] = {};
};

class IMaterialCacheFieldProvider
{
public:
	virtual ~IMaterialCacheFieldProvider() = default;

	virtual FMaterialCacheFieldUniformData GetUniformData(const UMaterialCacheField* Field) = 0;

	virtual void AddFieldInvalidationCallback(FMaterialCacheFieldProviderInvalidationDelegate Delegate, void* Baton) = 0;

	virtual void RemoveFieldInvalidationCallbacks(void* Baton) = 0;
};
