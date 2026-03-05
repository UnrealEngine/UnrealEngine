// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionModifierComponentDesc.h"
#include "MeshPartitionModifierComponent.h"
#include "WorldPartition/WorldPartitionActorDescArchive.h"

namespace UE::MeshPartition
{

uint32 FWorldPartitionModifierComponentDesc::GetSizeOf() const
{
	return sizeof(*this);
}

void FWorldPartitionModifierComponentDesc::Init(const UActorComponent* InComponent)
{
	FWorldPartitionComponentDesc::Init(InComponent);

	const MeshPartition::UModifierComponent* Modifier = CastChecked<MeshPartition::UModifierComponent>(InComponent);
	MeshPartition::FModifierDesc Desc(*Modifier);

	// We must store the bounds of the component in local space so that delta serialization based on the default of the component
	// can properly function. If not, the bounds will always differ from the default and will not correctly respond to changes in
	// the base class which affect the modifier bounds.
	ComponentTransform = Modifier->GetComponentTransform();
	LocalBounds = Desc.Bounds.InverseTransformBy(ComponentTransform);
	
	ModifierPath = Desc.ModifierPath;
	Type = Desc.Type;
	Priority = Desc.Priority;
	MegaMeshGuid = Desc.MegaMeshGuid;
	BaseGrowth = Desc.BaseGrowth;
	Complexity = Desc.Complexity;
	ComplexityMultiplier = Desc.ComplexityMultiplier;
	bIsContiguous = Desc.bIsContiguous;
	bIsDisabled = Desc.bIsDisabled;

}

void FWorldPartitionModifierComponentDesc::Serialize(FArchive& Ar)
{
	FWorldPartitionComponentDesc::Serialize(Ar);

	Ar << ComponentTransform;
	Ar << ModifierPath; // modifier path is technically serializable from the parent actor desc + component desc but there are edge cases and this is far simpler.
	Ar << MegaMeshGuid;

	Ar << TDeltaSerialize<FName>(Type);
	Ar << TDeltaSerialize<double>(Priority);
	Ar << TDeltaSerialize<FBox>(LocalBounds);
	Ar << TDeltaSerialize<MeshPartition::FBaseGrowth>(BaseGrowth);
	Ar << TDeltaSerialize<double>(Complexity);
	Ar << TDeltaSerialize<float>(ComplexityMultiplier);
	Ar << TDeltaSerialize<bool>(bIsContiguous);
	Ar << TDeltaSerialize<bool>(bIsDisabled);
}

} // namespace UE::MeshPartition
