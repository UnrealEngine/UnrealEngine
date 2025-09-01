// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/ResourceID.h"

#include "Hash/xxhash.h"


uint32 mu::GetTypeHash(const FGeneratedMeshKey& Key)
{
	return HashCombineFast(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}


uint32 mu::GetTypeHashPersistent(const FGeneratedMeshKey& Key)
{
	return HashCombine(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}


uint32 mu::GetTypeHash(const FGeneratedImageKey& Key)
{
	return HashCombineFast(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}


uint32 mu::GetTypeHashPersistent(const FGeneratedImageKey& Key)
{
	return HashCombine(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}


uint32 mu::GetTypeHash(const FGeneratedMaterialKey& Key)
{
	return HashCombineFast(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}


uint32 mu::GetTypeHashPersistent(const FGeneratedMaterialKey& Key)
{
	return HashCombine(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}