// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FastGeoComponent.h"
#include "DeferredDecalSceneProxyDesc.h"
#include "Engine/TimerHandle.h"

class FDeferredDecalProxy;

class FASTGEOSTREAMING_API FFastGeoDecalComponent : public FFastGeoComponent
{
public:
	typedef FFastGeoComponent Super;

	/** Static type identifier for this element class */
	static const FFastGeoElementType Type;

	FFastGeoDecalComponent(int32 InComponentIndex = INDEX_NONE, FFastGeoElementType InType = Type);
	FFastGeoDecalComponent(const FFastGeoDecalComponent& Other);
	virtual ~FFastGeoDecalComponent() = default;

	//~ Begin FFastGeoComponent interface
	virtual void Serialize(FArchive& Ar) override;
	virtual void ApplyWorldTransform(const FTransform& InTransform) override;
	virtual bool ShouldCreateRenderState() const override;
	virtual void CreateRenderState(FRegisterComponentContext* Context) override;
	virtual void DestroyRenderState(FFastGeoDestroyRenderStateContext* Context) override;
	virtual void UpdateVisibility() override;
	virtual void PrecachePSOs() override;
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	virtual void OnPrecacheFinished(int32 JobSetThatJustCompleted) override;
#endif
#if WITH_EDITOR
	virtual void InitializeFromComponent(UActorComponent* Component) override;
#endif
	//~ End FFastGeoComponent interface

protected:
	FBoxSphereBounds CalcBounds() const;
	FTransform GetTransformIncludingDecalSize() const;
	FDeferredDecalProxy* CreateSceneProxy(ESceneProxyCreationError& OutError);
	void InitializeSceneProxyDescDynamicProperties();
	void UpdateVisibilityInternal();
	void SetLifeSpan(const float InLifeSpan);

private:
	// Persistent data
	FTransform LocalTransform;
	FTransform WorldTransform;
	FVector DecalSize;
	uint8 bIsVisible : 1 = true;
	FDeferredDecalSceneProxyDesc SceneProxyDesc{};
	FDeferredDecalProxy* SceneProxy = nullptr;
	TUniquePtr<FRWLock> Lock;
	FTimerHandle TimerHandle_DestroyDecalComponent;

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	// Atomic int used to track the last PSO precache events
	std::atomic<int> LatestPSOPrecacheJobSetCompleted = 0;
	int32 LatestPSOPrecacheJobSet = 0;
#endif
};