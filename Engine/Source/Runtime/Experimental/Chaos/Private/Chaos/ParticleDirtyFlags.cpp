// Copyright Epic Games, Inc. All Rights Reserved.

#include "Chaos/ParticleDirtyFlags.h"

namespace Chaos
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	constexpr uint32 QueryDataStart = offsetof(FCollisionData, QueryData);
	constexpr uint32 SimDataStart = offsetof(FCollisionData, SimData);
	constexpr uint32 SimDataEnd = SimDataStart + sizeof(FCollisionFilterData);
	constexpr uint32 ShapeFilterDataStart = QueryDataStart + offsetof(FCollisionFilterData, Word2);
	// Validate the total size is sufficient to store the two new structs
	static_assert(sizeof(Filter::FInstanceData) + sizeof(Filter::FShapeFilterData) <= 2 * sizeof(FCollisionFilterData));
	// Validate the instance data and shape filters fit in the correct spots
	static_assert(sizeof(Filter::FInstanceData) <= ShapeFilterDataStart - QueryDataStart);
	static_assert(sizeof(Filter::FShapeFilterData) <= SimDataEnd - ShapeFilterDataStart);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	FCollisionFilterData FCollisionData::GetQueryData() const
	{
		return Filter::FShapeFilterBuilder::GetLegacyShapeQueryFilter(GetCombinedShapeFilterData());
	}

	void FCollisionData::SetQueryData(const FCollisionFilterData& InQueryData)
	{
		Filter::FCombinedShapeFilterData CombinedFilterData = GetCombinedShapeFilterData();
		Filter::FShapeFilterBuilder::SetLegacyShapeQueryFilter(CombinedFilterData, InQueryData);
		SetCombinedShapeFilterData(CombinedFilterData);
	}

	FCollisionFilterData FCollisionData::GetSimData() const
	{
		return Filter::FShapeFilterBuilder::GetLegacyShapeSimFilter(GetCombinedShapeFilterData());
	}

	void FCollisionData::SetSimData(const FCollisionFilterData& InSimData)
	{
		Filter::FCombinedShapeFilterData CombinedFilterData = GetCombinedShapeFilterData();
		Filter::FShapeFilterBuilder::SetLegacyShapeSimFilter(CombinedFilterData, InSimData);
		SetCombinedShapeFilterData(CombinedFilterData);
	}

	Chaos::Filter::FShapeFilterData FCollisionData::GetShapeFilterData() const
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Filter::FShapeFilterData ShapeFilter;
		memcpy(&ShapeFilter, &QueryData.Word2, sizeof(Filter::FShapeFilterData));
		return ShapeFilter;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	void FCollisionData::SetShapeFilterData(const Chaos::Filter::FShapeFilterData& ShapeFilter)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		memcpy(&QueryData.Word2, &ShapeFilter, sizeof(Filter::FShapeFilterData));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	Chaos::Filter::FInstanceData FCollisionData::GetFilterInstanceData() const
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Filter::FInstanceData InstanceData;
		memcpy(&InstanceData, &QueryData, sizeof(Filter::FInstanceData));
		return InstanceData;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	void FCollisionData::SetFilterInstanceData(const Chaos::Filter::FInstanceData& InstanceData)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		memcpy(&QueryData, &InstanceData, sizeof(Filter::FInstanceData));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	Chaos::Filter::FCombinedShapeFilterData FCollisionData::GetCombinedShapeFilterData() const
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Filter::FInstanceData InstanceData;
		Filter::FShapeFilterData ShapeFilter;
		memcpy(&InstanceData, &QueryData, sizeof(Filter::FInstanceData));
		memcpy(&ShapeFilter, &QueryData.Word2, sizeof(Filter::FShapeFilterData));
		return Filter::FCombinedShapeFilterData(ShapeFilter, InstanceData);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	void FCollisionData::SetCombinedShapeFilterData(const Chaos::Filter::FCombinedShapeFilterData& CombinedShapeFilter)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		memcpy(&QueryData, &CombinedShapeFilter.GetInstanceData(), sizeof(Filter::FInstanceData));
		memcpy(&QueryData.Word2, &CombinedShapeFilter.GetShapeFilterData(), sizeof(Filter::FShapeFilterData));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
} // namespace Chaos
