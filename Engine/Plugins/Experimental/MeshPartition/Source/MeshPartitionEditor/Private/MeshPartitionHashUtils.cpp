// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionHashUtils.h"

#include "Math/Box.h"
#include "Math/Vector.h"

namespace UE::MeshPartition
{

void AppendHash(FBlake3& Hasher, const FBox& InBox)
{
	AppendHashPODType(Hasher, InBox.IsValid);
	if (InBox.IsValid)
	{
		AppendHashPODType(Hasher, InBox.Min);
		AppendHashPODType(Hasher, InBox.Max);
	}
}

} // namespace UE::MeshPartition
