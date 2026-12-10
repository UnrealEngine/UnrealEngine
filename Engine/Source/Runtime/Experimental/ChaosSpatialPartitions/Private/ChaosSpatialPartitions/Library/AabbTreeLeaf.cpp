// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosSpatialPartitions/Library/AabbTreeLeaf.h"

namespace Chaos::SpatialPartition
{
	FVec3 FAabbTreeLeafElement::GetCenter() const
	{
		return Aabb.Center();
	}

	const FAABB3& FAabbTreeLeafElement::GetAabb() const
	{
		return Aabb;
	}

	void FAabbTreeLeaf::Build(const TArrayView<const FAabbTreeLeafElement>& InElements, const int32 InNodeIndex)
	{
		NodeIndex = InNodeIndex;
		Elements = InElements;
		RecomputeAabb();
	}

	void FAabbTreeLeaf::RecomputeAabb()
	{
		Aabb = FAABB3::EmptyAABB();
		for (const FAabbTreeLeafElement& Element : Elements)
		{
			Aabb.GrowToInclude(Element.Aabb);
		}
	}

	bool FAabbTreeLeaf::UpdateElementAabb(const int32 ElementIndex, const FAABB3& InAabb)
	{
		for (FAabbTreeLeafElement& Element : Elements)
		{
			if (Element.Index == ElementIndex)
			{
				Element.Aabb = InAabb;
				return true;
			}
		}
		return false;
	}
} // namespace Chaos::SpatialPartition
