// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/ValueOrError.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"

#define UE_API STRUCTUTILSEDITOR_API

class UUserDefinedStruct;
struct FInstancedPropertyBag;
struct FPropertyBagPropertyDesc;

namespace UE::StructUtils
{
	/**
	 * @return a new user defined struct created from a property bag.
	 * Fails if the name is already used by another asset or if the asset could not be created.
	 * When the property bag is empty, no user defined struct will be created.
	 */
	UE_API TValueOrError<UUserDefinedStruct*, void> CreateUserDefinedStructFromDescs(TNotNull<UObject*> UserDefinedStructOuter, const FInstancedPropertyBag& PropertyBag, FName UserDefinedStructName);

	/**
	 * Update, if needed, an existing user defined struct to have the exact same properties and default value as the property bag.
	 * @return true if an update occurs.
	 */
	UE_API bool UpdateUserDefinedStructFromDescs(TNotNull<UUserDefinedStruct*> Struct, const FInstancedPropertyBag& PropertyBag);
}

#undef UE_API
