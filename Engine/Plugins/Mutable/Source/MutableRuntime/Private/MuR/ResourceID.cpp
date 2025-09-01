// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/ResourceID.h"

#include "Hash/xxhash.h"


uint32 UE::Mutable::Private::GetTypeHash(const FGeneratedMeshKey& Key)
{
	return HashCombineFast(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}


uint32 UE::Mutable::Private::GetTypeHashPersistent(const FGeneratedMeshKey& Key)
{
	return HashCombine(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}


uint32 UE::Mutable::Private::GetTypeHash(const FGeneratedImageKey& Key)
{
	return HashCombineFast(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}


uint32 UE::Mutable::Private::GetTypeHashPersistent(const FGeneratedImageKey& Key)
{
	return HashCombine(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}


uint32 UE::Mutable::Private::GetTypeHash(const FGeneratedMaterialKey& Key)
{
	return HashCombineFast(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}


uint32 UE::Mutable::Private::GetTypeHashPersistent(const FGeneratedMaterialKey& Key)
{
	return HashCombine(Key.Address, static_cast<uint32>(FXxHash64::HashBuffer(Key.ParameterValuesBlob.GetData(), Key.ParameterValuesBlob.Num()).Hash));
}