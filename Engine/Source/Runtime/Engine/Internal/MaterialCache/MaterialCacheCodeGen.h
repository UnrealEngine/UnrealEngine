// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "MaterialCacheAttribute.h"

#if WITH_EDITOR

ENGINE_API FString GenerateMaterialCacheDerivedAttributeResolveHLSL(TConstArrayView<FMaterialCacheLayer> Layers, const FString& Postfix);

#endif // WITH_EDITOR
