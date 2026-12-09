// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntityModifierBase.h"
#include "InterfaceInstance.h"
#include "Logging/LogCategory.h"

#define UE_API ENTITYMODIFIERS_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogEntityModifiers, Log, All);

class UObject;

namespace verse
{
class modifier;
}

namespace verse::Modifiers
{

// Debug helper used to print the object's world's net mode
UE_API FString NetModeToString(const UObject* InWorldObject);

// Resolve a Mass fragment on the given modifier's Mass entity. Returns null if it has none or the modifier is not a UEntityModifierBase.
template<typename FragmentType>
FragmentType* GetMassFragmentFor(TInterfaceInstance<verse::modifier> InModifier)
{
	UEntityModifierBase* Modifier = Cast<UEntityModifierBase>(InModifier.GetObject().Get());
	return Modifier ? Modifier->GetMassFragment<FragmentType>() : nullptr;
}

}

#undef UE_API