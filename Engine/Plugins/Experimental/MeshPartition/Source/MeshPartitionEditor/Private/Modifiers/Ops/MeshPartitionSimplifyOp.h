// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshPartitionChannel.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionSimplifyUtils.h"

namespace UE::MeshPartition
{

class FMegaMeshSimplifyBackgroundOp : public MeshPartition::IModifierBackgroundOp
{
public:
	FMegaMeshSimplifyBackgroundOp(const FName& InOperationName);
	~FMegaMeshSimplifyBackgroundOp() = default;

	// Generate a new random guid before submitting any code changes to the op
	static FGuid GetCodeVersionKey()
	{
		static constexpr FGuid VersionKey(TEXT("b454a42a-edaa-48df-9e6f-237d3443bd72"));
		return VersionKey;
	}

	FBox GlobalBounds;
	Geometry::FAxisAlignedBox3d LocalCoverage;
	FTransform ModifierToWorld;

	FMeshPartitionSimplifyCoreParams CoreParams;

	bool bUseDensityWeightChannel = false;
	MeshPartition::FChannelName DensityWeightChannelName;
	float RelativeDensity = 0.f;
	bool bUseWeightThreshold = false;
	float MinWeightThreshold = 0.f;

private:
	virtual void GetInstancesInBounds(const FBox& InBounds, TArray<FInstanceInfo>& OutInstanceInfos) const override;
	virtual void ApplyModifications(MeshPartition::FMeshView& InMeshView, const FTransform3d& InTransform,
		const FInstanceInfo& InInstanceDesc) const override;

	// Set to true whenever iterating on code changes to prevent any builds including this modifier being picked up by ddc
	// and poisoning the cache/generating lots of unused intermediate data.
	virtual bool DisableDDCWrite() const override { return false; }
};

} // namespace UE::MeshPartition
