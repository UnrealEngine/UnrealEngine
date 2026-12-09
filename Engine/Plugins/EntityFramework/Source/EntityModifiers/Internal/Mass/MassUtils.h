// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityHandle.h"
#include "Mass/EntityView.h"
#include "StructUtils/StructView.h"
#include "Containers/ArrayView.h"
#include "UObject/ObjectPtr.h"

#define UE_API ENTITYMODIFIERS_API

namespace verse::Easing::MassUtils
{

// Create a Mass entity and return its handle
[[nodiscard]] UE_API FMassEntityHandle CreateEntity(TNonNullPtr<const UObject> InWorldObject, TConstArrayView<FConstStructView> InFragments);

// Destroy a Mass entity
UE_API void DestroyEntity(TNonNullPtr<const UObject> InWorldObject, FMassEntityHandle InEntityHandle);

// Add some fragments to the specified entity
UE_API void AddFragmentListToEntity(TNonNullPtr<const UObject> InWorldObject, FMassEntityHandle InEntityHandle, TConstArrayView<FConstStructView> InFragments);

// Remove some fragments from the specified entity
UE_API void RemoveFragmentListFromEntity(TNonNullPtr<const UObject> InWorldObject, FMassEntityHandle InEntityHandle, TConstArrayView<const UScriptStruct*> InFragmentStructs);

// Get the entity view for the supplied entity
[[nodiscard]] UE_API FMassEntityView GetEntityView(TNonNullPtr<const UObject> InWorldObject, FMassEntityHandle InEntityHandle);

}

#undef UE_API