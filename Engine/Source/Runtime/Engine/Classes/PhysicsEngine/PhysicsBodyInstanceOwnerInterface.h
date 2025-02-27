// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"

class UObject;
class UPhysicalMaterial;
struct FPhysicalMaterialMaskParams;

/** Interface representing the owner of a FBodyInstance (used when the owner is not an UPrimitiveComponent). */
class IPhysicsBodyInstanceOwner
{
public:
	/** Whether the physics is static. */
	virtual bool IsStaticPhysics() const = 0;

	/** Source object for this body. */
	virtual UObject* GetSourceObject() const = 0;

	/** Find the correct PhysicalMaterial for simple geometry on this body (used by FBodyInstance::GetSimplePhysicalMaterial). */
	virtual UPhysicalMaterial* GetPhysicalMaterial() const = 0;

	/** Get the complex PhysicalMaterials array for this body (used by FBodyInstance::GetComplexPhysicalMaterials). */
	virtual void GetComplexPhysicalMaterials(TArray<UPhysicalMaterial*>& OutPhysMaterials, TArray<FPhysicalMaterialMaskParams>* OutPhysMaterialMasks) const = 0;
};