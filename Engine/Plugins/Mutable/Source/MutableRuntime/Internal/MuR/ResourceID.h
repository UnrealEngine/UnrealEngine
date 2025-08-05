// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MemoryCounters.h"
#include "MuR/Registry.h"
#include "MuR/Operations.h"


namespace mu
{
	// Mesh
	struct FGeneratedMeshKey
	{
		OP::ADDRESS Address = 0;
		
		TMemoryTrackedArray<uint8> ParameterValuesBlob;
		
		bool operator==(const FGeneratedMeshKey&) const = default;
	};

	struct FGeneratedMeshData
	{
	};

	/**
	 * Generates a hash based on the provided mesh key
	 * @param Key The key you want to hash
	 * @param bGenerateDeterministicHash Determines what hashing approach to follow.
	 * @return The mesh key hash
	 */
	MUTABLERUNTIME_API uint32 GetTypeHash(const FGeneratedMeshKey& Key, const bool bGenerateDeterministicHash = false);

	typedef TRegistry<FGeneratedMeshKey, FGeneratedMeshData>::FHandle FMeshId;

	typedef TRegistry<FGeneratedMeshKey, FGeneratedMeshData> FMeshIdRegistry;

	// Image
	struct FGeneratedImageKey
	{
		OP::ADDRESS Address = 0;

		TMemoryTrackedArray<uint8> ParameterValuesBlob;

		bool operator==(const FGeneratedImageKey&) const = default;
	};

	
	struct FGeneratedImageData
	{
	};
	
	/**
     * Generates a hash based on the provided image key
     * @param Key The key you want to hash
     * @param bGenerateDeterministicHash Determines what hashing approach to follow.
     * @return The image key hash
     */
	MUTABLERUNTIME_API uint32 GetTypeHash(const FGeneratedImageKey& Key, const bool bGenerateDeterministicHash = false);

	typedef TRegistry<FGeneratedImageKey, FGeneratedImageData>::FHandle FImageId;

	typedef TRegistry<FGeneratedImageKey, FGeneratedImageData> FImageIdRegistry;

	// Material
	struct FGeneratedMaterialKey
	{
		OP::ADDRESS Address = 0;

		TMemoryTrackedArray<uint8> ParameterValuesBlob;

		bool operator==(const FGeneratedMaterialKey&) const = default;
	};

	
	struct FGeneratedMaterialData
	{
	};
	
	MUTABLERUNTIME_API uint32 GetTypeHash(const FGeneratedMaterialKey& Key);

	typedef TRegistry<FGeneratedMaterialKey, FGeneratedMaterialData>::FHandle FMaterialId;

	typedef TRegistry<FGeneratedMaterialKey, FGeneratedMaterialData> FMaterialIdRegistry;
}
