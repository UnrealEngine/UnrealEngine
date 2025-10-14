// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PSOPrecacheFwd.h"
#include "IFastGeoElement.h"
#include "FastGeoElementType.h"
#include "Physics/Experimental/AsyncPhysicsStateProcessorInterface.h"
#include "Components/ComponentInterfaces.h"
#include "Async/TaskGraphInterfaces.h"

class UWorld;
class UBodySetup;
class UActorComponent;
class FFastGeoComponentCluster;
class FFastGeoDestroyRenderStateContext;
class FWeakFastGeoComponent;
class UFastGeoContainer;
class FSceneInterface;
class FPrimitiveSceneProxy;
class FRegisterComponentContext;

enum class ESceneProxyCreationError
{
	None,
	WaitingPSOs,
	InvalidMesh
};

#define FASTGEO_DECLARE_COMPONENT_INTERFACE_INTERNAL(ComponentName, BasePrefix, ...)\
	UE_DECLARE_COMPONENT_INTERFACE_INTERNAL(BasePrefix##ComponentName##__VA_ARGS__, I##ComponentName , BasePrefix##ComponentName##Interface, ComponentName##Interface, ComponentName)

#define FASTGEO_DECLARE_COMPONENT_INTERFACE(ComponentName, ...)\
	FASTGEO_DECLARE_COMPONENT_INTERFACE_INTERNAL(ComponentName, FFastGeo, __VA_ARGS__)

class FASTGEOSTREAMING_API FFastGeoComponent : public IFastGeoElement
{
public:
	typedef IFastGeoElement Super;

	/** Static type identifier for this element class */
	static const FFastGeoElementType Type;

	FFastGeoComponent(int32 InComponentIndex = INDEX_NONE, FFastGeoElementType InType = Type);
	FFastGeoComponent(const FFastGeoComponent& Other);
	virtual ~FFastGeoComponent() = default;

#if WITH_EDITOR
	virtual void InitializeFromComponent(UActorComponent* Component);
#endif
	int32 GetComponentIndex() const { return ComponentIndex; }
	void MarkRenderStateDirty();
	bool IsRenderStateDirty() const;
	bool IsRenderStateDelayed() const;
	bool IsRenderStateCreated() const;
	virtual UBodySetup* GetBodySetup() const { return nullptr; }
	virtual bool IsCollisionEnabled() const { return false; }
	virtual void Serialize(FArchive& Ar);
	virtual void InitializeDynamicProperties() {}
	virtual void ApplyWorldTransform(const FTransform& InTransform) {}
	virtual bool ShouldCreateRenderState() const { return false; }
	virtual void CreateRenderState(FRegisterComponentContext* Context) {}
	virtual void DestroyRenderState(FFastGeoDestroyRenderStateContext* Context) {}
	virtual void UpdateVisibility() {}
	virtual void MarkPrecachePSOsRequired() {}
	virtual void PrecachePSOs() {}
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	virtual void OnPrecacheFinished(int32 JobSetThatJustCompleted) {}
#endif
	virtual void OnAsyncCreatePhysicsState();
	virtual void OnAsyncDestroyPhysicsStateBegin_GameThread();
	virtual void OnAsyncDestroyPhysicsState();
	virtual void OnAsyncDestroyPhysicsStateEnd_GameThread();
	void OnAsyncCreatePhysicsStateEnd_GameThread();

	FFastGeoComponentCluster* GetOwnerComponentCluster() const;
	UFastGeoContainer* GetOwnerContainer() const;
	UWorld* GetWorld() const;
	FSceneInterface* GetScene() const;
	bool IsRegistered() const;
	FLinearColor GetDebugColor() const;

protected:
	// Persistent Data
	int32 ComponentIndex;

	// Transient Data
	FFastGeoComponentCluster* Owner;

	enum EPhysicsStateCreation
	{
		NotCreated,
		Creating,
		Created,
		Destroying
	};

	EPhysicsStateCreation PhysicsStateCreation = EPhysicsStateCreation::NotCreated;

	enum class EProxyCreationState : uint8
	{
		None, // Constructed/Initialized
		Creating, // Actively creating the proxy
		Created, // Proxy is now created
		Delayed // Proxy creation delayed (used when PSO precaching is not ready when creating proxy)
	};

	EProxyCreationState ProxyState = EProxyCreationState::None;
	bool bRenderStateDirty = false;

private:
	void SetOwnerComponentCluster(FFastGeoComponentCluster* InOwner);
	friend class FFastGeoComponentCluster;

	friend FArchive& operator<<(FArchive& Ar, FFastGeoComponent& Component);
};
