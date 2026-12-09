// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableLodTransitionDataCache.h"

#include "Serialization/Archive.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableLodTransitionDataCache)

bool FChaosDeformableLodTransitionDataCache::Serialize(FArchive& Ar)
{
	// Serialize normal tagged property data
	if (Ar.IsLoading() || Ar.IsSaving())
	{
		UScriptStruct* const Struct = FChaosDeformableLodTransitionDataCache::StaticStruct();
		Struct->SerializeTaggedProperties(Ar, (uint8*)this, Struct, nullptr);
	}

	Ar << ModelHash;

	Ar << LODTransitionUpData;
	Ar << LODTransitionDownData;

	// Return true to confirm that serialization has already been taken care of
	return true;
}
