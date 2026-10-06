// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightComponentId.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"

class FLightSceneProxy;
enum class EMassLightType : uint8;
struct FMassLightAssetsFragment;
struct FMassLightFragment;
struct FMassLightInfluenceFragment;
struct FMassLightRadianceFragment;
struct FMassLocalLightProxyBuilder;

/**
 * The render state of one light entity: the FMassRenderStateHelper contract over an FLightSceneProxy.
 *
 * Owns the live proxy, the create gate and the light component id, plus the FMassLocalLightProxyBuilder holding the desc for the light type the entity authors.
 * A light type change swaps the builder for one seeded for the new type, so the entity keeps its render state through it.
 * A type nothing can present leaves the helper without a builder: it creates nothing until the light fragment names a supported type again.
 *
 * A light proxy is not a primitive: it is added through FSceneInterface::BatchAddLights and takes its transform and radiance in place,
 * which is why this kind does not sit under FMassPrimitiveRenderStateHelper.
 *
 * Every FSceneInterface light call stays inside the Mass render-state contexts (FMassAddLightContext, FMassUpdateRenderStateContext, FMassDestroyRenderStateContext).
 * Once StateStream lights reach this stream, this helper owns a UE::StateStream::TEntityHandle<FLightSceneEntity>.
 * It then sets FLightSceneProxyDesc::StateStreamHandle before CreateSceneProxy and writes FLightTransformComponent and FLightColorComponent instead of the batch virtuals.
 * The passes do not change.
 */
struct FMassLightRenderStateHelper final : public FMassRenderStateHelper
{
public:
	using Super = FMassRenderStateHelper;

	/**
	 * InBuilder is the builder for the entity's light type, from UE::MassEngine::Light::CreateLocalLightProxyBuilder.
	 * The setup rejects an entity that gets none.
	 */
	FMassLightRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager, TUniquePtr<FMassLocalLightProxyBuilder>&& InBuilder);
	/** Out of line: the builder is a forward declaration here, and TUniquePtr deletes it where the destructor is defined. */
	virtual ~FMassLightRenderStateHelper() override;

	/**
	 * Rewrites the desc from the fragments and recomputes the create gate,
	 * folding in whether this process renders at all (FApp::CanEverRender).
	 * Returns the new gate.
	 * The fragment form exists for the setup pass, which has the fragments at hand.
	 * Every later refresh reads them by entity handle.
	 */
	bool RefreshDesc(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment, const FMassLightInfluenceFragment& InfluenceFragment
		, const FMassLightAssetsFragment* AssetsFragment);

	FLightSceneProxy* GetSceneProxy() const
	{
		return SceneProxy;
	}

	/** Whether the light gets a proxy: the authored fragments describe one that renders and the process can render. */
	bool ShouldCreateRenderState() const
	{
		return bShouldCreateRenderState;
	}

	//~ Begin FMassRenderStateHelper interface
	/**
	 * Adds the proxy through the context's light batch when the gate is open and a scene exists.
	 * Done either way, so the light leaves the create query.
	 */
	virtual EMassRenderStateCreateResult TryCreateRenderState(FMassCreateRenderStateContext& Context) override;
	/**
	 * LightRenderStateInvalidated refreshes the desc and rebuilds.
	 * LightDynamicProperty updates the live proxy in place when the builder can
	 * (see FMassLocalLightProxyBuilder::TryBuildRadianceUpdate), and rebuilds otherwise.
	 * Transform updates the live proxy in place.
	 * The desc holds no transform.
	 */
	virtual EMassRenderStateApplyResult ApplyChanges(EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context) override;
	/**
	 * Queues the proxy for removal through Context, or removes it from the scene right away without one.
	 * The scene owns the proxy from the moment it was added, so nothing is deleted here.
	 */
	virtual void DestroyRenderState(FMassDestroyRenderStateContext* Context) override;
	virtual bool IsRenderStateCreated() const override
	{
		return SceneProxy != nullptr;
	}
	virtual void InvalidateRenderState(FMassDestroyRenderStateContext* Context) override;
	/** Not RenderStateDirty: that is the primitive sweep, and the light's own rebuild request is LightRenderStateInvalidated. */
	virtual EMassRenderStateChange GetHandledChanges() const override
	{
		return EMassRenderStateChange::Transform | EMassRenderStateChange::LightDynamicProperty | EMassRenderStateChange::LightRenderStateInvalidated;
	}
	virtual TNotNull<const UScriptStruct*> GetSceneProxyCreatedTagType() const override;
	//~ End FMassRenderStateHelper interface

private:
	/** The authored light fragments of the entity, read by handle. */
	struct FAuthoredFragments
	{
		const FMassLightFragment& Light;
		const FMassLightRadianceFragment& Radiance;
		const FMassLightInfluenceFragment& Influence;
		const FMassLightAssetsFragment* Assets;
	};

	FAuthoredFragments ReadAuthoredFragments() const;
	bool RefreshDesc(const FAuthoredFragments& Authored);
	FTransform GetTransform() const;

	/**
	 * Whether the last reset settled on LightType: a builder seeded for it, or its rejection as a type nothing presents.
	 * Either way the caller has nothing to reset, so an unsupported type is logged once rather than on every signal.
	 */
	bool HasBuilderForLightType(EMassLightType LightType) const;

	/**
	 * Replaces the builder with one for LightType, or with none when nothing can present the type,
	 * in which case the create gate closes and the change is logged.
	 * The caller rebuilds the proxy afterwards.
	 */
	void ResetBuilderForLightType(EMassLightType LightType);

	TUniquePtr<FMassLocalLightProxyBuilder> Builder;

	/** The type the last reset rejected, set only while Builder is null. */
	TOptional<EMassLightType> RejectedLightType;

	/**
	 * The live proxy, null until the create pass adds it and again after a destroy.
	 * Owned by the scene once added: FLightSceneInfo deletes it after the render thread drains the removal.
	 */
	FLightSceneProxy* SceneProxy = nullptr;

	bool bShouldCreateRenderState = false;

	/**
	 * Assigned once at construction and kept for the entity's whole lifetime, across proxy recreates and builder swaps alike.
	 * FLightSceneProxy's constructor asserts it is valid.
	 */
	const FLightComponentId LightComponentId;
};
