// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/ResourceID.h"

#include "Hash/xxhash.h"


uint32 mu::GetTypeHash(const FGeneratedMeshKey& Key)
{
	uint32 Hash = Key.Address;

	Hash = HashCombineFast(Hash, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));

	return Hash;
}


uint32 mu::GetTypeHash(const FGeneratedImageKey& Key)
{
	uint32 Hash = Key.Address;

	Hash = HashCombineFast(Hash, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));

	return Hash;
}
