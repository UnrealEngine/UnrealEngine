// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorldPartition/WorldPartitionActorDesc.h"
#include "MeshPartitionModifierDescriptors.h"

namespace UE::MeshPartition
{

class FWorldPartitionModifierComponentDesc : public FWorldPartitionComponentDesc
{
public:
	virtual uint32 GetSizeOf() const override;
	virtual void Init(const UActorComponent* InComponent) override;
	virtual void Serialize(FArchive& Ar) override;

public:
	/** Component->World transform. Serialized in the descriptor so we can transform the LocalBounds back into worldspace after serializing. */
	FTransform ComponentTransform;

	/** Path to the modifier component, used as a unique identifier for this modifier */
	FSoftObjectPath ModifierPath;

	/** Type of the modifier, affects grouping and sort order */
	FName Type;

	/** Relative priority of this modifier, affects sort order */
	double Priority;

	/** The world partition actor desc GUID for the parent mega mesh actor */
	FGuid MegaMeshGuid;

	/** Localspace bounds of the modifier. Must be serialized as local space bounds for delta serialization to work.*/
	FBox LocalBounds;

	/* Other values used to compute groups */
	MeshPartition::FBaseGrowth BaseGrowth;
	double Complexity;
	float ComplexityMultiplier;
	bool bIsContiguous;
	bool bIsDisabled;
	bool bIsBase;
};

} // namespace UE::MeshPartition