// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PSOPrecacheFwd.h"
#include "PSOPrecacheComponent.h"
#include "IFastGeoElement.h"
#include "FastGeoElementType.h"
#include "Physics/Experimental/AsyncPhysicsStateProcessorInterface.h"
#include "Components/ComponentInterfaces.h"
#include "Components/SceneComponent.h"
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
struct FBodyInstance;

// Uncomment to debug FastGeo physics state creation/destruction
// #define FASTGEO_DEBUG_PHYSICS

enum class ESceneProxyCreationError
{
	None,
	WaitingPSOs,
	InvalidMesh
};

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
	void MarkRenderStateDirty(bool bEvenIfNotCreated);
	bool IsRenderStateDirty() const;
	bool IsRenderStateDelayed() const;
	bool IsRenderStateCreated() const;
	virtual UBodySetup* GetBodySetup() const { return nullptr; }
	virtual bool IsCollisionEnabled() const { return false; }
	virtual void Serialize(FArchive& Ar);
	virtual void InitializeDynamicProperties() {}
	virtual void ApplyWorldTransform(const FTransform& InTransform);
	virtual bool ShouldComponentAddToRenderScene() const;
	virtual void CreateRenderState(FRegisterComponentContext* Context) {}
	virtual void DestroyRenderState(FFastGeoDestroyRenderStateContext* Context) {}
	virtual void UpdateVisibility() {}
#ifdef FASTGEO_DEBUG_PHYSICS
	virtual void OnAsyncCreatePhysicsState();
	virtual void OnAsyncDestroyPhysicsStateBegin_GameThread();
	virtual void OnAsyncDestroyPhysicsState();
	virtual void OnAsyncDestroyPhysicsStateEnd_GameThread();
	void OnAsyncCreatePhysicsStateEnd_GameThread();
#else
	virtual void OnAsyncCreatePhysicsState() {}
	virtual void OnAsyncDestroyPhysicsStateBegin_GameThread() {}
	virtual void OnAsyncDestroyPhysicsState() {}
	virtual void OnAsyncDestroyPhysicsStateEnd_GameThread() {}
#endif
	virtual void GetBodyInstances(TArray<FBodyInstance*>& OutBodyInstances) {}

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	virtual bool ShouldPrecachePSOs() const;
	virtual void PrecachePSOs_Concurrent() {}
	virtual FPSOPrecacheComponentData& GetPSOPrecacheComponentData() = 0;
	virtual const FPSOPrecacheComponentData& GetPSOPrecacheComponentData() const = 0;
#endif

	FFastGeoComponentCluster* GetOwnerComponentCluster() const;
	UFastGeoContainer* GetOwnerContainer() const;
	UWorld* GetWorld() const;
	FSceneInterface* GetScene() const;
	bool IsRegistered() const;
	FLinearColor GetDebugColor() const;

protected:
	// Persistent Data
	int32 ComponentIndex = INDEX_NONE;
	FTransform LocalTransform{ FTransform::Identity };
	FTransform WorldTransform{ FTransform::Identity };
	TEnumAsByte<enum EDetailMode> DetailMode = EDetailMode::DM_Low;

	// Transient Data
	FFastGeoComponentCluster* Owner = nullptr;
	TUniquePtr<FRWLock> Lock;

#ifdef FASTGEO_DEBUG_PHYSICS
	enum EPhysicsStateCreation
	{
		NotCreated,
		Creating,
		Created,
		Destroying
	};

	EPhysicsStateCreation PhysicsStateCreation = EPhysicsStateCreation::NotCreated;
#endif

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