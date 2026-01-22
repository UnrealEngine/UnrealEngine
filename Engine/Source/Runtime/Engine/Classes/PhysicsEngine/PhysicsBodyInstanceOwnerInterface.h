// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"
#include "Containers/Array.h"
#include "Chaos/PhysicsObject.h"
#include "Engine/EngineTypes.h"
#include "PhysicsBodyInstanceOwnerInterface.generated.h"

class UObject;
class UBodySetup;
class UPhysicalMaterial;
class IPhysicsBodyInstanceOwner;
struct FBodyInstance;
struct FHitResult;
struct FOverlapResult;
struct FPhysicalMaterialMaskParams;
enum ECollisionResponse : int;
enum ECollisionChannel : int;

UINTERFACE(MinimalAPI)
class UPhysicsBodyInstanceOwnerResolver : public UInterface
{
	GENERATED_BODY()
};

class IPhysicsBodyInstanceOwnerResolver
{
	GENERATED_BODY()

public:
	virtual IPhysicsBodyInstanceOwner* ResolvePhysicsBodyInstanceOwner(Chaos::FConstPhysicsObjectHandle PhysicsObject) = 0;
};

/** Interface representing the owner of a FBodyInstance (used when the owner is not an UPrimitiveComponent). */
class IPhysicsBodyInstanceOwner
{
public:
	virtual ~IPhysicsBodyInstanceOwner() = default;

	UE_DEPRECATED(5.8, "Use GetPhysicsBodyInstanceOwnerFromHitResult instead.")
	static IPhysicsBodyInstanceOwner* GetPhysicsBodyInstandeOwnerFromHitResult(const FHitResult& Result)
	{
		return GetPhysicsBodyInstanceOwnerFromHitResult(Result);
	}

	UE_DEPRECATED(5.8, "Use GetPhysicsBodyInstanceOwnerFromOverlapResult instead.")
	static IPhysicsBodyInstanceOwner* GetPhysicsBodyInstandeOwnerFromOverlapResult(const FOverlapResult& OverlapResult)
	{
		return GetPhysicsBodyInstanceOwnerFromOverlapResult(OverlapResult);
	}

	/** Returns the IPhysicsBodyInstanceOwner based on a given hit result. */
	static ENGINE_API IPhysicsBodyInstanceOwner* GetPhysicsBodyInstanceOwnerFromHitResult(const FHitResult& Result);

	/** Returns the IPhysicsBodyInstanceOwner based on a given overlap result. */
	static ENGINE_API IPhysicsBodyInstanceOwner* GetPhysicsBodyInstanceOwnerFromOverlapResult(const FOverlapResult& OverlapResult);

	/** Whether the physics is static. */
	virtual bool IsStaticPhysics() const = 0;

	/** Source object for this body. */
	virtual UObject* GetSourceObject() const = 0;

	/** Returns the transform of this body instance owner. */
	virtual FTransform GetTransform() const = 0;

	/** Returns the channel that the body instance owner belongs to. */
	virtual ECollisionChannel GetCollisionObjectType() const = 0;

	/** Returns the form of collision for this body instance owner. */
	virtual ECollisionEnabled::Type GetCollisionEnabled() const = 0;

	UE_DEPRECATED(5.8, "Use GetSimplePhysicalMaterial instead.")
	virtual UPhysicalMaterial* GetPhysicalMaterial() const { return GetSimplePhysicalMaterial(nullptr); };

	/** Find the correct PhysicalMaterial for simple geometry on this body (used by FBodyInstance::GetSimplePhysicalMaterial). */
	virtual UPhysicalMaterial* GetSimplePhysicalMaterial(const TWeakObjectPtr<UBodySetup>& InBodySetup) const = 0;

	/** Gets the complex PhysicalMaterials array for this body (used by FBodyInstance::GetComplexPhysicalMaterials). */
	virtual void GetComplexPhysicalMaterials(TArray<UPhysicalMaterial*>& OutPhysMaterials, TArray<FPhysicalMaterialMaskParams>* OutPhysMaterialMasks) const = 0;

	/** Gets the response type given a specific channel. */
	virtual ECollisionResponse GetCollisionResponseToChannel(ECollisionChannel Channel) const = 0;

	/** Returns a physics object corresponding to the specified Id. */
	virtual Chaos::FPhysicsObject* GetPhysicsObjectById(Chaos::FPhysicsObjectId Id) const = 0;

	/** Returns all physics objects associated to the physics body instance owner. */
	virtual TArray<Chaos::FPhysicsObject*> GetAllPhysicsObjects() const = 0;
};