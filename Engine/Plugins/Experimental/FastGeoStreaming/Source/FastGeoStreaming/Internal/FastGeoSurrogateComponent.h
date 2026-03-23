// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PhysicsEngine/BodyInstance.h"
#include "FastGeoPrimitiveComponent.h"

#include "FastGeoSurrogateComponent.generated.h"

struct FFastGeoSurrogateComponentDescriptor;

UCLASS(NotBlueprintable)
class FASTGEOSTREAMING_API UFastGeoSurrogateComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:

	UFastGeoSurrogateComponent();

	//~ Begin UActorComponent interface
	virtual void OnRegister() override;
	virtual bool ShouldCreatePhysicsState() const override;
	virtual void OnCreatePhysicsState() override;
	virtual void OnDestroyPhysicsState() override;
	//~ End UActorComponent interface

	//~ Begin UPrimitiveComponent interface
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override { return nullptr; }
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual FBodyInstance* GetBodyInstance(FName BoneName = NAME_None, bool bGetWelded = true, int32 Index = INDEX_NONE) const override;
	//~ End UPrimitiveComponent interface

	//~ Begin USceneComponent interface
	virtual bool IsSimulatingPhysics(FName BoneName = NAME_None) const override { return false; }
	virtual ECollisionEnabled::Type GetCollisionEnabled() const override;
	virtual ECollisionResponse GetCollisionResponseToChannel(ECollisionChannel Channel) const override;
	virtual const FCollisionResponseContainer& GetCollisionResponseToChannels() const override;
	//~ End USceneComponent interface

	//~ Begin IPhysicsBodyInstanceOwner interface
	virtual bool IsMultiBodyOverlap() const override { return true; }
	//~ End IPhysicsBodyInstanceOwner interface

	void RegisterBodyInstances(const TArray<FBodyInstance*>& InBodyInstances);
	void UnregisterBodyInstances();

protected:

	bool HasRegisteredBodyInstances() const { return !IndexToBodyInstance.IsEmpty(); }
	void SetSurrogateComponentDescriptor(const FFastGeoSurrogateComponentDescriptor& InComponentDesc);
	int32 GetDescriptorIndex() const { return DescriptorIndex; }

	UPROPERTY()
	int32 DescriptorIndex = INDEX_NONE;

	TArray<FBodyInstance*> IndexToBodyInstance;

	int32 RegisteredBodyInstanceCount = 0;

	friend class FFastGeoPhysicsBodyInstanceOwner;
	friend class AFastGeoSurrogateActor;
	friend class UFastGeoWorldPartitionRuntimeCellTransformer;
};