// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MemoryCounters.h"
#include "MuR/Registry.h"
#include "MuR/Operations.h"


namespace mu
{
	struct FGeneratedMeshKey
	{
		OP::ADDRESS Address = 0;
		
		TMemoryTrackedArray<uint8> ParameterValuesBlob;
		
		bool operator==(const FGeneratedMeshKey&) const = default;
	};

	struct FGeneratedMeshData
	{
	};

	
	MUTABLERUNTIME_API uint32 GetTypeHash(const FGeneratedMeshKey& Key);

	typedef TRegistry<FGeneratedMeshKey, FGeneratedMeshData>::FHandle FMeshId;

	typedef TRegistry<FGeneratedMeshKey, FGeneratedMeshData> FMeshIdRegistry;

	struct FGeneratedImageKey
	{
		OP::ADDRESS Address = 0;

		TMemoryTrackedArray<uint8> ParameterValuesBlob;

		bool operator==(const FGeneratedImageKey&) const = default;
	};

	
	struct FGeneratedImageData
	{
	};
	
	MUTABLERUNTIME_API uint32 GetTypeHash(const FGeneratedImageKey& Key);

	typedef TRegistry<FGeneratedImageKey, FGeneratedImageData>::FHandle FImageId;

	typedef TRegistry<FGeneratedImageKey, FGeneratedImageData> FImageIdRegistry;
}
