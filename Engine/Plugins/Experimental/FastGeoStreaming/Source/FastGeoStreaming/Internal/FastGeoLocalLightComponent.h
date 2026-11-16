// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FastGeoComponent.h"
#include "LocalLightSceneProxyDesc.h"
#include "StateStream/LightStateStream.h"

class FLightSceneProxy;

class FASTGEOSTREAMING_API FFastGeoLocalLightComponent : public FFastGeoComponent
{
public:
	typedef FFastGeoComponent Super;

	/** Static type identifier for this element class */
	static const FFastGeoElementType Type;

	FFastGeoLocalLightComponent(int32 InComponentIndex = INDEX_NONE, FFastGeoElementType InType = Type);
	FFastGeoLocalLightComponent(const FFastGeoLocalLightComponent& Other);
	virtual ~FFastGeoLocalLightComponent() override;

	//~ Begin FFastGeoComponent interface
	virtual void ForEachMaterial(TFunctionRef<void(UMaterialInterface*, bool bIsNaniteOverride)> Func) const override;
	virtual void Serialize(FArchive& Ar) override;
	virtual bool ShouldComponentAddToRenderScene() const override;
	virtual void CreateRenderState(FRegisterComponentContext* Context) override;
	virtual void DestroyRenderState(FFastGeoDestroyRenderStateContext* Context) override;
	virtual bool UsesStateStream() const override { return true; }
	virtual void FinishCreateRenderState_GameThread() override;
	virtual void FinishDestroyRenderState_GameThread() override;
	virtual void UpdateVisibility() override;
#if WITH_EDITOR
	virtual void InitializeFromComponent(UActorComponent* Component) override;
#endif
	//~ End FFastGeoComponent interface

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	virtual bool ShouldPrecachePSOs() const override;
	virtual void PrecachePSOs_Concurrent() override;
	virtual FPSOPrecacheComponentData& GetPSOPrecacheComponentData() override { return PSOPrecacheComponentData; }
	virtual const FPSOPrecacheComponentData& GetPSOPrecacheComponentData() const override { return PSOPrecacheComponentData; }
#endif

protected:
	virtual FLocalLightSceneProxyDesc& GetLocalLightSceneProxyDesc() = 0;
	virtual const FLocalLightSceneProxyDesc& GetLocalLightSceneProxyDesc() const = 0;
	virtual FLightSceneProxy* CreateTypedSceneProxy() = 0;

	void InitializeSceneProxyDescDynamicProperties();
	bool UpdateVisibilityInternal();

private:
	FLightSceneProxy* CreateSceneProxy(ESceneProxyCreationError& OutError);

	/**
	 * Gives PendingSceneProxy to the light state stream, which creates the light's entity. The caller holds Lock for write.
	 * Only from a producer thread of the stream (UE::StateStream::FGameProducerType::IsProducerThread): the game thread, or
	 * parallel work the game thread is waiting on.
	 */
	void PublishSceneProxy();

	/** Publishes the light's transform, as the rigid matrix and w=1 position the light math expects. */
	void PublishLightTransform() const;

	// Persistent data
	bool bAffectsWorld = true;
	bool bSourceComponentIsVisible = true;

	// Transient data
	bool bIsVisible = true;

	// The render state is one of, under Lock:
	// - None / Delayed: no proxy.
	// - Creating: PendingSceneProxy is built and owned by the component; no scene knows it, so any thread can delete it.
	// - Created: SceneProxy is published on the light state stream, which owns it; only a producer thread can release it.
	// CreateRenderState builds the proxy on any thread and publishes it right away on a producer thread. An async render
	// state job leaves it in Creating, and FinishCreateRenderState_GameThread publishes it when the job completes.
	// DestroyRenderState mirrors this: a job leaves a Created light to FinishDestroyRenderState_GameThread.
	// No step records what another has to do later: each one acts on the state it finds, so the game thread can destroy or
	// recreate the light (UFastGeoWorldSubsystem::ProcessPendingRecreate) at any point of a job.
	FLightSceneProxy* SceneProxy = nullptr;
	FLightSceneProxy* PendingSceneProxy = nullptr;

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	/** All PSO related data for the component */
	FPSOPrecacheComponentData PSOPrecacheComponentData;
#endif

	/** The light's state stream entity: the light reaches the renderer through the light state stream (FLightSceneExtension). Not copied. */
	DECLARE_STATE_STREAM_HANDLE(UE::StateStream::Light::FEntity)
};