// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "MaterialCacheAttribute.h"

#if WITH_EDITOR

ENGINE_API FString GenerateMaterialCacheDerivedAttributeResolveHLSL(TConstArrayView<FMaterialCacheLayer> Layers, const FString& Postfix);

#endif // WITH_EDITOR
