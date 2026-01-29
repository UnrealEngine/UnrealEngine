// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsEngine/PhysicsBodyInstanceOwnerInterface.h"
#include "Engine/HitResult.h"
#include "Engine/OverlapResult.h"
#include "Components/PrimitiveComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PhysicsBodyInstanceOwnerInterface)

const IPhysicsBodyInstanceOwner* IPhysicsBodyInstanceOwner::GetPhysicsBodyInstanceOwnerFromHitResult(const FHitResult& Result)
{
	if (IPhysicsBodyInstanceOwnerResolver* PhysicsObjectOwnerResolver = Result.PhysicsObject ? Cast<IPhysicsBodyInstanceOwnerResolver>(Result.PhysicsObjectOwner.Get()) : nullptr)
	{
		if (IPhysicsBodyInstanceOwner* BodyInstanceOwner = PhysicsObjectOwnerResolver->ResolvePhysicsBodyInstanceOwner(Result.PhysicsObject))
		{
			return BodyInstanceOwner;
		}
	}
	if (const UPrimitiveComponent* Component = Result.GetComponent())
	{
		return Component;
	}
	return nullptr;
}

const IPhysicsBodyInstanceOwner* IPhysicsBodyInstanceOwner::GetPhysicsBodyInstanceOwnerFromOverlapResult(const FOverlapResult& Result)
{
	if (IPhysicsBodyInstanceOwnerResolver* PhysicsObjectOwnerResolver = Result.PhysicsObject ? Cast<IPhysicsBodyInstanceOwnerResolver>(Result.PhysicsObjectOwner.Get()) : nullptr)
	{
		if (IPhysicsBodyInstanceOwner* BodyInstanceOwner = PhysicsObjectOwnerResolver->ResolvePhysicsBodyInstanceOwner(Result.PhysicsObject))
		{
			return BodyInstanceOwner;
		}
	}
	if (const UPrimitiveComponent* Component = Result.GetComponent())
	{
		return Component;
	}
	return nullptr;
}
