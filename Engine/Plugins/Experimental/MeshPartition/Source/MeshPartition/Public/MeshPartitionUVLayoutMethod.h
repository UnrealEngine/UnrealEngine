// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"

#include "MeshPartitionUVLayoutMethod.generated.h"

namespace UE::MeshPartition
{

UENUM()
enum class EChannelCollectionUVLayoutMethod : uint8
{
	// A fast box-projection heuristic. May produce visible artifacts.
	FastBoxProject			= 1		UMETA(Hidden),
	// A reference box-projection implementation.
	ReferenceBoxProject		= 2,
	// Volume-encoded UVs produced by the VEUV plugin.
	VolumeEncoded			= 3		UMETA(DisplayName = "Volume Encoded (VEUV)"),
};

} // namespace UE::MeshPartition
