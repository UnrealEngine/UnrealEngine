// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionHashUtils.h"

#include "Math/Box.h"
#include "Math/Box2D.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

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

void AppendHash(FBlake3& Hasher, const FBox2f& InBox)
{
	AppendHashPODType(Hasher, InBox.bIsValid);
	if (InBox.bIsValid)
	{
		AppendHashPODType(Hasher, InBox.Min);
		AppendHashPODType(Hasher, InBox.Max);
	}
}

} // namespace UE::MeshPartition
