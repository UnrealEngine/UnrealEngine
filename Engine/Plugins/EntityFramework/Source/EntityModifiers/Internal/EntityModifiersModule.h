// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Class.h"
#include "UObject/ObjectPtr.h"

#define UE_API ENTITYMODIFIERS_API

class IEntityModifierImplInterface;

namespace EntityModifiers
{

// Resolve the native impl for our type t, if any, by looking at the InModifierType & InStructType.
// InImplType can be used to differentiate by a subdomain type (e.g. skeletal_animations)
UE_API const IEntityModifierImplInterface* GetModifierImpl(TNotNull<UClass*> InModifierType, TNotNull<UStruct*> InStructType, UClass* InImplType = nullptr);

}

#undef UE_API