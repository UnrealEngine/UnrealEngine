// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuCO/CustomizableObjectParameterTypeDefinitions.h"

#include "MuR/Types.h"


uint32 GetTypeHash(const FCustomizableObjectExternalTypeParameterValue& Key)
{
	uint32 Hash = GetTypeHash(Key.ParameterName);
	
	Hash = HashCombine(Hash, UE::Mutable::Private::GetTypeHash(Key.ParameterValue));
	
	for (const FInstancedStruct& Value : Key.ParameterRangeValues)
	{
		Hash = HashCombine(Hash, UE::Mutable::Private::GetTypeHash(Key.ParameterValue));
	}
	
	return Hash;
}
